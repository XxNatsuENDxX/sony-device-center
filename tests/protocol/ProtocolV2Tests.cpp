#include <catch2/catch_test_macros.hpp>
#include "sony/protocol/ProtocolV2.h"
#include "sony/protocol/FrameCodec.h"
#include "sony/transport/FakeTransport.h"
#include "ReplyingFakeTransport.h"

using namespace sony;
using namespace sony::protocol;
using namespace sony::transport;
using sony::test::ReplyingFakeTransport;

TEST_CASE("ProtocolV2: uses opcode 0x22 for battery request", "[protocol][v2]")
{
    FakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session);
    REQUIRE(v2.generation() == ProtocolGeneration::V2);

    // Reply for single battery: 23 00 80 01 (80%, charging)
    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 0 }));
    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::DataMdr, .sequence = 1, .payload = {0x23, 0x00, 80, 1} }));

    auto battery = v2.getBattery();
    REQUIRE(battery.main.has_value());
    REQUIRE(*battery.main == 80);
    REQUIRE(battery.charging == true);

    // Verify opcode 0x22 WAS sent
    bool found0x22 = false;
    for (const auto& frameBytes : fake.sentFrames()) {
        auto decoded = FrameCodec::decode(frameBytes);
        if (decoded.type == DataType::DataMdr && !decoded.payload.empty() && decoded.payload[0] == 0x22) {
            found0x22 = true;
            break;
        }
    }
    REQUIRE(found0x22);
}

TEST_CASE("ProtocolV2: handles noise control query and command", "[protocol][v2]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session);

    SECTION("getNoiseControl decodes ambient mode")
    {
        // Reply: 67 17 01 <on=1> <ambient=1> <voice=0> <level=12>
        fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 0 }));
        fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::DataMdr, .sequence = 1, .payload = {0x67, 0x17, 0x01, 1, 1, 0, 12} }));

        auto nc = v2.getNoiseControl();
        REQUIRE(nc.mode == NoiseControlMode::Ambient);
        REQUIRE(nc.ambientLevel == 12);
        REQUIRE(nc.focusOnVoice == false);
    }

    SECTION("setNoiseControl sends V2 layout")
    {
        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });

        NoiseControlState state{
            .mode = NoiseControlMode::NoiseCancelling,
            .ambientLevel = 0,
            .focusOnVoice = false
        };
        v2.setNoiseControl(state);

        REQUIRE(fake.sentCount() == 1);
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload == std::vector<uint8_t>{0x68, 0x17, 0x01, 1, 0, 0, 1});
    }
}

TEST_CASE("ProtocolV2: handles equalizer queries and settings", "[protocol][v2]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session);

    SECTION("getEqualizer decodes preset and bands")
    {
        // Reply: 57 00 <preset=0x16: Bass Boost> 06 <clearBass=13 (+3)> <10, 11, 12, 13, 14 (0, +1, +2, +3, +4)>
        fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 0 }));
        fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::DataMdr, .sequence = 1, .payload = {0x57, 0x00, 0x16, 0x06, 13, 10, 11, 12, 13, 14} }));

        auto eq = v2.getEqualizer();
        REQUIRE(eq.preset == 0x16);
        REQUIRE(eq.clearBass == 3);
        REQUIRE(eq.bands == std::vector<int>{0, 1, 2, 3, 4});
    }

    SECTION("setEqualizerPreset sends command")
    {
        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
        v2.setEqualizerPreset(0x16);

        REQUIRE(fake.sentCount() == 1);
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload == std::vector<uint8_t>{0x58, 0x00, 0x16, 0x00});
    }

    SECTION("setEqualizerCustom sends clamped bands")
    {
        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
        v2.setEqualizerCustom(5, { -2, 0, 3, 7, 10 });

        REQUIRE(fake.sentCount() == 1);
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload == std::vector<uint8_t>{0x58, 0x00, 0xa0, 0x06, 15, 8, 10, 13, 17, 20});
    }
}

