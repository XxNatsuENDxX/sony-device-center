#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "sony/ldac/AacA2dpSpec.h"
#include "sony/ldac/AudioResampler.h"
#include "sony/ldac/AudioRingBuffer.h"
#include "sony/ldac/AvrcpMediaBridge.h"
#include "sony/ldac/LdacA2dpSpec.h"
#include "sony/ldac/LdacEncoder.h"
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
#include "sony/ldac/AacEncoder.h"
#include "sony/ldac/NativeLdacEngine.h"
#include "sony/ldac/PersistentBtstackTlv.h"
#include "sony/ldac/WinUsbAdapterProbe.h"
#include "sony/ldac/WinUsbDriverInstaller.h"
#include "sony/transport/SonyDeviceFilter.h"
#endif

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <thread>
#include <vector>

using namespace sony::ldac;

TEST_CASE("LdacA2dpSpec parses and negotiates Sony LDAC capabilities", "[ldac][spec]") {
    const auto localCaps = buildLocalLdacCapabilities();
    REQUIRE(localCaps.size() == 8u);
    REQUIRE(isLdacCodecInfo(localCaps));

    const auto parsed = parseLdacCapabilities(localCaps);
    REQUIRE(parsed.has_value());
    CHECK(parsed->vendorId == kLdacVendorId);
    CHECK(parsed->codecId == kLdacCodecId);
    CHECK(parsed->supportsSampleRate(44100u));
    CHECK(parsed->supportsSampleRate(48000u));
    CHECK(parsed->supportsSampleRate(88200u));
    CHECK(parsed->supportsSampleRate(96000u));
    CHECK(parsed->supportsChannelMode(kLdacChannelStereo));

    SECTION("Negotiates preferred sample rate and stereo channel mode") {
        std::array<uint8_t, 8> remote = localCaps;
        remote[6] = kLdacFreq48000 | kLdacFreq96000;
        remote[7] = kLdacChannelStereo | kLdacChannelDual;

        const auto neg96 = negotiateLdacConfig(remote, 96000u, kLdacChannelStereo);
        REQUIRE(neg96.has_value());
        CHECK(neg96->sampleRateHz == 96000u);
        CHECK(neg96->mediaCodecInfo[6] == kLdacFreq96000);
        CHECK(neg96->mediaCodecInfo[7] == kLdacChannelStereo);

        const auto neg441Fallback = negotiateLdacConfig(remote, 44100u, kLdacChannelStereo);
        REQUIRE(neg441Fallback.has_value());
        CHECK(neg441Fallback->sampleRateHz == 96000u);
    }

    SECTION("Rejects non-LDAC vendor codec descriptors") {
        std::array<uint8_t, 8> aptx = {0x4F, 0x00, 0x00, 0x00, 0x01, 0x00, 0x3C, 0x07};
        CHECK_FALSE(isLdacCodecInfo(aptx));
        CHECK_FALSE(parseLdacCapabilities(aptx).has_value());
        CHECK_FALSE(negotiateLdacConfig(aptx, 96000u, kLdacChannelStereo).has_value());
    }

    SECTION("Packs RTP 1-byte LDAC header with valid frame counts") {
        std::vector<uint8_t> out;
        const std::array<uint8_t, 4> encoded = {0xAA, 0x11, 0x22, 0x33};
        CHECK(packLdacRtpMediaPayload(3u, encoded, out));
        REQUIRE(out.size() == 5u);
        CHECK(out[0] == 0x03u);
        CHECK(out[1] == 0xAAu);

        CHECK_FALSE(packLdacRtpMediaPayload(0u, encoded, out));
        CHECK_FALSE(packLdacRtpMediaPayload(16u, encoded, out));
        CHECK_FALSE(packLdacRtpMediaPayload(1u, {}, out));
    }

    SECTION("Computes nominal bitrates per quality mode and base clock") {
        CHECK(qualityModeToBitrateKbps(LdacQualityMode::HighQuality, 96000u) == 990u);
        CHECK(qualityModeToBitrateKbps(LdacQualityMode::Standard, 48000u) == 660u);
        CHECK(qualityModeToBitrateKbps(LdacQualityMode::Mobile, 96000u) == 330u);
        CHECK(qualityModeToBitrateKbps(LdacQualityMode::HighQuality, 44100u) == 909u);
        CHECK(qualityModeToBitrateKbps(LdacQualityMode::Standard, 88200u) == 606u);
        CHECK(qualityModeToBitrateKbps(LdacQualityMode::Mobile, 44100u) == 303u);
    }
}

TEST_CASE("AudioRingBuffer handles wraparound, underruns, and overruns", "[ldac][ring]") {
    AudioRingBuffer ring(1024u);
    CHECK(ring.capacityFrames() == 1024u);
    CHECK(ring.availableFrames() == 0u);

    std::vector<float> in(700u * 2u);
    for (size_t i = 0; i < 700u; ++i) {
        in[i * 2u] = static_cast<float>(i);
        in[i * 2u + 1u] = -static_cast<float>(i);
    }
    CHECK(ring.push(in.data(), 700u) == 700u);
    CHECK(ring.availableFrames() == 700u);

    std::vector<float> out(500u * 2u);
    CHECK(ring.pop(out.data(), 500u) == 500u);
    CHECK(out[0] == 0.0f);
    CHECK(out[1] == 0.0f);
    CHECK(out[499u * 2u] == 499.0f);
    CHECK(out[499u * 2u + 1u] == -499.0f);
    CHECK(ring.availableFrames() == 200u);

    // Push 900 frames so index wraps across 1024 boundary (available 200 + 900 -> 824 max free -> 76 dropped).
    std::vector<float> wrapIn(900u * 2u, 0.25f);
    CHECK(ring.push(wrapIn.data(), 900u) == 824u);
    CHECK(ring.overrunCount() == 1u);

    std::vector<float> drain(1200u * 2u, 9.0f);
    CHECK(ring.pop(drain.data(), 1200u, true) == 1024u);
    CHECK(ring.underrunCount() == 1u);
    CHECK(drain[1024u * 2u] == 0.0f);
}

TEST_CASE("AudioResampler preserves continuity and channel separation", "[ldac][resampler]") {
    AudioResampler resampler;
    resampler.configure(48000u, 96000u);

    constexpr size_t kInFrames = 480u;
    std::vector<float> input(kInFrames * 2u);
    for (size_t i = 0; i < kInFrames; ++i) {
        const float phase = static_cast<float>(i) * 2.0f * 3.14159265f * 440.0f / 48000.0f;
        input[i * 2u] = 0.5f * std::sin(phase);
        input[i * 2u + 1u] = 0.25f * std::cos(phase);
    }

    std::vector<float> out1;
    std::vector<float> out2;
    resampler.process(std::span<const float>(input.data(), 240u * 2u), out1);
    resampler.process(std::span<const float>(input.data() + 240u * 2u, 240u * 2u), out2);

    const size_t totalOutFrames = (out1.size() + out2.size()) / 2u;
    CHECK(totalOutFrames >= 945u);
    CHECK(totalOutFrames <= 965u);

    // Confirm stereo separation wasn't collapsed across channels.
    double maxDiff = 0.0;
    for (size_t i = 0; i + 1 < out1.size(); i += 2) {
        maxDiff = std::max(maxDiff, static_cast<double>(std::abs(out1[i] - out1[i + 1])));
    }
    CHECK(maxDiff > 0.1);

    // Exercise downward conversion 48 -> 44.1 kHz
    AudioResampler down;
    down.configure(48000u, 44100u);
    std::vector<float> downOut;
    down.process(input, downOut);
    const size_t downFrames = downOut.size() / 2u;
    CHECK(downFrames >= 430u);
    CHECK(downFrames <= 445u);
}

