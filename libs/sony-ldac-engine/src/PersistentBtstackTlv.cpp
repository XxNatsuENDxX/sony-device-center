#include "sony/ldac/PersistentBtstackTlv.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>

namespace sony::ldac {

namespace {

constexpr std::array<uint8_t, 8> kTlvMagic = {'B', 'T', 's', 't', 'a', 'c', 'k', '\0'};

uint32_t readBigEndian32(const uint8_t* buf) noexcept {
    return (static_cast<uint32_t>(buf[0]) << 24) |
           (static_cast<uint32_t>(buf[1]) << 16) |
           (static_cast<uint32_t>(buf[2]) << 8) |
           static_cast<uint32_t>(buf[3]);
}

void writeBigEndian32(uint8_t* buf, uint32_t val) noexcept {
    buf[0] = static_cast<uint8_t>((val >> 24) & 0xFFu);
    buf[1] = static_cast<uint8_t>((val >> 16) & 0xFFu);
    buf[2] = static_cast<uint8_t>((val >> 8) & 0xFFu);
    buf[3] = static_cast<uint8_t>(val & 0xFFu);
}

std::wstring utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return std::filesystem::path(utf8).wstring();
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

std::string normalizeMacKey(const std::string& mac) {
    std::string hex;
    hex.reserve(12);
    for (char ch : mac) {
        if (std::isxdigit(static_cast<unsigned char>(ch))) {
            hex.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        }
    }
    if (hex.size() != 12) {
        return mac;
    }
    std::string out;
    out.reserve(17);
    for (size_t i = 0; i < 12; i += 2) {
        if (i > 0) {
            out.push_back(':');
        }
        out.push_back(hex[i]);
        out.push_back(hex[i + 1]);
    }
    return out;
}

std::string sanitizeName(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    for (char ch : name) {
        if (ch == '\r' || ch == '\n' || ch == '\t') {
            out.push_back(' ');
        } else {
            out.push_back(ch);
        }
    }
    while (!out.empty() && out.front() == ' ') {
        out.erase(out.begin());
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

bool readExact(HANDLE h, uint8_t* dst, DWORD count, DWORD& outRead) noexcept {
    outRead = 0;
    DWORD total = 0;
    while (total < count) {
        DWORD chunk = 0;
        if (!ReadFile(h, dst + total, count - total, &chunk, nullptr)) {
            return false;
        }
        if (chunk == 0) {
            break;
        }
        total += chunk;
    }
    outRead = total;
    return true;
}

bool writeExact(HANDLE h, const uint8_t* src, DWORD count) noexcept {
    DWORD total = 0;
    while (total < count) {
        DWORD chunk = 0;
        if (!WriteFile(h, src + total, count - total, &chunk, nullptr) || chunk == 0) {
            return false;
        }
        total += chunk;
    }
    return true;
}

int tlvGetTagTrampoline(void* context, uint32_t tag, uint8_t* buffer, uint32_t bufferSize) {
    auto* self = static_cast<PersistentBtstackTlv*>(context);
    return self ? self->getTag(tag, buffer, bufferSize) : 0;
}

int tlvStoreTagTrampoline(void* context, uint32_t tag, const uint8_t* data, uint32_t dataSize) {
    auto* self = static_cast<PersistentBtstackTlv*>(context);
    return self ? self->storeTag(tag, data, dataSize) : -1;
}

void tlvDeleteTagTrampoline(void* context, uint32_t tag) {
    auto* self = static_cast<PersistentBtstackTlv*>(context);
    if (self) {
        self->deleteTag(tag);
    }
}

const btstack_tlv_t kPersistentBtstackTlvImpl = {
    &tlvGetTagTrampoline,
    &tlvStoreTagTrampoline,
    &tlvDeleteTagTrampoline,
};

} // namespace

bool PersistentBtstackTlv::open(const std::string& filePath) {
    std::lock_guard<std::mutex> lock(_mutex);
    _filePath = filePath;
    _tags.clear();
    _deviceNames.clear();

    if (_filePath.empty()) {
        return false;
    }

    const std::wstring widePath = utf8ToWide(_filePath);
    HANDLE h = CreateFileW(
        widePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        // Missing or unreadable yet; start clean without wiping disk prematurely.
        return true;
    }

    std::array<uint8_t, 8> header{};
    DWORD headerRead = 0;
    if (readExact(h, header.data(), static_cast<DWORD>(header.size()), headerRead) &&
        headerRead == header.size() &&
        std::memcmp(header.data(), kTlvMagic.data(), 7) == 0) {
        std::map<uint32_t, std::vector<uint8_t>> loaded;
        while (true) {
            std::array<uint8_t, 8> entryHdr{};
            DWORD hdrBytes = 0;
            if (!readExact(h, entryHdr.data(), static_cast<DWORD>(entryHdr.size()), hdrBytes)) {
                break;
            }
            if (hdrBytes == 0) {
                break; // clean EOF
            }
            if (hdrBytes != entryHdr.size()) {
                break; // trailing partial record; keep prior valid records
            }

            const uint32_t tag = readBigEndian32(entryHdr.data());
            const uint32_t len = readBigEndian32(entryHdr.data() + 4);
            if (len > kMaxValueSize) {
                break;
            }
            if (len == 0) {
                loaded.erase(tag);
                continue;
            }

            std::vector<uint8_t> value(len);
            DWORD valBytes = 0;
            if (!readExact(h, value.data(), static_cast<DWORD>(len), valBytes) || valBytes != len) {
                break;
            }
            loaded[tag] = std::move(value);
        }
        _tags = std::move(loaded);
    }

    CloseHandle(h);
    _loadDeviceNamesLocked();
    return true;
}

void PersistentBtstackTlv::close() noexcept {
    std::lock_guard<std::mutex> lock(_mutex);
    _tags.clear();
    _deviceNames.clear();
    _filePath.clear();
}

int PersistentBtstackTlv::getTag(uint32_t tag, uint8_t* buffer, uint32_t bufferSize) const {
    std::lock_guard<std::mutex> lock(_mutex);
    const auto it = _tags.find(tag);
    if (it == _tags.end()) {
        return 0;
    }
    const uint32_t valueSize = static_cast<uint32_t>(it->second.size());
    if (!buffer) {
        return static_cast<int>(valueSize);
    }
    const uint32_t toCopy = std::min(bufferSize, valueSize);
    if (toCopy > 0) {
        std::memcpy(buffer, it->second.data(), toCopy);
    }
    return static_cast<int>(toCopy);
}

int PersistentBtstackTlv::storeTag(uint32_t tag, const uint8_t* data, uint32_t dataSize) {
    if (dataSize > kMaxValueSize || (dataSize > 0 && !data)) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    if (dataSize == 0) {
        _tags.erase(tag);
    } else {
        _tags[tag].assign(data, data + dataSize);
    }
    return _flushToDiskLocked() ? 0 : -1;
}

void PersistentBtstackTlv::deleteTag(uint32_t tag) {
    std::lock_guard<std::mutex> lock(_mutex);
    if (_tags.erase(tag) > 0) {
        (void)_flushToDiskLocked();
    }
}

void PersistentBtstackTlv::setDeviceName(const std::string& normMac, const std::string& name) {
    const std::string key = normalizeMacKey(normMac);
    const std::string clean = sanitizeName(name);
    if (key.empty() || clean.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    const auto it = _deviceNames.find(key);
    if (it != _deviceNames.end() && it->second == clean) {
        return;
    }
    _deviceNames[key] = clean;
    (void)_saveDeviceNamesLocked();
}

std::string PersistentBtstackTlv::getDeviceName(const std::string& normMac) const {
    const std::string key = normalizeMacKey(normMac);
    if (key.empty()) {
        return {};
    }
    std::lock_guard<std::mutex> lock(_mutex);
    const auto it = _deviceNames.find(key);
    return (it != _deviceNames.end()) ? it->second : std::string{};
}

std::map<std::string, std::string> PersistentBtstackTlv::deviceNames() const {
    std::lock_guard<std::mutex> lock(_mutex);
    return _deviceNames;
}

void PersistentBtstackTlv::removeDeviceName(const std::string& normMac) {
    const std::string key = normalizeMacKey(normMac);
    if (key.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(_mutex);
    if (_deviceNames.erase(key) > 0) {
        (void)_saveDeviceNamesLocked();
    }
}

const btstack_tlv_t* PersistentBtstackTlv::btstackTlv() const noexcept {
    return &kPersistentBtstackTlvImpl;
}

void PersistentBtstackTlv::_loadDeviceNamesLocked() {
    _deviceNames.clear();
    const auto it = _tags.find(kDeviceNamesTag);
    if (it == _tags.end() || it->second.empty()) {
        return;
    }
    const std::string payload(reinterpret_cast<const char*>(it->second.data()), it->second.size());
    size_t pos = 0;
    while (pos < payload.size()) {
        const size_t eol = payload.find('\n', pos);
        const std::string line = (eol == std::string::npos)
            ? payload.substr(pos)
            : payload.substr(pos, eol - pos);
        pos = (eol == std::string::npos) ? payload.size() : (eol + 1);

        const size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0) {
            continue;
        }
        const std::string mac = normalizeMacKey(line.substr(0, tab));
        const std::string name = sanitizeName(line.substr(tab + 1));
        if (!mac.empty() && !name.empty()) {
            _deviceNames[mac] = name;
        }
    }
}

bool PersistentBtstackTlv::_saveDeviceNamesLocked() const {
    std::string payload;
    for (const auto& [mac, name] : _deviceNames) {
        payload.append(mac);
        payload.push_back('\t');
        payload.append(name);
        payload.push_back('\n');
    }
    if (payload.size() > kMaxValueSize) {
        return false;
    }

    auto& nonConstTags = const_cast<std::map<uint32_t, std::vector<uint8_t>>&>(_tags);
    if (payload.empty()) {
        nonConstTags.erase(kDeviceNamesTag);
    } else {
        const auto* raw = reinterpret_cast<const uint8_t*>(payload.data());
        nonConstTags[kDeviceNamesTag].assign(raw, raw + payload.size());
    }
    return _flushToDiskLocked();
}

bool PersistentBtstackTlv::_flushToDiskLocked() const {
    if (_filePath.empty()) {
        return false;
    }

    const std::wstring widePath = utf8ToWide(_filePath);
    const std::filesystem::path targetPath(widePath);
    std::error_code ec;
    if (targetPath.has_parent_path()) {
        std::filesystem::create_directories(targetPath.parent_path(), ec);
    }
    const std::wstring tmpPath = widePath + L".tmp";

    HANDLE h = CreateFileW(
        tmpPath.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }

    bool ok = writeExact(h, kTlvMagic.data(), static_cast<DWORD>(kTlvMagic.size()));
    for (const auto& [tag, value] : _tags) {
        if (!ok) {
            break;
        }
        if (value.empty() || value.size() > kMaxValueSize) {
            continue;
        }
        std::array<uint8_t, 8> entryHdr{};
        writeBigEndian32(entryHdr.data(), tag);
        writeBigEndian32(entryHdr.data() + 4, static_cast<uint32_t>(value.size()));
        ok = writeExact(h, entryHdr.data(), static_cast<DWORD>(entryHdr.size())) &&
             writeExact(h, value.data(), static_cast<DWORD>(value.size()));
    }

    if (ok) {
        ok = (FlushFileBuffers(h) != FALSE);
    }
    CloseHandle(h);

    if (!ok) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }

    if (!MoveFileExW(tmpPath.c_str(), widePath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

} // namespace sony::ldac