// WH-1000XM6 speaks a different, 10-band equalizer layout under inquired
// type 0x04 instead of the legacy 5-band + Clear Bass layout under 0x00 --
// reverse-engineered from a real Sound Connect btsnoop capture (issue #10).
// Frame bytes below are taken directly from that capture.
TEST_CASE("ProtocolV2: handles the 10-band equalizer layout (WH-1000XM6)", "[protocol][v2]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session, /*tenBandEqualizer=*/true);

    SECTION("getEqualizer queries inquired type 0x04 and decodes 10 raw bands")
    {
        // Capture offset 22375: 57 04 a0 0a 07 07 07 07 06 06 07 08 08 08
        fake.queueReply({
            SonyFrame{ .type = DataType::Ack, .sequence = 0 },
            SonyFrame{ .type = DataType::DataMdr, .sequence = 1,
                .payload = {0x57, 0x04, 0xa0, 0x0a, 0x07, 0x07, 0x07, 0x07, 0x06, 0x06, 0x07, 0x08, 0x08, 0x08} }
        });

        auto eq = v2.getEqualizer();
        REQUIRE(fake.sentCount() >= 1);
        REQUIRE(FrameCodec::decode(fake.sentFrames().front()).payload == std::vector<uint8_t>{0x56, 0x04});
        REQUIRE(eq.preset == 0xa0);
        REQUIRE(eq.clearBass == 0);
        REQUIRE(eq.bands == std::vector<int>{7, 7, 7, 7, 6, 6, 7, 8, 8, 8});
    }

    SECTION("setEqualizerPreset uses inquired type 0x04")
    {
        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
        v2.setEqualizerPreset(0x30);

        REQUIRE(fake.sentCount() == 1);
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload == std::vector<uint8_t>{0x58, 0x04, 0x30, 0x00});
    }

    SECTION("setEqualizerCustom sends raw, unbiased band values with no Clear Bass slot")
    {
        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
        // clearBass is meaningless on this layout and must be ignored.
        v2.setEqualizerCustom(5, {7, 7, 7, 7, 6, 6, 3, 7, 3, 8});

        REQUIRE(fake.sentCount() == 1);
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload == std::vector<uint8_t>{0x58, 0x04, 0xa0, 0x0a, 7, 7, 7, 7, 6, 6, 3, 7, 3, 8});
    }

    SECTION("setEqualizerCustom clamps to the observed 0..12 raw range")
    {
        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
        v2.setEqualizerCustom(0, {-5, 0, 6, 12, 99, -1, 1, 5, 11, 13});

        REQUIRE(fake.sentCount() == 1);
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload == std::vector<uint8_t>{0x58, 0x04, 0xa0, 0x0a, 0, 0, 6, 12, 12, 0, 1, 5, 11, 12});
    }
}

TEST_CASE("ProtocolV2: handles DSEE query and control", "[protocol][v2]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session);

    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 0 }));
    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::DataMdr, .sequence = 1, .payload = {0xe7, 0x01, 0x01} }));

    bool dsee = v2.getDsee();
    REQUIRE(dsee == true);

    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 1 } });
    v2.setDsee(false);

    auto sent = FrameCodec::decode(fake.lastSentFrame());
    REQUIRE(sent.payload == std::vector<uint8_t>{0xe8, 0x01, 0x00});
}

TEST_CASE("ProtocolV2: handles peripheral feature inquiries", "[protocol][v2]")
{
    FakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session);

    SECTION("firmware version")
    {
        fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 0 }));
        fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::DataMdr, .sequence = 1, .payload = {0x05, 0x02, 0x00, '2', '.', '0', '.', '1'} }));

        auto fw = v2.getFirmwareVersion();
        REQUIRE(fw == "2.0.1");
    }

    SECTION("codec inquiry")
    {
        fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 0 }));
        fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::DataMdr, .sequence = 1, .payload = {0x13, 0x02, 0x10} })); // 0x10 = LDAC

        auto codec = v2.getCodec();
        REQUIRE(codec == "LDAC");
    }
}