TEST_CASE("LdacEncoder encodes real stereo audio with C libldac and switches quality live", "[ldac][libldac]") {
    LdacEncoder encoder;
    std::string error;
    REQUIRE(encoder.open(96000u, kLdacChannelStereo, 679, LdacQualityMode::HighQuality, &error));
    REQUIRE(error.empty());
    CHECK(encoder.pcmFramesPerCall() == 128);
    CHECK(encoder.pcmFramesPerEncodedFrame() == 256);
    CHECK(encoder.currentBitrateKbps() == 990);

    const size_t lsu = static_cast<size_t>(encoder.pcmFramesPerCall());
    std::vector<float> pcm(lsu * 2u);
    for (size_t i = 0; i < lsu; ++i) {
        const float phase = static_cast<float>(i) * 2.0f * 3.14159265f * 1000.0f / 96000.0f;
        pcm[i * 2u] = 0.4f * std::sin(phase);
        pcm[i * 2u + 1u] = 0.4f * std::cos(phase);
    }

    std::vector<uint8_t> encoded;
    int framesOut = 0;
    int consumed = 0;
    int totalPackets = 0;
    for (int iter = 0; iter < 8; ++iter) {
        REQUIRE(encoder.encode(pcm, encoded, framesOut, consumed, &error));
        CHECK(consumed == 128);
        if (!encoded.empty()) {
            REQUIRE(framesOut > 0);
            CHECK(encoded[0] == 0xAAu); // LDAC frame syncword
            ++totalPackets;
        }
    }
    CHECK(totalPackets > 0);

    CHECK(encoder.setQualityMode(LdacQualityMode::Mobile));
    for (int iter = 0; iter < 16; ++iter) {
        REQUIRE(encoder.encode(pcm, encoded, framesOut, consumed, &error));
    }
    CHECK(encoder.currentBitrateKbps() == 330);

    REQUIRE(encoder.open(48000u, kLdacChannelStereo, 679, LdacQualityMode::Standard, &error));
    CHECK(encoder.pcmFramesPerCall() == 128);
    CHECK(encoder.pcmFramesPerEncodedFrame() == 128);
    CHECK(encoder.currentBitrateKbps() == 660);

    REQUIRE(encoder.open(88200u, kLdacChannelStereo, 679, LdacQualityMode::Standard, &error));
    CHECK(encoder.pcmFramesPerEncodedFrame() == 256);

    REQUIRE(encoder.open(44100u, kLdacChannelStereo, 679, LdacQualityMode::Standard, &error));
    CHECK(encoder.pcmFramesPerEncodedFrame() == 128);
}

TEST_CASE("AacA2dpSpec builds capabilities, negotiates parameters, and packs RFC 3016 LATM payloads", "[aac][spec]") {
    const auto localCaps = buildLocalAacCapabilities();
    REQUIRE(localCaps.size() == 6u);
    CHECK(localCaps[0] == 0xC0u);
    CHECK(localCaps[1] == 0x01u);
    CHECK(localCaps[2] == 0x84u);
    CHECK(localCaps[3] == 0x84u);
    CHECK(localCaps[4] == 0xE2u);
    CHECK(localCaps[5] == 0x00u);

    SECTION("Negotiates object type, sample rate preference, and bitrate cap") {
        AacRemoteCapabilities remote{};
        remote.objectTypeBitmap = kAacEventObjMpeg2Lc | kAacEventObjMpeg4Lc;
        remote.samplingFrequencyBitmap = kAacEventFreq44100 | kAacEventFreq48000;
        remote.channelsBitmap = kAacEventChanStereo | kAacEventChanMono;
        remote.maxBitrateBps = 256000u;
        remote.vbrSupported = true;

        const auto neg48 = negotiateAacConfig(remote, 96000u, 680u);
        REQUIRE(neg48.has_value());
        CHECK(neg48->valid);
        CHECK(neg48->objectType == AacObjectType::Mpeg2Lc);
        CHECK(neg48->sampleRateHz == 48000u);
        CHECK(neg48->channels == 2u);
        CHECK(neg48->bitrateBps == 192000u);

        const auto neg441 = negotiateAacConfig(remote, 88200u, 680u);
        REQUIRE(neg441.has_value());
        CHECK(neg441->sampleRateHz == 44100u);

        // Falls back to MPEG-4 AAC LC and respects sink bitrate cap
        remote.objectTypeBitmap = kAacEventObjMpeg4Lc;
        remote.samplingFrequencyBitmap = kAacEventFreq44100;
        remote.maxBitrateBps = 128000u;
        const auto negCap = negotiateAacConfig(remote, 48000u, 680u);
        REQUIRE(negCap.has_value());
        CHECK(negCap->objectType == AacObjectType::Mpeg4Lc);
        CHECK(negCap->sampleRateHz == 44100u);
        CHECK(negCap->bitrateBps == 128000u);

        // Rejects mono-only or unsupported frequency masks
        auto monoOnly = remote;
        monoOnly.channelsBitmap = kAacEventChanMono;
        CHECK_FALSE(negotiateAacConfig(monoOnly, 48000u, 680u).has_value());

        auto badFreq = remote;
        badFreq.samplingFrequencyBitmap = 0x0001u; // 96 kHz only
        CHECK_FALSE(negotiateAacConfig(badFreq, 48000u, 680u).has_value());
    }

    SECTION("Packs RFC 3016 LATM AudioMuxElement bit-accurately at 48 kHz, 44.1 kHz, and 255-byte boundary") {
        auto extractBits = [](const std::vector<uint8_t>& buf, size_t bitOffset, int count) -> uint32_t {
            uint32_t val = 0u;
            for (int i = 0; i < count; ++i) {
                const size_t pos = bitOffset + static_cast<size_t>(i);
                const uint8_t bit = (buf[pos / 8u] >> (7u - (pos % 8u))) & 0x01u;
                val = (val << 1) | bit;
            }
            return val;
        };

        std::vector<uint8_t> out;
        const std::array<uint8_t, 4> sample4 = {0xDEu, 0xADu, 0xBEu, 0xEFu};
        REQUIRE(packAacLatmRtpPayload(48000u, 2u, sample4, out));
        REQUIRE(out.size() == 11u);
        CHECK(out[0] == 0x20u);
        CHECK(out[1] == 0x00u);
        CHECK(out[2] == 0x11u);
        CHECK(out[3] == 0x90u);
        CHECK(out[4] == 0x1Fu);
        CHECK((out[5] & 0xF8u) == 0xE0u);
        CHECK(extractBits(out, 45u, 8) == 4u);
        for (size_t i = 0; i < sample4.size(); ++i) {
            CHECK(extractBits(out, 53u + i * 8u, 8) == sample4[i]);
        }

        REQUIRE(packAacLatmRtpPayload(44100u, 2u, sample4, out));
        REQUIRE(out.size() == 11u);
        CHECK(out[2] == 0x12u);
        CHECK(out[3] == 0x10u);

        // 255-byte access unit requires two PayloadLengthInfo bytes: 0xFF followed by 0x00
        std::vector<uint8_t> frame255(255u);
        for (size_t i = 0; i < frame255.size(); ++i) {
            frame255[i] = static_cast<uint8_t>((i * 37u + 11u) & 0xFFu);
        }
        REQUIRE(packAacLatmRtpPayload(48000u, 2u, frame255, out));
        REQUIRE(out.size() == 263u);
        CHECK(extractBits(out, 45u, 8) == 0xFFu);
        CHECK(extractBits(out, 53u, 8) == 0x00u);
        for (size_t i = 0; i < frame255.size(); ++i) {
            CHECK(extractBits(out, 61u + i * 8u, 8) == frame255[i]);
        }

        CHECK_FALSE(packAacLatmRtpPayload(48000u, 2u, {}, out));
        CHECK_FALSE(packAacLatmRtpPayload(48000u, 1u, sample4, out));
        CHECK_FALSE(packAacLatmRtpPayload(96000u, 2u, sample4, out));
    }
}

