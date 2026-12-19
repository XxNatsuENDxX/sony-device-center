#include <catch2/catch_test_macros.hpp>
#include "sony/core/SonyDevice.h"
#include "sony/protocol/FrameCodec.h"
#include "sony/transport/FakeTransport.h"
#include "sony/transport/Logger.h"
#include "sony/transport/PlatformTransport.h"
#include "sony/transport/SonyError.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

using namespace sony;
using namespace sony::core;
using namespace sony::protocol;
using namespace sony::transport;

namespace {

class AutoAckFakeTransport : public FakeTransport {
public:
    size_t send(std::span<const std::byte> data) override {
        size_t res = FakeTransport::send(data);
        if (!data.empty()) {
            std::vector<uint8_t> bytes(data.size());
            std::transform(data.begin(), data.end(), bytes.begin(), [](std::byte b) {
                return static_cast<uint8_t>(b);
            });
            try {
                auto frame = FrameCodec::decode(bytes);
                if (frame.type == DataType::DataMdr) {
                    SonyFrame ackFrame{
                        .type = DataType::Ack,
                        .sequence = frame.sequence,
                        .payload = {}
                    };
                    queueIncoming(FrameCodec::encode(ackFrame));

                    // Auto-respond to known inquiry requests
                    if (!frame.payload.empty()) {
                        uint8_t op = frame.payload[0];
                        if (op == 0x00) { // Init query
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0x01, 0x00}
                            }));
                        } else if (op == 0x22) { // Battery query
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0x23, 0x00, 85, 0x00}
                            }));
                        } else if (op == 0x66) { // NC query
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0x67, 0x17, 0x01, 0x01, 0x00, 0x00, 0x00}
                            }));
                        } else if (op == 0x56) { // EQ query
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0x57, 0x00, 0x00, 0x06, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a}
                            }));
                        } else if (op == 0x12 && frame.payload.size() >= 2 && frame.payload[1] == 0x02) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0x13, 0x02, 0x02}
                            }));
                        } else if (op == 0x12 && frame.payload.size() >= 2 && frame.payload[1] == 0x03) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0x13, 0x03, 0x02, 0x01}
                            }));
                        } else if (op == 0xd0 && frame.payload.size() >= 2 && frame.payload[1] == 0xd1) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0xd1, 0xd1, 0x00, 0x01, 18, 'M','U','L','T','I','P','O','I','N','T','_','S','E','T','T','I','N','G', 0x00}
                            }));
                        } else if (op == 0xd6 && frame.payload.size() >= 2 && frame.payload[1] == 0xd1) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0xd7, 0xd1, 0x00, 0x00}
                            }));
                        } else if (op == 0xe0 && frame.payload.size() >= 2 && frame.payload[1] == 0x01) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0xe1, 0x01, 0x02}
                            }));
                        } else if (op == 0xe2 && frame.payload.size() >= 2 && frame.payload[1] == 0x01) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextRespSeq(),
                                .payload = {0xe3, 0x01, 0x01}
                            }));
                        } else if (op == 0xe6) {
                            const uint8_t sub = frame.payload.size() >= 2 ? frame.payload[1] : 0x01;
                            if (sub == 0x01 || sub == 0x00) {
                                queueIncoming(FrameCodec::encode(SonyFrame{
                                    .type = DataType::DataMdr,
                                    .sequence = _nextRespSeq(),
                                    .payload = {0xe7, sub, 0x00}
                                }));
                            }
                        }
                    }
                }
            } catch (...) {}
        }
        return res;
    }

private:
    uint8_t _nextRespSeq() {
        return _respSeq++;
    }
    uint8_t _respSeq{0};
};

} // namespace

TEST_CASE("SonyDevice lifecycle and profile identification", "[core][device]") {
    auto transport = std::make_shared<AutoAckFakeTransport>();
    SonyDevice dev(transport, SonyProtocolVersion::V2);

    CHECK_FALSE(dev.isConnected());
    CHECK(dev.protocolVersion() == SonyProtocolVersion::V2);
    CHECK(dev.profile().model == SonyModel::Unknown);

    DeviceAddress addr("11:22:33:44:55:66");
    dev.connect(addr, "WH-1000XM5");

    CHECK(dev.isConnected());
    CHECK(dev.profile().model == SonyModel::WH1000XM5);
    CHECK(dev.capabilities().noiseCancelling);
    CHECK(dev.capabilities().ambientSound);
    CHECK(dev.capabilities().equalizer);
    CHECK(dev.capabilities().dsee);
    CHECK(dev.capabilities().speakToChat);

    dev.disconnect();
    CHECK_FALSE(dev.isConnected());
}

