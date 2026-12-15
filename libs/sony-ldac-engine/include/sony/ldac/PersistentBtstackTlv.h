#pragma once

extern "C" {
#include "btstack_tlv.h"
}

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace sony::ldac {

/// Crash-safe, atomic Windows TLV persistence store compatible with BTstack's `"BTstack\0"` binary format.
class PersistentBtstackTlv final {
public:
    static constexpr uint32_t kDeviceNamesTag = 0x53444E4Du; // 'SDNM'
    static constexpr uint32_t kMaxValueSize = 4096u;

    PersistentBtstackTlv() = default;
    ~PersistentBtstackTlv() = default;

    PersistentBtstackTlv(const PersistentBtstackTlv&) = delete;
    PersistentBtstackTlv& operator=(const PersistentBtstackTlv&) = delete;

    bool open(const std::string& filePath);
    void close() noexcept;

    [[nodiscard]] int getTag(uint32_t tag, uint8_t* buffer, uint32_t bufferSize) const;
    int storeTag(uint32_t tag, const uint8_t* data, uint32_t dataSize);
    void deleteTag(uint32_t tag);

    void setDeviceName(const std::string& normMac, const std::string& name);
    [[nodiscard]] std::string getDeviceName(const std::string& normMac) const;
    [[nodiscard]] std::map<std::string, std::string> deviceNames() const;
    void removeDeviceName(const std::string& normMac);

    [[nodiscard]] const btstack_tlv_t* btstackTlv() const noexcept;

private:
    bool _flushToDiskLocked() const;
    void _loadDeviceNamesLocked();
    bool _saveDeviceNamesLocked() const;

    mutable std::mutex _mutex;
    std::string _filePath;
    std::map<uint32_t, std::vector<uint8_t>> _tags;
    std::map<std::string, std::string> _deviceNames;
};

} // namespace sony::ldac