TEST_CASE("AvrcpMediaBridge maps Sony AVRCP touch gestures and absolute volume", "[avrcp][touch]") {
    SECTION("Maps pressed AVRCP pass-through opcodes and ignores releases") {
        CHECK(mapAvrcpOperationId(kAvrcpOpPlay, true) == MediaTouchAction::PlayPause);
        CHECK(mapAvrcpOperationId(kAvrcpOpPause, true) == MediaTouchAction::PlayPause);
        CHECK(mapAvrcpOperationId(kAvrcpOpForward, true) == MediaTouchAction::NextTrack);
        CHECK(mapAvrcpOperationId(kAvrcpOpBackward, true) == MediaTouchAction::PreviousTrack);
        CHECK(mapAvrcpOperationId(kAvrcpOpFastForward, true) == MediaTouchAction::FastForward);
        CHECK(mapAvrcpOperationId(kAvrcpOpRewind, true) == MediaTouchAction::Rewind);
        CHECK(mapAvrcpOperationId(kAvrcpOpStop, true) == MediaTouchAction::Stop);
        CHECK(mapAvrcpOperationId(kAvrcpOpVolumeUp, true) == MediaTouchAction::VolumeUp);
        CHECK(mapAvrcpOperationId(kAvrcpOpVolumeDown, true) == MediaTouchAction::VolumeDown);
        CHECK(mapAvrcpOperationId(kAvrcpOpMute, true) == MediaTouchAction::Mute);

        CHECK(std::string(mediaTouchActionName(MediaTouchAction::FastForward)) == "FastForward");
        CHECK(std::string(mediaTouchActionName(MediaTouchAction::Rewind)) == "Rewind");

        const std::array<uint8_t, 10> allOps = {
            kAvrcpOpPlay, kAvrcpOpPause, kAvrcpOpForward, kAvrcpOpBackward,
            kAvrcpOpFastForward, kAvrcpOpRewind,
            kAvrcpOpStop, kAvrcpOpVolumeUp, kAvrcpOpVolumeDown, kAvrcpOpMute
        };
        for (uint8_t op : allOps) {
            CHECK(mapAvrcpOperationId(op, false) == MediaTouchAction::None);
        }

        CHECK(mapAvrcpOperationId(0x00u, true) == MediaTouchAction::None);
        CHECK(mapAvrcpOperationId(0xFFu, true) == MediaTouchAction::None);
    }

    SECTION("Computes clamped SMTC timeline seek targets without overflow") {
        const int64_t stepForward = 5LL * kWinRtTicksPerSecond;
        const int64_t stepBack = -5LL * kWinRtTicksPerSecond;
        const int64_t maxDuration = 120LL * kWinRtTicksPerSecond;

        CHECK(computeSeekTargetTicks(30LL * kWinRtTicksPerSecond, 0LL, maxDuration, stepForward)
              == 35LL * kWinRtTicksPerSecond);
        CHECK(computeSeekTargetTicks(30LL * kWinRtTicksPerSecond, 0LL, maxDuration, stepBack)
              == 25LL * kWinRtTicksPerSecond);

        // Clamps cleanly at start and end boundaries
        CHECK(computeSeekTargetTicks(2LL * kWinRtTicksPerSecond, 0LL, maxDuration, stepBack) == 0LL);
        CHECK(computeSeekTargetTicks(118LL * kWinRtTicksPerSecond, 0LL, maxDuration, stepForward) == maxDuration);

        // Handles inverted bounds and signed extrema without UB
        CHECK(computeSeekTargetTicks(50LL, 100LL, 10LL, 25LL) == 75LL);
        CHECK(computeSeekTargetTicks(std::numeric_limits<int64_t>::max(), 0LL, std::numeric_limits<int64_t>::max(), stepForward)
              == std::numeric_limits<int64_t>::max());
        CHECK(computeSeekTargetTicks(std::numeric_limits<int64_t>::min(), 0LL, maxDuration, stepBack) == 0LL);

        // Seek hold operation rejects non-seek opcodes and stops cleanly
        CHECK_FALSE(handleAvrcpSeekOperation(kAvrcpOpForward, true));
        CHECK(handleAvrcpSeekOperation(kAvrcpOpFastForward, false));
        CHECK(handleAvrcpSeekOperation(kAvrcpOpRewind, false));
        stopAvrcpSeek();
    }

    SECTION("Converts AVRCP 0..127 absolute volume and WASAPI scalar cleanly") {
        CHECK(avrcpAbsoluteVolumeToScalar(0u) == Catch::Approx(0.0f));
        CHECK(avrcpAbsoluteVolumeToScalar(127u) == Catch::Approx(1.0f));
        CHECK(avrcpAbsoluteVolumeToScalar(200u) == Catch::Approx(1.0f));
        CHECK(avrcpAbsoluteVolumeToScalar(64u) == Catch::Approx(64.0f / 127.0f).margin(1e-5));

        CHECK(scalarToAvrcpAbsoluteVolume(-0.5f) == 0u);
        CHECK(scalarToAvrcpAbsoluteVolume(0.0f) == 0u);
        CHECK(scalarToAvrcpAbsoluteVolume(0.5f) == 64u);
        CHECK(scalarToAvrcpAbsoluteVolume(1.0f) == 127u);
        CHECK(scalarToAvrcpAbsoluteVolume(1.5f) == 127u);
        CHECK(scalarToAvrcpAbsoluteVolume(std::numeric_limits<float>::quiet_NaN()) == 0u);

        for (uint16_t vol = 0u; vol <= 127u; ++vol) {
            const float scalar = avrcpAbsoluteVolumeToScalar(static_cast<uint8_t>(vol));
            CHECK(scalarToAvrcpAbsoluteVolume(scalar) == vol);
        }
    }

#ifdef _WIN32
    SECTION("Queries default WASAPI output endpoint volume safely") {
        const auto vol = getWindowsOutputVolumeScalar("");
        if (vol.has_value()) {
            CHECK(*vol >= 0.0f);
            CHECK(*vol <= 1.0f);
        }
    }
#endif
}