TEST_CASE("ProtocolV2: reads noise control via inquired type 0x19 (WH-1000XM6)", "[protocol][v2]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session, true, NoiseControlLayout::Wh1000Xm6);

    // Captured from a WH-1000XM6 (firmware 3.1.5) in Ambient, level 10.
    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 },
                      SonyFrame{ .type = DataType::DataMdr, .sequence = 1,
                                 .payload = {0x67, 0x19, 0x01, 0x01, 0x01, 0x00, 0x0a, 0x00, 0x00} } });

    auto nc = v2.getNoiseControl();
    REQUIRE(nc.mode == NoiseControlMode::Ambient);
    REQUIRE(nc.ambientLevel == 10);
    REQUIRE_FALSE(nc.focusOnVoice);

    auto sent = FrameCodec::decode(fake.sentFrames().front());
    REQUIRE(sent.payload == std::vector<uint8_t>{0x66, 0x19});
}

TEST_CASE("ProtocolV2: WF-1000XM4 preserves wind control in type 0x15 writes", "[protocol][v2][wf-xm4]") {
    for (auto mode : {NoiseControlMode::Ambient, NoiseControlMode::NoiseCancelling, NoiseControlMode::Off}) {
        for (uint8_t wind : {0, 1, 2}) {
            ReplyingFakeTransport fake;
            SonyProtocolSession session(&fake);
            session.connect("11:22:33:44:55:66");
            ProtocolV2 v2(session, false, NoiseControlLayout::Wf1000Xm4);
            fake.queueReply({SonyFrame{.type=DataType::Ack, .sequence=0},
                SonyFrame{.type=DataType::DataMdr, .sequence=1, .payload={0x67,0x15,1,1,1,wind,0,20}}});
            fake.queueReply({SonyFrame{.type=DataType::Ack, .sequence=1}});
            v2.setNoiseControl({.mode=mode, .ambientLevel=mode == NoiseControlMode::Ambient ? 20 : 0, .focusOnVoice=false});
            std::vector<std::vector<uint8_t>> requests;
            for (const auto& raw : fake.sentFrames()) {
                const auto frame = FrameCodec::decode(raw);
                if (frame.type == DataType::DataMdr) requests.push_back(frame.payload);
            }
            REQUIRE(requests.size() == 2);
            CHECK(requests[0] == std::vector<uint8_t>{0x66,0x15});
            CHECK(requests[1] == std::vector<uint8_t>{0x68,0x15,1,
                static_cast<uint8_t>(mode != NoiseControlMode::Off),
                static_cast<uint8_t>(mode == NoiseControlMode::Ambient),wind,0,
                static_cast<uint8_t>(mode == NoiseControlMode::Ambient ? 20 : 1)});
        }
    }
}

TEST_CASE("ProtocolV2: WF-1000XM4 validates readback before any write", "[protocol][v2][wf-xm4]") {
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV2 v2(session, false, NoiseControlLayout::Wf1000Xm4);
    SECTION("Readback separates wind from voice and level") {
        fake.queueReply({SonyFrame{.type=DataType::Ack, .sequence=0},
            SonyFrame{.type=DataType::DataMdr, .sequence=1, .payload={0x67,0x15,1,1,1,2,0,20}}});
        auto state = v2.getNoiseControl();
        CHECK(state.mode == NoiseControlMode::Ambient);
        CHECK(state.ambientLevel == 20);
        CHECK_FALSE(state.focusOnVoice);
    }
    SECTION("Truncated readback prevents SET") {
        fake.queueReply({SonyFrame{.type=DataType::Ack, .sequence=0},
            SonyFrame{.type=DataType::DataMdr, .sequence=1, .payload={0x67,0x15,1,1,1,2,0}}});
        CHECK_THROWS_AS(v2.setNoiseControl({.mode=NoiseControlMode::Ambient,.ambientLevel=2}), SonyException);
        for (const auto& raw : fake.sentFrames()) {
            const auto frame = FrameCodec::decode(raw);
            if (!frame.payload.empty()) CHECK(frame.payload[0] != 0x68);
        }
    }
}