TEST_CASE("SonyDevice control methods and state updates", "[core][device]") {
    auto transport = std::make_shared<AutoAckFakeTransport>();
    SonyDevice dev(transport, SonyProtocolVersion::V2);
    dev.connect(DeviceAddress("11:22:33:44:55:66"), "WH-1000XM5");

    std::atomic<int> stateChangeCount{0};
    std::atomic<int> ncChangeCount{0};
    std::atomic<int> eqChangeCount{0};

    dev.events().onStateChanged([&](const DeviceStateChanged&) {
        stateChangeCount.fetch_add(1);
    });

    dev.events().onNoiseControlChanged([&](const NoiseControlChanged&) {
        ncChangeCount.fetch_add(1);
    });

    dev.events().onEqualizerChanged([&](const EqualizerChanged&) {
        eqChangeCount.fetch_add(1);
    });

    SECTION("ANC control") {
        dev.setAnc(true);
        auto snap1 = dev.snapshot();
        CHECK(snap1->noiseControl.mode == NoiseControlMode::NoiseCancelling);
        CHECK(ncChangeCount.load() >= 1);

        dev.setAnc(false);
        auto snap2 = dev.snapshot();
        CHECK(snap2->noiseControl.mode == NoiseControlMode::Off);
    }

    SECTION("Ambient control") {
        dev.setAmbient(15, false);
        auto snap = dev.snapshot();
        CHECK(snap->noiseControl.mode == NoiseControlMode::Ambient);
        CHECK(snap->noiseControl.ambientLevel == 15);
        CHECK_FALSE(snap->noiseControl.focusOnVoice);
    }

    SECTION("Equalizer preset control") {
        dev.setEqualizerPreset(0x16); // Bass Boost
        auto snap = dev.snapshot();
        CHECK(snap->equalizer.preset == 0x16);
        CHECK(eqChangeCount.load() >= 1);

        for (int preset : {-1, 256, 272}) {
            dev.setEqualizerPreset(preset);
            auto unchanged = dev.snapshot();
            CHECK(unchanged->equalizer.preset == snap->equalizer.preset);
            CHECK(unchanged->equalizer.clearBass == snap->equalizer.clearBass);
            CHECK(unchanged->equalizer.bands == snap->equalizer.bands);
        }
    }

    SECTION("Equalizer custom control") {
        dev.setEqualizerCustom(4, {1, 2, 3, 4, 5});
        auto snap = dev.snapshot();
        CHECK(snap->equalizer.preset == 0xa0);
        CHECK(snap->equalizer.clearBass == 4);
        CHECK(snap->equalizer.bands[0] == 1);
        CHECK(snap->equalizer.bands[4] == 5);
    }

    SECTION("Feature toggles") {
        dev.setDsee(true);
        CHECK(dev.snapshot()->dsee == true);

        dev.setAutoPowerOff(3);
        CHECK(dev.snapshot()->autoPowerOff == 3);

        dev.setSpeakToChat(true);
        CHECK(dev.snapshot()->speakToChat == true);

        dev.setAdaptiveVolume(true);
        CHECK(dev.snapshot()->adaptiveVolume == true);
    }

    dev.disconnect();
}