#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
TEST_CASE("NativeLdacEngine blocks non-Sony devices and handles unpair safely offline", "[ldac][safety]") {
    NativeLdacEngine engine;
    engine.connectAndStream("4B:EE:93:AC:21:C1", 96000u, LdacQualityMode::HighQuality, "");
    const auto blockedSnap = engine.statusSnapshot();
    CHECK_FALSE(blockedSnap.streaming);
    CHECK(blockedSnap.lastError.find("BTstack") != std::string::npos);

    engine.unpairDevice("00:18:13:11:22:33");
    const auto unpairSnap = engine.statusSnapshot();
    CHECK(unpairSnap.stateText.find("00:18:13:11:22:33") != std::string::npos);
    CHECK_THROWS(engine.open(sony::transport::DeviceAddress("4B:EE:93:AC:21:C1")));
}

TEST_CASE("WinUSB driver installer validates USB instance IDs strictly", "[ldac][winusb]") {
    CHECK(isValidUsbBluetoothInstanceId("USB\\VID_8087&PID_07DC\\6&16321071&0&11"));
    CHECK(isValidUsbBluetoothInstanceId("usb\\vid_0bda&pid_8771\\00e04c000001"));
    CHECK_FALSE(isValidUsbBluetoothInstanceId(""));
    CHECK_FALSE(isValidUsbBluetoothInstanceId("BTHENUM\\Dev_A8E6E86770A3"));
    CHECK_FALSE(isValidUsbBluetoothInstanceId("USB\\VID_8087&PID_07DC\\bad\"quote"));
    CHECK_FALSE(isValidUsbBluetoothInstanceId("USB\\VID_8087&PID_07DC\\bad && calc"));
    CHECK_FALSE(isValidUsbBluetoothInstanceId("USB\\VID_8087&PID_07DC\\space inside"));

    const auto badInstall = installWinUsbDriverElevated("BAD\\ID");
    CHECK_FALSE(badInstall.success);
    const auto badUninstall = uninstallWinUsbDriverElevated("BAD\\ID");
    CHECK_FALSE(badUninstall.success);
    const auto badUac = runWinUsbDriverOperationViaUac("", true, "BAD\\ID");
    CHECK_FALSE(badUac.success);
}

TEST_CASE("Bluetooth USB adapter probe enumerates adapters safely", "[ldac][winusb]") {
    const auto adapters = enumerateBluetoothUsbAdapters();
    for (const auto& adapter : adapters) {
        CHECK_FALSE(adapter.instanceId.empty());
        CHECK(isValidUsbBluetoothInstanceId(adapter.instanceId));
        CHECK_FALSE(adapter.chipsetHint.empty());
    }
}

TEST_CASE("AacEncoder encodes real stereo PCM with Windows Media Foundation into valid LATM RTP packets", "[aac][mf]") {
    AacEncoder encoder;
    std::string error;
    REQUIRE(encoder.open(48000u, 192000u, &error));
    REQUIRE(error.empty());
    CHECK(encoder.isOpen());
    CHECK(encoder.sampleRateHz() == 48000u);
    CHECK(encoder.activeBitrateBps() == 192000u);

    constexpr size_t kFramesPerBlock = AacEncoder::pcmFramesPerAccessUnit();
    std::vector<float> pcm(kFramesPerBlock * 2u);
    std::vector<std::vector<uint8_t>> allRawFrames;
    std::vector<std::vector<uint8_t>> batchFrames;

    for (int block = 0; block < 10; ++block) {
        for (size_t i = 0; i < kFramesPerBlock; ++i) {
            const size_t sampleIdx = static_cast<size_t>(block) * kFramesPerBlock + i;
            const float t = static_cast<float>(sampleIdx) / 48000.0f;
            pcm[i * 2u] = 0.45f * std::sin(2.0f * 3.14159265f * 440.0f * t);
            pcm[i * 2u + 1u] = 0.45f * std::sin(2.0f * 3.14159265f * 880.0f * t);
        }
        REQUIRE(encoder.encode(pcm, batchFrames, &error));
        allRawFrames.insert(allRawFrames.end(), batchFrames.begin(), batchFrames.end());
    }
    REQUIRE(encoder.flush(batchFrames, &error));
    allRawFrames.insert(allRawFrames.end(), batchFrames.begin(), batchFrames.end());

    CHECK(allRawFrames.size() >= 8u);
    std::vector<uint8_t> latm;
    for (const auto& raw : allRawFrames) {
        CHECK_FALSE(raw.empty());
        REQUIRE(packAacLatmRtpPayload(48000u, 2u, raw, latm));
        CHECK(latm.size() <= 680u);
        CHECK(latm[0] == 0x20u);
        CHECK(latm[2] == 0x11u);
    }

    REQUIRE(encoder.open(44100u, 128000u, &error));
    CHECK(encoder.sampleRateHz() == 44100u);
    CHECK(encoder.activeBitrateBps() == 128000u);
    REQUIRE(encoder.encode(pcm, batchFrames, &error));
    REQUIRE(encoder.flush(batchFrames, &error));
}