TEST_CASE("ProtocolV2: WF-1000XM4 collects TWS records after an aggregate reply", "[protocol][v2][wf-xm4]") {
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV2 v2(session, false, NoiseControlLayout::Wf1000Xm4, true);
    fake.queueReply({SonyFrame{.type=DataType::Ack, .sequence=0},
        SonyFrame{.type=DataType::DataMdr, .sequence=1, .payload={0x23,0,100,0}}});
    fake.queueReply({SonyFrame{.type=DataType::Ack, .sequence=1},
        SonyFrame{.type=DataType::DataMdr, .sequence=0, .payload={0x23,9,92,0,90,1}}});
    SECTION("Case available") {
        fake.queueReply({SonyFrame{.type=DataType::Ack, .sequence=0},
            SonyFrame{.type=DataType::DataMdr, .sequence=1, .payload={0x23,10,80,0}}});
        CHECK(v2.getBattery().caseBattery == 80);
    }
    SECTION("Missing case does not discard earbud readings") {
        fake.queueReply({SonyFrame{.type=DataType::Ack, .sequence=0}});
        const auto state = v2.getBattery();
        CHECK(state.left == 92); CHECK(state.right == 90);
        CHECK(state.main == 90); CHECK(state.charging);
        CHECK_FALSE(state.caseBattery);
    }
}

TEST_CASE("ProtocolV2: reads wearing status on DataMdrNo2 and pause-when-taken-off", "[protocol][v2][wearing]") {
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV2 v2(session);

    SECTION("GET f2 00 on Table 2 decodes worn, off_head, left_off, right_off") {
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 0},
            SonyFrame{.type = DataType::DataMdrNo2, .sequence = 1, .payload = {0xf3, 0x00, 0x00}}
        });
        CHECK(v2.getWearingState() == WearingState::Worn);

        const auto req0 = FrameCodec::decode(fake.sentFrames()[0]);
        CHECK(req0.type == DataType::DataMdrNo2);
        CHECK(req0.payload == std::vector<uint8_t>{0xf2, 0x00});

        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 1},
            SonyFrame{.type = DataType::DataMdrNo2, .sequence = 0, .payload = {0xf3, 0x00, 0x04}}
        });
        CHECK(v2.getWearingState() == WearingState::OffHead);

        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 2},
            SonyFrame{.type = DataType::DataMdrNo2, .sequence = 1, .payload = {0xf3, 0x00, 0x02}}
        });
        CHECK(v2.getWearingState() == WearingState::LeftOff);

        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 3},
            SonyFrame{.type = DataType::DataMdrNo2, .sequence = 0, .payload = {0xf3, 0x00, 0x03}}
        });
        CHECK(v2.getWearingState() == WearingState::RightOff);
    }

    SECTION("Pause when taken off uses inverted V2 boolean at T1 0xF6/0xF7/0xF8 0x01") {
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 0},
            SonyFrame{.type = DataType::DataMdr, .sequence = 1, .payload = {0xf7, 0x01, 0x00}}
        });
        CHECK(v2.getPauseWhenTakenOff() == true);

        fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 1}});
        v2.setPauseWhenTakenOff(false);
        const auto setOffFrame = FrameCodec::decode(fake.sentFrames().back());
        CHECK(setOffFrame.type == DataType::DataMdr);
        CHECK(setOffFrame.payload == std::vector<uint8_t>{0xf8, 0x01, 0x01});

        fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 2}});
        v2.setPauseWhenTakenOff(true);
        const auto setOnFrame = FrameCodec::decode(fake.sentFrames().back());
        CHECK(setOnFrame.payload == std::vector<uint8_t>{0xf8, 0x01, 0x00});
    }
}