TEST_CASE("SonyDevice unsolicited notification dispatch", "[core][device]") {
    auto transport = std::make_shared<AutoAckFakeTransport>();
    SonyDevice dev(transport, SonyProtocolVersion::V2);
    dev.connect(DeviceAddress("11:22:33:44:55:66"), "WH-1000XM5");

    std::atomic<int> batteryLevel{-1};
    dev.events().onBatteryChanged([&](const BatteryChanged& evt) {
        if (evt.battery.main.has_value()) {
            batteryLevel.store(*evt.battery.main);
        }
    });

    // Device notification for battery: 0x25, 0x00, level 88, not charging
    SonyFrame batNotif{
        .type = DataType::DataMdr,
        .sequence = 100,
        .payload = {0x25, 0x00, 88, 0x00}
    };
    transport->queueIncoming(FrameCodec::encode(batNotif));

    // Allow background session thread to process notification
    for (int i = 0; i < 50 && batteryLevel.load() != 88; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    CHECK(batteryLevel.load() == 88);
    CHECK(dev.snapshot()->battery.main.value_or(-1) == 88);

    dev.disconnect();
}

TEST_CASE("Live hardware ULT WEAR protocol and stability diagnostic", "[.hardware-ult]") {
    Logger::setLogLevel(LogLevel::Debug);
    Logger::setDeveloperMode(true);

    auto discovery = createPlatformDiscovery();
    std::shared_ptr<ITransport> transport = createPlatformTransport();
    const auto devices = discovery->discover();

    INFO("Paired Sony candidates found: " << devices.size());
    std::optional<DiscoveredDevice> target;
    for (const auto& d : devices) {
        UNSCOPED_INFO("Candidate: " << d.name << " [" << d.address.str() << "]");
        if (d.name.find("ULT") != std::string::npos || d.name.find("ult") != std::string::npos) {
            target = d;
            break;
        }
    }
    if (!target && !devices.empty()) {
        target = devices.front();
    }
    REQUIRE(target.has_value());

    SonyDevice dev(transport, SonyProtocolVersion::V1);
    std::atomic<int> eqEvents{0};
    std::mutex eventMtx;
    std::vector<UltMode> observedUltTransitions;
    dev.events().onEqualizerChanged([&](const EqualizerChanged& evt) {
        std::lock_guard lock(eventMtx);
        ++eqEvents;
        observedUltTransitions.push_back(evt.equalizer.ultMode);
        Logger::info(LogCategory::Device,
            "LIVE EqualizerChanged: preset=" + std::to_string(evt.equalizer.preset) +
            " ultMode=" + std::string(to_string(evt.equalizer.ultMode)) +
            " clearBass=" + std::to_string(evt.equalizer.clearBass) +
            " bands=" + std::to_string(evt.equalizer.bands.size()));
    });

    dev.connect(target->address, target->name);
    REQUIRE(dev.isConnected());

    const auto initialSnap = dev.snapshot();
    Logger::info(LogCategory::Device,
        "Initial ULT WEAR state: name=" + dev.name() +
        " fw=" + initialSnap->firmware +
        " codec=" + initialSnap->codec +
        " bat=" + std::to_string(initialSnap->battery.main.value_or(-1)) +
        " ultMode=" + std::string(to_string(initialSnap->equalizer.ultMode)) +
        " preset=" + std::to_string(initialSnap->equalizer.preset) +
        " clearBass=" + std::to_string(initialSnap->equalizer.clearBass));
    CHECK(dev.capabilities().ultMode);

    const UltMode originalMode = initialSnap->equalizer.ultMode;

    for (UltMode mode : {UltMode::Off, UltMode::Ult1, UltMode::Ult2, originalMode}) {
        dev.setUltMode(mode);
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        dev.refreshEqualizer();
        const auto afterSnap = dev.snapshot();
        INFO("Tested UltMode=" << to_string(mode)
             << " readback=" << to_string(afterSnap->equalizer.ultMode)
             << " preset=" << afterSnap->equalizer.preset
             << " bands=" << afterSnap->equalizer.bands.size());
        CHECK(afterSnap->equalizer.ultMode == mode);
        if (dev.capabilities().equalizer) {
            CHECK(afterSnap->equalizer.bands.size() == 5);
        }
    }

    {
        std::lock_guard lock(eventMtx);
        observedUltTransitions.clear();
    }

    for (int i = 0; i < 16; ++i) {
        dev.refreshSettingsStep();
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        const auto pollSnap = dev.snapshot();
        INFO("Poll step " << i << " ultMode=" << to_string(pollSnap->equalizer.ultMode));
        CHECK(pollSnap->equalizer.ultMode == originalMode);
    }

    {
        std::lock_guard lock(eventMtx);
        for (UltMode seen : observedUltTransitions) {
            CHECK(seen == originalMode);
        }
    }

    dev.disconnect();
}

TEST_CASE("SonyDevice WH-1000XM4 handles late/unsolicited V1 0x11 and 0x13 battery frames", "[core][device][v1][battery]") {
    class V1BatteryFakeTransport : public FakeTransport {
    public:
        size_t send(std::span<const std::byte> data) override {
            size_t res = FakeTransport::send(data);
            if (!data.empty()) {
                std::vector<uint8_t> bytes(data.size());
                std::transform(data.begin(), data.end(), bytes.begin(), [](std::byte b) {
                    return static_cast<uint8_t>(b);
                });
                try {
                    auto frame = FrameCodec::decode(bytes);
                    if (frame.type == DataType::DataMdr && !frame.payload.empty()) {
                        opcodesSent.push_back(frame.payload[0]);
                        queueIncoming(FrameCodec::encode(SonyFrame{.type = DataType::Ack, .sequence = frame.sequence}));
                    }
                } catch (...) {}
            }
            return res;
        }
        std::vector<uint8_t> opcodesSent;
    };

    auto transport = std::make_shared<V1BatteryFakeTransport>();
    SonyDevice dev(transport, SonyProtocolVersion::V1);
    dev.connect(DeviceAddress("11:22:33:44:55:66"), "WH-1000XM4");

    // Late 0x11 0x00 reply arrives after timeout
    transport->queueIncoming(FrameCodec::encode(SonyFrame{
        .type = DataType::DataMdr, .sequence = 0, .payload = {0x11, 0x00, 77, 0x00}
    }));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    auto snap = dev.snapshot();
    REQUIRE(snap->battery.main.has_value());
    CHECK(*snap->battery.main == 77);
    CHECK(snap->features.at("battery").availability == "valid");

    // Unsolicited 0x13 0x00 notification updates battery
    transport->queueIncoming(FrameCodec::encode(SonyFrame{
        .type = DataType::DataMdr, .sequence = 1, .payload = {0x13, 0x00, 63, 0x01}
    }));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    snap = dev.snapshot();
    REQUIRE(snap->battery.main.has_value());
    CHECK(*snap->battery.main == 63);
    CHECK(snap->battery.charging);
    CHECK(snap->features.at("battery").availability == "valid");

    // Never sent V2 battery / V1 power-off opcode 0x22
    CHECK(std::find(transport->opcodesSent.begin(), transport->opcodesSent.end(), 0x22) == transport->opcodesSent.end());
    dev.disconnect();
}

TEST_CASE("SonyDevice upgrades unknown MAC-named V1 device to WH-1000XM4 via refreshDeviceInfo without sending 0x22", "[core][device][v1][battery]") {
    class UnnamedXm4Transport : public FakeTransport {
    public:
        size_t send(std::span<const std::byte> data) override {
            size_t res = FakeTransport::send(data);
            if (!data.empty()) {
                std::vector<uint8_t> bytes(data.size());
                std::transform(data.begin(), data.end(), bytes.begin(), [](std::byte b) {
                    return static_cast<uint8_t>(b);
                });
                try {
                    auto frame = FrameCodec::decode(bytes);
                    if (frame.type == DataType::DataMdr && !frame.payload.empty()) {
                        opcodesSent.push_back(frame.payload[0]);
                        queueIncoming(FrameCodec::encode(SonyFrame{.type = DataType::Ack, .sequence = frame.sequence}));
                        if (frame.payload.size() >= 2 && frame.payload[0] == 0x04 && frame.payload[1] == 0x01) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextSeq++,
                                .payload = {0x05, 0x01, 10, 'W', 'H', '-', '1', '0', '0', '0', 'X', 'M', '4'}
                            }));
                        } else if (frame.payload.size() >= 2 && frame.payload[0] == 0x04 && frame.payload[1] == 0x03) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextSeq++,
                                .payload = {0x05, 0x03, 0x11, 0x02}
                            }));
                        } else if (frame.payload.size() >= 2 && frame.payload[0] == 0x10 && frame.payload[1] == 0x00) {
                            queueIncoming(FrameCodec::encode(SonyFrame{
                                .type = DataType::DataMdr,
                                .sequence = _nextSeq++,
                                .payload = {0x11, 0x00, 88, 0x00}
                            }));
                        }
                    }
                } catch (...) {}
            }
            return res;
        }
        std::vector<uint8_t> opcodesSent;
    private:
        uint8_t _nextSeq{0};
    };

    auto transport = std::make_shared<UnnamedXm4Transport>();
    SonyDevice dev(transport, SonyProtocolVersion::V1);
    dev.connect(DeviceAddress("AA:BB:CC:DD:EE:FF"), "AA:BB:CC:DD:EE:FF");
    REQUIRE(dev.profile().model == SonyModel::Unknown);
    REQUIRE_FALSE(dev.capabilities().battery);

    dev.refreshDeviceInfo();
    CHECK(dev.profile().model == SonyModel::WH1000XM4);
    CHECK(dev.protocolVersion() == SonyProtocolVersion::V1);
    CHECK(dev.name() == "WH-1000XM4");
    CHECK(dev.capabilities().battery);

    const auto snap = dev.snapshot();
    REQUIRE(snap->battery.main.has_value());
    CHECK(*snap->battery.main == 88);
    CHECK(snap->features.at("battery").availability == "valid");
    CHECK(std::find(transport->opcodesSent.begin(), transport->opcodesSent.end(), 0x22) == transport->opcodesSent.end());
    dev.disconnect();
}