TEST_CASE("WinUSB driver package inspection and offline staging work in app folder", "[ldac][winusb]") {
    namespace fs = std::filesystem;
    const fs::path tempRoot =
        fs::temp_directory_path() / ("sony-winusb-stage-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::remove_all(tempRoot, ec);
    fs::create_directories(tempRoot, ec);
    REQUIRE_FALSE(ec);

    const auto cleanup = [&]() {
        std::error_code rmEc;
        fs::remove_all(tempRoot, rmEc);
    };

    const WinUsbDriverPackageInfo emptyPkg = inspectWinUsbDriverPackage(tempRoot.string());
    CHECK(emptyPkg.driverDirectory.find("drivers") != std::string::npos);
    CHECK(emptyPkg.driverDirectory.find("winusb") != std::string::npos);
    CHECK_FALSE(emptyPkg.hasLocalBundle);
    CHECK_FALSE(emptyPkg.hasLocalCatalog);
    CHECK(emptyPkg.hasInboxWinUsb);
    CHECK(emptyPkg.readyOffline);

    const WinUsbDriverOpResult staged = stageLocalWinUsbDriverFiles(tempRoot.string());
    INFO(staged.message);
    REQUIRE(staged.success);

    const fs::path driverDir = tempRoot / "drivers" / "winusb";
    CHECK(fs::is_regular_file(driverDir / "winusb.inf"));
    CHECK(fs::is_regular_file(driverDir / "winusb.sys"));
    CHECK(fs::is_regular_file(driverDir / "winusb-manifest.txt"));

    const WinUsbDriverPackageInfo stagedPkg = inspectWinUsbDriverPackage(tempRoot.string());
    CHECK(stagedPkg.hasLocalBundle);
    CHECK(stagedPkg.readyOffline);

    {
        std::ofstream catOut((driverDir / "test.cat").c_str(), std::ios::binary);
        catOut << "dummycat";
    }

    const WinUsbDriverPackageInfo fullPkg = inspectWinUsbDriverPackage(tempRoot.string());
    CHECK(fullPkg.hasLocalCatalog);

    const auto btAdapters = enumerateBluetoothUsbAdapters();
    for (const auto& adapter : btAdapters) {
        std::string selectedDesc;
        CHECK(canSelectWinUsbDriverForAdapter(adapter.instanceId, &selectedDesc));
        CHECK(selectedDesc.find("WinUsb") != std::string::npos);
    }

    cleanup();
}

TEST_CASE("A2DP signaling and HCI auth failure classification handles status 102 and stale keys", "[ldac][retry]") {
    CHECK(isRecoverableHciAuthFailure(0x05u));
    CHECK(isRecoverableHciAuthFailure(0x06u));
    CHECK(isRecoverableHciAuthFailure(0x18u));
    CHECK_FALSE(isRecoverableHciAuthFailure(0x04u));
    CHECK_FALSE(isRecoverableHciAuthFailure(0x08u));
    CHECK_FALSE(isRecoverableHciAuthFailure(0x13u));

    CHECK(classifyA2dpSignalingFailure(102u, 0, 0, false) == A2dpConnectFailureAction::DropKeyAndRetry);
    CHECK(classifyA2dpSignalingFailure(102u, 1, 0, false) == A2dpConnectFailureAction::DropKeyAndRetry);
    CHECK(classifyA2dpSignalingFailure(102u, 2, 0, false) == A2dpConnectFailureAction::Fail);

    CHECK(classifyA2dpSignalingFailure(99u, 0, 0, false) == A2dpConnectFailureAction::DropKeyAndRetry);
    CHECK(classifyA2dpSignalingFailure(99u, 1, 0, false) == A2dpConnectFailureAction::DropKeyAndRetry);
    CHECK(classifyA2dpSignalingFailure(99u, 2, 0, false) == A2dpConnectFailureAction::Fail);

    CHECK(classifyA2dpSignalingFailure(103u, 0, 0, false) == A2dpConnectFailureAction::RetryKeepKey);
    CHECK(classifyA2dpSignalingFailure(103u, 0, 1, false) == A2dpConnectFailureAction::RetryKeepKey);
    CHECK(classifyA2dpSignalingFailure(103u, 0, 2, false) == A2dpConnectFailureAction::RetryKeepKey);
    CHECK(classifyA2dpSignalingFailure(103u, 0, 3, false) == A2dpConnectFailureAction::Fail);

    CHECK(classifyA2dpSignalingFailure(105u, 0, 0, false) == A2dpConnectFailureAction::RetryKeepKey);
    CHECK(classifyA2dpSignalingFailure(105u, 0, 0, true) == A2dpConnectFailureAction::Fail);

    CHECK(classifyA2dpSignalingFailure(106u, 0, 0, false) == A2dpConnectFailureAction::RetryKeepKey);
    CHECK(classifyA2dpSignalingFailure(106u, 0, 0, true) == A2dpConnectFailureAction::Fail);

    CHECK(classifyA2dpSignalingFailure(4u, 0, 0, false) == A2dpConnectFailureAction::Fail);

    CHECK(shouldRetryInquiryCancelWait(0));
    CHECK(shouldRetryInquiryCancelWait(1));
    CHECK(shouldRetryInquiryCancelWait(2));
    CHECK_FALSE(shouldRetryInquiryCancelWait(3));

    CHECK_FALSE(shouldRetryAvdtpEstablishBusy(0, false));
    CHECK(shouldRetryAvdtpEstablishBusy(0, true));
    CHECK(shouldRetryAvdtpEstablishBusy(3, true));
    CHECK_FALSE(shouldRetryAvdtpEstablishBusy(4, true));
}

TEST_CASE("PersistentBtstackTlv persists link keys and device names across restarts", "[ldac][tlv]") {
    namespace fs = std::filesystem;
    const fs::path tempDir =
        fs::temp_directory_path() / ("sony-tlv-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path tlvPath = tempDir / "btstack-tlv-test.tlv";
    std::error_code ec;
    fs::remove_all(tempDir, ec);

    const auto cleanup = [&]() {
        std::error_code rmEc;
        fs::remove_all(tempDir, rmEc);
    };

    constexpr uint32_t kTag0 = 0x42544C00u; // 'BTL\0'
    constexpr uint32_t kTag1 = 0x42544C01u; // 'BTL\x01'
    const std::array<uint8_t, 27> key0 = {
        1, 0, 0, 0, 0xA8, 0xE6, 0xE8, 0x67, 0x70, 0xA3,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 4
    };
    const std::array<uint8_t, 27> key1 = {
        2, 0, 0, 0, 0x00, 0x18, 0x09, 0x11, 0x22, 0x33,
        0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
        0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 5
    };

    {
        PersistentBtstackTlv tlv;
        REQUIRE(tlv.open(tlvPath.string()));
        const btstack_tlv_t* impl = tlv.btstackTlv();
        REQUIRE(impl != nullptr);
        CHECK(impl->store_tag(&tlv, kTag0, key0.data(), static_cast<uint32_t>(key0.size())) == 0);
        CHECK(impl->store_tag(&tlv, kTag1, key1.data(), static_cast<uint32_t>(key1.size())) == 0);
        tlv.setDeviceName("a8:e6:e8:67:70:a3", "ULT WEAR\r\n");
        tlv.setDeviceName("00:18:09:11:22:33", "WH-1000XM5");
        CHECK(impl->get_tag(&tlv, kTag0, nullptr, 0u) == static_cast<int>(key0.size()));
        tlv.close();
    }

    {
        PersistentBtstackTlv reopened;
        REQUIRE(reopened.open(tlvPath.string()));
        const btstack_tlv_t* impl = reopened.btstackTlv();
        REQUIRE(impl != nullptr);

        std::array<uint8_t, 27> read0{};
        std::array<uint8_t, 27> read1{};
        CHECK(impl->get_tag(&reopened, kTag0, nullptr, 0u) == static_cast<int>(key0.size()));
        CHECK(impl->get_tag(&reopened, kTag0, read0.data(), static_cast<uint32_t>(read0.size())) == static_cast<int>(key0.size()));
        CHECK(impl->get_tag(&reopened, kTag1, read1.data(), static_cast<uint32_t>(read1.size())) == static_cast<int>(key1.size()));
        CHECK(read0 == key0);
        CHECK(read1 == key1);
        CHECK(reopened.getDeviceName("A8:E6:E8:67:70:A3") == "ULT WEAR");
        CHECK(reopened.getDeviceName("00:18:09:11:22:33") == "WH-1000XM5");

        impl->delete_tag(&reopened, kTag0);
        reopened.removeDeviceName("A8:E6:E8:67:70:A3");
        reopened.close();
    }

    {
        PersistentBtstackTlv third;
        REQUIRE(third.open(tlvPath.string()));
        const btstack_tlv_t* impl = third.btstackTlv();
        REQUIRE(impl != nullptr);

        std::array<uint8_t, 27> read1{};
        CHECK(impl->get_tag(&third, kTag0, nullptr, 0u) == 0);
        CHECK(third.getDeviceName("A8:E6:E8:67:70:A3").empty());
        CHECK(impl->get_tag(&third, kTag1, read1.data(), static_cast<uint32_t>(read1.size())) == static_cast<int>(key1.size()));
        CHECK(read1 == key1);
        CHECK(third.getDeviceName("00:18:09:11:22:33") == "WH-1000XM5");
        third.close();
    }

    {
        const fs::path legacyPath = tempDir / "btstack-tlv-legacy.tlv";
        std::vector<uint8_t> legacyBytes = {'B', 'T', 's', 't', 'a', 'c', 'k', '\0'};
        auto appendRecord = [&legacyBytes](uint32_t tag, const uint8_t* data, uint32_t len) {
            legacyBytes.push_back(static_cast<uint8_t>((tag >> 24) & 0xFFu));
            legacyBytes.push_back(static_cast<uint8_t>((tag >> 16) & 0xFFu));
            legacyBytes.push_back(static_cast<uint8_t>((tag >> 8) & 0xFFu));
            legacyBytes.push_back(static_cast<uint8_t>(tag & 0xFFu));
            legacyBytes.push_back(static_cast<uint8_t>((len >> 24) & 0xFFu));
            legacyBytes.push_back(static_cast<uint8_t>((len >> 16) & 0xFFu));
            legacyBytes.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
            legacyBytes.push_back(static_cast<uint8_t>(len & 0xFFu));
            if (data && len > 0) {
                legacyBytes.insert(legacyBytes.end(), data, data + len);
            }
        };

        constexpr uint32_t kTagE = 0x42544C0Eu; // 'BTL\x0E'
        const std::array<uint8_t, 32> firstKey32 = {
            0x02, 0x00, 0x00, 0x00, 0xA8, 0xE6, 0xE8, 0x67,
            0x70, 0xA3, 0x0E, 0x8C, 0xBC, 0xF8, 0x19, 0x39,
            0x0C, 0xD8, 0xAF, 0x80, 0x54, 0x1F, 0x88, 0x2C,
            0x19, 0x20, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00
        };
        const std::array<uint8_t, 32> replacementKey32 = {
            0x02, 0x00, 0x00, 0x00, 0xA8, 0xE6, 0xE8, 0x67,
            0x70, 0xA3, 0xD2, 0xE4, 0x85, 0x00, 0x6D, 0xBD,
            0x07, 0xC9, 0x02, 0x83, 0x22, 0x42, 0xD1, 0x47,
            0xA5, 0x4E, 0xFF, 0x6B, 0x04, 0x00, 0x00, 0x00
        };

        appendRecord(kTagE, firstKey32.data(), static_cast<uint32_t>(firstKey32.size()));
        appendRecord(kTagE, nullptr, 0u);
        appendRecord(kTagE, replacementKey32.data(), static_cast<uint32_t>(replacementKey32.size()));

        {
            std::ofstream out(legacyPath, std::ios::binary | std::ios::trunc);
            REQUIRE(out.is_open());
            out.write(reinterpret_cast<const char*>(legacyBytes.data()), static_cast<std::streamsize>(legacyBytes.size()));
        }

        PersistentBtstackTlv migrated;
        REQUIRE(migrated.open(legacyPath.string()));
        const btstack_tlv_t* impl = migrated.btstackTlv();
        std::array<uint8_t, 32> read32{};
        CHECK(impl->get_tag(&migrated, kTagE, nullptr, 0u) == 32);
        CHECK(impl->get_tag(&migrated, kTagE, read32.data(), static_cast<uint32_t>(read32.size())) == 32);
        CHECK(read32 == replacementKey32);

        migrated.setDeviceName("A8:E6:E8:67:70:A3", "ULT WEAR");
        migrated.close();

        PersistentBtstackTlv compacted;
        REQUIRE(compacted.open(legacyPath.string()));
        const btstack_tlv_t* implCompacted = compacted.btstackTlv();
        read32.fill(0u);
        CHECK(implCompacted->get_tag(&compacted, kTagE, read32.data(), static_cast<uint32_t>(read32.size())) == 32);
        CHECK(read32 == replacementKey32);
        CHECK(compacted.getDeviceName("A8:E6:E8:67:70:A3") == "ULT WEAR");
        compacted.close();
    }

    cleanup();
}

TEST_CASE("A2DP codec selection priority and renegotiation rules honor user choice", "[ldac][codec]") {
    using sony::ldac::ActiveA2dpCodec;
    using sony::ldac::PreferredA2dpCodec;

    const auto autoOrder = sony::ldac::codecSelectionOrder(PreferredA2dpCodec::Auto);
    CHECK(autoOrder == std::array<ActiveA2dpCodec, 3>{ActiveA2dpCodec::Ldac, ActiveA2dpCodec::Aac, ActiveA2dpCodec::Sbc});

    const auto ldacOrder = sony::ldac::codecSelectionOrder(PreferredA2dpCodec::Ldac);
    CHECK(ldacOrder == std::array<ActiveA2dpCodec, 3>{ActiveA2dpCodec::Ldac, ActiveA2dpCodec::Aac, ActiveA2dpCodec::Sbc});

    const auto aacOrder = sony::ldac::codecSelectionOrder(PreferredA2dpCodec::Aac);
    CHECK(aacOrder == std::array<ActiveA2dpCodec, 3>{ActiveA2dpCodec::Aac, ActiveA2dpCodec::Sbc, ActiveA2dpCodec::Ldac});

    const auto sbcOrder = sony::ldac::codecSelectionOrder(PreferredA2dpCodec::Sbc);
    CHECK(sbcOrder == std::array<ActiveA2dpCodec, 3>{ActiveA2dpCodec::Sbc, ActiveA2dpCodec::Aac, ActiveA2dpCodec::Ldac});

    // Renegotiate when connected on LDAC and user picks AAC or SBC (when remote supports them)
    CHECK(sony::ldac::shouldRenegotiateA2dpCodec(PreferredA2dpCodec::Aac, ActiveA2dpCodec::Ldac, true, true, true));
    CHECK(sony::ldac::shouldRenegotiateA2dpCodec(PreferredA2dpCodec::Sbc, ActiveA2dpCodec::Ldac, true, true, true));
    CHECK_FALSE(sony::ldac::shouldRenegotiateA2dpCodec(PreferredA2dpCodec::Ldac, ActiveA2dpCodec::Ldac, true, true, true));
    // Never renegotiate if remote doesn't support requested codec or stream isn't active
    CHECK_FALSE(sony::ldac::shouldRenegotiateA2dpCodec(PreferredA2dpCodec::Ldac, ActiveA2dpCodec::Aac, false, true, true));
    CHECK_FALSE(sony::ldac::shouldRenegotiateA2dpCodec(PreferredA2dpCodec::Aac, ActiveA2dpCodec::None, true, true, true));
    // Auto upgrades back to LDAC if currently on AAC/SBC and remote supports LDAC
    CHECK(sony::ldac::shouldRenegotiateA2dpCodec(PreferredA2dpCodec::Auto, ActiveA2dpCodec::Aac, true, true, true));

    // Incoming SET_CONFIGURATION filtering enforces explicit codec choice
    CHECK(sony::ldac::isIncomingCodecAcceptableForPreference(PreferredA2dpCodec::Auto, ActiveA2dpCodec::Ldac));
    CHECK(sony::ldac::isIncomingCodecAcceptableForPreference(PreferredA2dpCodec::Aac, ActiveA2dpCodec::Aac));
    CHECK_FALSE(sony::ldac::isIncomingCodecAcceptableForPreference(PreferredA2dpCodec::Aac, ActiveA2dpCodec::Ldac));
    CHECK_FALSE(sony::ldac::isIncomingCodecAcceptableForPreference(PreferredA2dpCodec::Sbc, ActiveA2dpCodec::Aac));
}

TEST_CASE("Live WinUSB BTstack scan diagnostic", "[.hardware]") {
    const auto adapters = enumerateWinUsbBluetoothAdapters();
    std::cout << "[HW] WinUSB adapters found: " << adapters.size() << std::endl;
    for (const auto& a : adapters) {
        std::cout << "  - " << a.friendlyName
                  << " (VID=" << std::hex << a.vendorId << " PID=" << a.productId << std::dec
                  << ", bt=" << (a.knownBluetoothVendor ? "yes" : "no")
                  << ", path=" << a.devicePath << ")" << std::endl;
    }

    NativeLdacEngine engine;
    std::string startErr;
    const bool started = engine.start(&startErr);
    std::cout << "[HW] engine.start() -> " << (started ? "true" : "false")
              << " err=\"" << startErr << "\"" << std::endl;

    NativeLdacStatus snap = engine.statusSnapshot();
    for (int i = 0; i < 16 && !snap.hciReady && snap.engineRunning; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        snap = engine.statusSnapshot();
    }
    std::cout << "[HW] After wait: running=" << snap.engineRunning
              << " hciReady=" << snap.hciReady
              << " addr=" << snap.localAdapterAddress
              << " state=\"" << snap.stateText << "\""
              << " lastError=\"" << snap.lastError << "\"" << std::endl;

    if (snap.hciReady) {
        engine.startScan();
        for (int i = 0; i < 40; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            snap = engine.statusSnapshot();
            if (i >= 4 && !snap.scanning) {
                break;
            }
        }
        std::cout << "[HW] Discovered BT devices: " << snap.discoveredDevices.size() << std::endl;
        for (const auto& d : snap.discoveredDevices) {
            sony::transport::DiscoveredDevice td;
            td.name = d.name;
            td.address = sony::transport::DeviceAddress(d.address);
            const bool isSony = sony::transport::isSonyCandidate(td);
            std::cout << "  * " << (d.name.empty() ? "<unnamed>" : d.name)
                      << " [" << d.address << "] rssi=" << d.rssi
                      << " audioSink=" << (d.supportsAudioSink ? "yes" : "no")
                      << " sonyCandidate=" << (isSony ? "YES" : "no") << std::endl;
        }
    }

    engine.stop();
    CHECK(adapters.size() >= 0u);
}

TEST_CASE("Live WinUSB BTstack Sony pair and LDAC connect diagnostic", "[.hardware-pair]") {
    const auto adapters = enumerateWinUsbBluetoothAdapters();
    std::cout << "[HW-PAIR] WinUSB adapters found: " << adapters.size() << std::endl;

    NativeLdacEngine engine;
    std::string startErr;
    const bool started = engine.start(&startErr);
    std::cout << "[HW-PAIR] engine.start() -> " << (started ? "true" : "false")
              << " err=\"" << startErr << "\"" << std::endl;

    NativeLdacStatus snap = engine.statusSnapshot();
    for (int i = 0; i < 16 && !snap.hciReady && snap.engineRunning; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        snap = engine.statusSnapshot();
    }
    std::cout << "[HW-PAIR] After wait: running=" << snap.engineRunning
              << " hciReady=" << snap.hciReady
              << " addr=" << snap.localAdapterAddress
              << " state=\"" << snap.stateText << "\"" << std::endl;

    if (snap.hciReady) {
        engine.startScan();
        for (int i = 0; i < 40; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            snap = engine.statusSnapshot();
            if (i >= 4 && !snap.scanning) {
                break;
            }
        }

        std::cout << "[HW-PAIR] Discovered BT devices: " << snap.discoveredDevices.size() << std::endl;
        DiscoveredBtDevice target;
        bool foundTarget = false;
        for (const auto& d : snap.discoveredDevices) {
            sony::transport::DiscoveredDevice td;
            td.name = d.name;
            td.address = sony::transport::DeviceAddress(d.address);
            const bool isSony = sony::transport::isSonyCandidate(td);
            std::cout << "  * " << (d.name.empty() ? "<unnamed>" : d.name)
                      << " [" << d.address << "] rssi=" << d.rssi
                      << " audioSink=" << (d.supportsAudioSink ? "yes" : "no")
                      << " sonyCandidate=" << (isSony ? "YES" : "no") << std::endl;
            if (isSony && (!foundTarget || (d.supportsAudioSink && !target.supportsAudioSink))) {
                target = d;
                foundTarget = true;
            }
        }

        if (foundTarget) {
            std::cout << "[HW-PAIR] Pairing & connecting A2DP/LDAC to: "
                      << (target.name.empty() ? "<unnamed>" : target.name)
                      << " [" << target.address << "] rssi=" << target.rssi << std::endl;
            engine.connectAndStream(target.address, 96000u, LdacQualityMode::HighQuality, "");

            std::string prevState;
            std::string prevCodec;
            std::string prevError;
            bool prevStreaming = false;
            int streamingPolls = 0;
            for (int i = 0; i < 40; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                snap = engine.statusSnapshot();
                if (snap.stateText != prevState ||
                    snap.streaming != prevStreaming ||
                    snap.activeCodecSummary != prevCodec ||
                    snap.lastError != prevError) {
                    std::cout << "[HW-PAIR] t=" << ((i + 1) * 0.5) << "s"
                              << " streaming=" << (snap.streaming ? "yes" : "no")
                              << " state=\"" << snap.stateText << "\""
                              << " codec=\"" << snap.activeCodecSummary << "\""
                              << " rate=" << snap.activeSampleRateHz
                              << " kbps=" << snap.activeBitrateKbps
                              << " packets=" << snap.packetsSent
                              << " err=\"" << snap.lastError << "\"" << std::endl;
                    prevState = snap.stateText;
                    prevStreaming = snap.streaming;
                    prevCodec = snap.activeCodecSummary;
                    prevError = snap.lastError;
                }
                if (snap.streaming) {
                    ++streamingPolls;
                    if (streamingPolls >= 2) {
                        break;
                    }
                } else {
                    streamingPolls = 0;
                }
                if (i >= 12 && !snap.lastError.empty()) {
                    break;
                }
            }

            try {
                std::cout << "[HW-PAIR] Attempting simultaneous Sony RFCOMM open..." << std::endl;
                engine.open(sony::transport::DeviceAddress(target.address));
                std::cout << "[HW-PAIR] RFCOMM connected=" << (engine.isConnected() ? "true" : "false") << std::endl;
                engine.close();
            } catch (const std::exception& ex) {
                std::cout << "[HW-PAIR] RFCOMM error: " << ex.what() << std::endl;
            }

            engine.stopStream();
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        } else {
            std::cout << "[HW-PAIR] No Sony candidate found during scan." << std::endl;
        }
    }

    engine.stop();
    std::cout << "[HW-PAIR] engine.stop() returned cleanly." << std::endl;
    CHECK(adapters.size() >= 0u);
}

TEST_CASE("Live WinUSB mid-scan GUI connect flow succeeds across 3 consecutive cycles", "[.hardware-gui-flow]") {
    const auto adapters = enumerateWinUsbBluetoothAdapters();
    REQUIRE_FALSE(adapters.empty());

    NativeLdacEngine engine;
    std::string startErr;
    REQUIRE(engine.start(&startErr));

    NativeLdacStatus snap = engine.statusSnapshot();
    for (int i = 0; i < 16 && !snap.hciReady && snap.engineRunning; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        snap = engine.statusSnapshot();
    }
    REQUIRE(snap.hciReady);

    for (int cycle = 1; cycle <= 3; ++cycle) {
        std::cout << "[HW-GUI] === Cycle " << cycle << "/3: starting scan ===" << std::endl;
        engine.startScan();

        DiscoveredBtDevice target;
        bool foundTarget = false;
        for (int i = 0; i < 80; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            snap = engine.statusSnapshot();
            if (cycle == 1 || i >= 3) {
                for (const auto& d : snap.discoveredDevices) {
                    if (d.isSonyCandidate && (!foundTarget || (d.supportsAudioSink && !target.supportsAudioSink))) {
                        target = d;
                        foundTarget = true;
                    }
                }
                if (foundTarget) {
                    break;
                }
            }
        }
        INFO("Cycle " << cycle << " failed to discover a Sony headset");
        REQUIRE(foundTarget);

        std::cout << "[HW-GUI] Cycle " << cycle << " mid-scan (scanning=" << (snap.scanning ? "yes" : "no")
                  << ") connecting to " << (target.name.empty() ? "<unnamed>" : target.name)
                  << " [" << target.address << "]" << std::endl;
        engine.connectAndStream(target.address, 96000u, LdacQualityMode::HighQuality, "");
        const uint64_t expectedGen = engine.statusSnapshot().connectGeneration;

        bool streamingOk = false;
        std::string lastErr;
        for (int i = 0; i < 80; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            snap = engine.statusSnapshot();
            if (snap.connectGeneration == expectedGen && !snap.lastError.empty()) {
                lastErr = snap.lastError;
                break;
            }
            if (snap.streaming && snap.packetsSent > 0u) {
                streamingOk = true;
                break;
            }
        }
        INFO("Cycle " << cycle << " A2DP connect error: " << lastErr << " state=" << snap.stateText);
        REQUIRE(streamingOk);

        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        engine.open(sony::transport::DeviceAddress(target.address));
        const bool rfcommOk = engine.isConnected();
        CHECK(rfcommOk);
        engine.close();

        std::cout << "[HW-GUI] Cycle " << cycle << " OK: codec=\"" << snap.activeCodecSummary
                  << "\" packets=" << snap.packetsSent
                  << " rfcomm=" << (rfcommOk ? "true" : "false") << std::endl;

        engine.stopStream();
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    }

    engine.stop();
}

TEST_CASE("Live WinUSB BTstack hydrates stored paired devices across restarts without scanning", "[.hardware-persistence]") {
    const auto adapters = enumerateWinUsbBluetoothAdapters();
    REQUIRE_FALSE(adapters.empty());

    for (int restart = 1; restart <= 2; ++restart) {
        NativeLdacEngine engine;
        std::string startErr;
        REQUIRE(engine.start(&startErr));

        NativeLdacStatus snap = engine.statusSnapshot();
        for (int i = 0; i < 16 && !snap.hciReady && snap.engineRunning; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            snap = engine.statusSnapshot();
        }
        REQUIRE(snap.hciReady);

        std::cout << "[HW-PERSIST] Restart " << restart << "/2: localAddr=" << snap.localAdapterAddress
                  << " hydratedDevices=" << snap.discoveredDevices.size() << std::endl;
        for (const auto& d : snap.discoveredDevices) {
            std::cout << "  * " << (d.name.empty() ? "<unnamed>" : d.name)
                      << " [" << d.address << "] paired=" << (d.paired ? "yes" : "no")
                      << " seenInInquiry=" << (d.seenInInquiry ? "yes" : "no") << std::endl;
        }
        engine.stop();
    }
}

TEST_CASE("WindowsVolumeMonitor starts and stops cleanly and scalar conversion maps endpoints", "[ldac][avrcp]") {
    CHECK(scalarToAvrcpAbsoluteVolume(0.0f) == 0u);
    CHECK(scalarToAvrcpAbsoluteVolume(0.5f) == 64u);
    CHECK(scalarToAvrcpAbsoluteVolume(1.0f) == 127u);
    CHECK(avrcpAbsoluteVolumeToScalar(0u) == Catch::Approx(0.0f));
    CHECK(avrcpAbsoluteVolumeToScalar(127u) == Catch::Approx(1.0f));

    WindowsVolumeMonitor monitor;
    (void)monitor.start({}, [](float, bool) {});
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    monitor.stop();
    // Calling stop twice is safe and idempotent.
    monitor.stop();
}

TEST_CASE("WasapiLoopbackCapture tracks default endpoint and increments formatGeneration", "[ldac][wasapi]") {
    AudioRingBuffer flushRing(64u);
    const float sampleIn[4] = {0.25f, -0.25f, 0.5f, -0.5f};
    REQUIRE(flushRing.push(sampleIn, 2u) == 2u);
    REQUIRE(flushRing.availableFrames() == 2u);
    flushRing.discardAvailable();
    CHECK(flushRing.availableFrames() == 0u);
    REQUIRE(flushRing.push(sampleIn, 2u) == 2u);
    float sampleOut[4] = {};
    REQUIRE(flushRing.pop(sampleOut, 2u, false) == 2u);
    CHECK(sampleOut[0] == Catch::Approx(0.25f));
    CHECK(sampleOut[3] == Catch::Approx(-0.5f));

    WasapiLoopbackCapture capture;
    CHECK_FALSE(capture.isRunning());
    CHECK(capture.formatGeneration() == 0u);

    const auto devices = WasapiLoopbackCapture::enumerateOutputDevices();
    if (!devices.empty()) {
        AudioRingBuffer ring(8192u);
        std::string err;
        REQUIRE(capture.start({}, ring, &err));
        CHECK(capture.isRunning());
        CHECK(capture.formatGeneration() >= 1u);
        CHECK(capture.sampleRateHz() >= 8000u);
        CHECK(capture.sourceChannels() >= 1u);
        capture.stop();
        CHECK_FALSE(capture.isRunning());
    }
    capture.stop();
}

TEST_CASE("WasapiOutputDeviceMonitor starts and stops idempotently", "[ldac][wasapi]") {
    WasapiOutputDeviceMonitor monitor;
    (void)monitor.start([]() {});
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    monitor.stop();
    monitor.stop();
}
#endif