TEST_CASE("ProtocolV2: handles ULT WEAR ULT1/ULT2/Off query and control (type 0x03)", "[protocol][v2][ult]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session, false, NoiseControlLayout::Standard, false, /*ultModeSupported=*/true);

    // Query GET 56 03 -> RET 57 03 <preset=0x11 Excited> <ult=2 ULT2> <count=6> <bass=12 (+2)> <10..14>
    fake.queueReply({
        SonyFrame{.type = DataType::Ack, .sequence = 0},
        SonyFrame{.type = DataType::DataMdr, .sequence = 1,
            .payload = {0x57, 0x03, 0x11, 0x02, 0x06, 12, 10, 11, 12, 13, 14}}
    });

    auto eq = v2.getEqualizer();
    REQUIRE(FrameCodec::decode(fake.sentFrames().front()).payload == std::vector<uint8_t>{0x56, 0x03});
    CHECK(eq.preset == 0x11);
    CHECK(eq.ultMode == UltMode::Ult2);
    CHECK(eq.clearBass == 2);
    CHECK(eq.bands == std::vector<int>{0, 1, 2, 3, 4});

    // Switch to ULT1 on built-in preset (0x11 Excited -> empty band steps 0x00)
    fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 1}});
    v2.setUltMode(UltMode::Ult1);
    CHECK(FrameCodec::decode(fake.sentFrames().back()).payload
          == std::vector<uint8_t>{0x58, 0x03, 0x11, 0x01, 0x00});

    // Custom EQ write keeps ULT1 active
    fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 2}});
    v2.setEqualizerCustom(4, {-1, 0, 1, 2, 3});
    CHECK(FrameCodec::decode(fake.sentFrames().back()).payload
          == std::vector<uint8_t>{0x58, 0x03, 0xa0, 0x01, 0x06, 14, 9, 10, 11, 12, 13});

    // Turn ULT Off while keeping custom bands
    fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 3}});
    v2.setUltMode(UltMode::Off);
    CHECK(FrameCodec::decode(fake.sentFrames().back()).payload
          == std::vector<uint8_t>{0x58, 0x03, 0xa0, 0x00, 0x06, 14, 9, 10, 11, 12, 13});

    // Syncing equalizer state from a physical ULT button notification updates cached ULT mode
    // so subsequent EQ preset writes preserve the physical button's ULT mode and omit custom bands.
    EqualizerState physicalPush;
    physicalPush.preset = 0x16;
    physicalPush.ultMode = UltMode::Ult2;
    physicalPush.clearBass = 3;
    physicalPush.bands = {1, 2, 0, -1, -2};
    v2.syncEqualizerState(physicalPush);

    fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 4}});
    v2.setEqualizerPreset(0x14);
    CHECK(FrameCodec::decode(fake.sentFrames().back()).payload
          == std::vector<uint8_t>{0x58, 0x03, 0x14, 0x02, 0x00});

    // Once type 0x03 is confirmed, malformed or timed-out type 0x03 inquiry throws rather than
    // falling back to 0x56 0x00 (which would wipe or misread ULT mode).
    fake.queueReply({
        SonyFrame{.type = DataType::Ack, .sequence = 5},
        SonyFrame{.type = DataType::DataMdr, .sequence = 0,
            .payload = {0x57, 0x03, 0x00, 0x09, 0x06, 10, 10, 10, 10, 10, 10}} // invalid ultMode > 2
    });
    CHECK_THROWS_AS(v2.getEqualizer(), SonyException);
    for (const auto& raw : fake.sentFrames()) {
        const auto p = FrameCodec::decode(raw).payload;
        if (p.size() >= 2 && p[0] == 0x56) {
            CHECK(p[1] == 0x03);
        }
    }
}

TEST_CASE("ProtocolV2: Multipoint, Connection Priority, DSEE capability, and Alert confirm", "[protocol][v2][features]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV2 v2(session);

    auto lastMdrFrame = [&fake]() {
        SonyFrame found;
        for (const auto& raw : fake.sentFrames()) {
            auto decoded = FrameCodec::decode(raw);
            if (decoded.type != DataType::Ack) {
                found = std::move(decoded);
            }
        }
        return found;
    };

    SECTION("Multipoint discovers GENERAL_SETTING slot (0xD0/0xD1) and uses inverted GsSettingValue (0xD6/0xD7/0xD8)") {
        // Slot 0xD1 is non-multipoint ("SIDETONE_SETTING"), slot 0xD2 is "MULTIPOINT_SETTING"
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 0},
            SonyFrame{.type = DataType::DataMdr, .sequence = 1,
                .payload = {0xd1, 0xd1, 0x00, 0x01, 16, 'S','I','D','E','T','O','N','E','_','S','E','T','T','I','N','G', 0x00}}
        });
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 1},
            SonyFrame{.type = DataType::DataMdr, .sequence = 0,
                .payload = {0xd1, 0xd2, 0x00, 0x01, 18, 'M','U','L','T','I','P','O','I','N','T','_','S','E','T','T','I','N','G', 0x00}}
        });
        // Query 0xD6 0xD2 -> RET 0xD7 0xD2 0x00 0x00 (0x00 = ON)
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 0},
            SonyFrame{.type = DataType::DataMdr, .sequence = 1, .payload = {0xd7, 0xd2, 0x00, 0x00}}
        });
        CHECK(v2.getMultipoint() == true);
        CHECK(v2.multipointSettingSlot() == std::optional<uint8_t>{0xd2});
        const auto getFrame = lastMdrFrame();
        CHECK(getFrame.type == DataType::DataMdr);
        CHECK(getFrame.payload == std::vector<uint8_t>{0xd6, 0xd2});

        // Disabling Multipoint sends inverted value 0x01
        fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 1}});
        v2.setMultipoint(false);
        const auto setOffFrame = lastMdrFrame();
        CHECK(setOffFrame.type == DataType::DataMdr);
        CHECK(setOffFrame.payload == std::vector<uint8_t>{0xd8, 0xd2, 0x00, 0x01});

        // Enabling Multipoint sends inverted value 0x00 without re-probing slots
        fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 0}});
        v2.setMultipoint(true);
        const auto setOnFrame = lastMdrFrame();
        CHECK(setOnFrame.payload == std::vector<uint8_t>{0xd8, 0xd2, 0x00, 0x00});
    }

    SECTION("Connection Priority probes 0xE6 subtypes and remembers working subtype for 0xE8") {
        // Subtype 0x00 fails/unsupported reply -> fallback to subtype 0x02
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 0},
            SonyFrame{.type = DataType::DataMdr, .sequence = 1, .payload = {0xe7, 0x01, 0x00}} // wrong subtype
        });
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 1},
            SonyFrame{.type = DataType::DataMdr, .sequence = 0, .payload = {0xe7, 0x02, 0x00}}
        });
        CHECK(v2.getConnectionPriority() == ConnectionPriority::SoundQuality);

        fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 0}});
        v2.setConnectionPriority(ConnectionPriority::StableConnection);
        const auto setFrame = FrameCodec::decode(fake.sentFrames().back());
        CHECK(setFrame.type == DataType::DataMdr);
        CHECK(setFrame.payload == std::vector<uint8_t>{0xe8, 0x02, 0x01});
    }

    SECTION("getDseeType and getDseeActive query UPSCALING capability and active UPSCALING_EFFECT status") {
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 0},
            SonyFrame{.type = DataType::DataMdr, .sequence = 1, .payload = {0xe1, 0x01, 0x02}}
        });
        CHECK(v2.getDseeType() == "DSEE Extreme");

        // Active on AAC (0x13 0x03 type VALID=0x01)
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 1},
            SonyFrame{.type = DataType::DataMdr, .sequence = 0, .payload = {0x13, 0x03, 0x01, 0x01}}
        });
        CHECK(v2.getDseeActive() == std::optional<bool>{true});

        // Inactive on LDAC (0x13 0x03 type INVALID=0x02)
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 0},
            SonyFrame{.type = DataType::DataMdr, .sequence = 1, .payload = {0x13, 0x03, 0x01, 0x02}}
        });
        CHECK(v2.getDseeActive() == std::optional<bool>{false});

        fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 1}});
        v2.confirmFixedMessageAlert(0x06);
        const auto alertFrame = FrameCodec::decode(fake.sentFrames().back());
        CHECK(alertFrame.type == DataType::DataMdr);
        CHECK(alertFrame.payload == std::vector<uint8_t>{0x98, 0x00, 0x06, 0x01});
    }

    SECTION("getDeviceModelInfo reads model name and physical device color (0x04 0x01 and 0x04 0x03)") {
        // 04 01 -> 05 01 08 "ULT WEAR"
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 0},
            SonyFrame{.type = DataType::DataMdr, .sequence = 1,
                      .payload = {0x05, 0x01, 8, 'U', 'L', 'T', ' ', 'W', 'E', 'A', 'R'}}
        });
        // 04 03 -> 05 03 <series=0x21> <color=Green=0x08>
        fake.queueReply({
            SonyFrame{.type = DataType::Ack, .sequence = 1},
            SonyFrame{.type = DataType::DataMdr, .sequence = 0, .payload = {0x05, 0x03, 0x21, 0x08}}
        });

        const DeviceModelInfo info = v2.getDeviceModelInfo();
        CHECK(info.modelName == "ULT WEAR");
        CHECK(info.series == 0x21);
        CHECK(info.color == DeviceColor::Green);
    }
}
