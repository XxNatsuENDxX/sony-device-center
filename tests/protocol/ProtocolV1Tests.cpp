#include <catch2/catch_test_macros.hpp>
#include "sony/protocol/ProtocolV1.h"
#include "sony/protocol/DeviceEventDispatcher.h"
#include "sony/protocol/FrameCodec.h"
#include "sony/transport/FakeTransport.h"
#include "ReplyingFakeTransport.h"

using namespace sony;
using namespace sony::protocol;
using namespace sony::transport;
using sony::test::ReplyingFakeTransport;

namespace {

// DataMdr payloads the host transmitted, in order (ACK frames are skipped).
std::vector<std::vector<uint8_t>> dataRequestPayloads(const FakeTransport& fake) {
    std::vector<std::vector<uint8_t>> payloads;
    for (const auto& frameBytes : fake.sentFrames()) {
        auto decoded = FrameCodec::decode(frameBytes);
        if (decoded.type == DataType::DataMdr) payloads.push_back(decoded.payload);
    }
    return payloads;
}

std::vector<uint8_t> firstRequestPayload(const FakeTransport& fake) {
    auto payloads = dataRequestPayloads(fake);
    return payloads.empty() ? std::vector<uint8_t>{} : payloads.front();
}

void queueReply(FakeTransport& fake, std::vector<uint8_t> payload) {
    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 0 }));
    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::DataMdr, .sequence = 1, .payload = std::move(payload) }));
}

} // namespace

TEST_CASE("ProtocolV1: explicit regression - battery request must NEVER send opcode 0x22", "[protocol][v1][regression]")
{
    FakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV1 v1(session);
    REQUIRE(v1.generation() == ProtocolGeneration::V1);

    // Single reading: 11 00 <50%> <charging>
    queueReply(fake, {0x11, 0x00, 50, 1});
    auto battery = v1.getBattery();

    // Verify opcode 0x22 was NOT sent in ANY transmitted frame
    for (const auto& frameBytes : fake.sentFrames()) {
        auto decoded = FrameCodec::decode(frameBytes);
        if (decoded.type == DataType::DataMdr && !decoded.payload.empty()) {
            REQUIRE(decoded.payload[0] != 0x22);
        }
    }

    // The legacy battery request is 10 00 and the reading is decoded from it
    REQUIRE(firstRequestPayload(fake) == std::vector<uint8_t>{0x10, 0x00});
    REQUIRE(battery.main.has_value());
    REQUIRE(*battery.main == 50);
    REQUIRE(battery.charging);
    REQUIRE_FALSE(battery.left.has_value());
    REQUIRE_FALSE(battery.caseBattery.has_value());
}

TEST_CASE("ProtocolV1: an over-ear dual reply with an empty right slot is a single reading", "[protocol][v1]")
{
    FakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    // Single query is acknowledged but never answered; the dual query then
    // comes back as 11 01 <L=50> <chg> <R=0> <chg>, which is how a WH-1000XM4
    // echoes its one cell.
    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 0 }));
    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::Ack, .sequence = 1 }));
    fake.queueIncoming(FrameCodec::encode(SonyFrame{ .type = DataType::DataMdr, .sequence = 0, .payload = {0x11, 0x01, 50, 0, 0, 0} }));

    auto battery = v1.getBattery();
    REQUIRE(battery.main.has_value());
    REQUIRE(*battery.main == 50);
    REQUIRE_FALSE(battery.left.has_value());
    REQUIRE_FALSE(battery.right.has_value());
}

TEST_CASE("ProtocolV1: decodes noise-control readback", "[protocol][v1]")
{
    FakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    SECTION("ambient sound with focus on voice")
    {
        // 67 02 <effect on> <ncType> <dualSingle off = ambient> <asmType> <voice> <level 5>
        queueReply(fake, {0x67, 0x02, 0x01, 0x02, 0x00, 0x01, 0x01, 5});
        auto nc = v1.getNoiseControl();
        REQUIRE(firstRequestPayload(fake) == std::vector<uint8_t>{0x66, 0x02});
        REQUIRE(nc.mode == NoiseControlMode::Ambient);
        REQUIRE(nc.ambientLevel == 5);
        REQUIRE(nc.focusOnVoice);
    }

    SECTION("noise cancelling")
    {
        queueReply(fake, {0x67, 0x02, 0x01, 0x02, 0x02, 0x01, 0x00, 0});
        auto nc = v1.getNoiseControl();
        REQUIRE(nc.mode == NoiseControlMode::NoiseCancelling);
        REQUIRE(nc.ambientLevel == 0);
        REQUIRE_FALSE(nc.focusOnVoice);
    }

    SECTION("off keeps no ambient level")
    {
        queueReply(fake, {0x67, 0x02, 0x00, 0x02, 0x00, 0x01, 0x00, 3});
        auto nc = v1.getNoiseControl();
        REQUIRE(nc.mode == NoiseControlMode::Off);
        REQUIRE(nc.ambientLevel == 0);
    }

    SECTION("a truncated reply is rejected")
    {
        queueReply(fake, {0x67, 0x02, 0x01});
        REQUIRE_THROWS_AS(v1.getNoiseControl(), SonyException);
    }
}

TEST_CASE("ProtocolV1: sets noise control with V1 packet layout", "[protocol][v1]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    // Host sends command and awaits ACK
    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
    ProtocolV1 v1(session);

    SECTION("ambient sound carries the level and focus-on-voice")
    {
        v1.setNoiseControl({ .mode = NoiseControlMode::Ambient, .ambientLevel = 7, .focusOnVoice = true });
        REQUIRE(fake.sentCount() == 1);
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.type == DataType::DataMdr);
        REQUIRE(sent.payload == std::vector<uint8_t>{0x68, 0x02, 0x11, 0x01, 0x00, 0x01, 0x01, 7});
    }

    SECTION("noise cancelling is dual NC with the level at zero")
    {
        v1.setNoiseControl({ .mode = NoiseControlMode::NoiseCancelling, .ambientLevel = 7, .focusOnVoice = false });
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload == std::vector<uint8_t>{0x68, 0x02, 0x11, 0x01, 0x02, 0x01, 0x00, 0});
    }

    SECTION("off clears the effect byte")
    {
        v1.setNoiseControl({ .mode = NoiseControlMode::Off, .ambientLevel = 7, .focusOnVoice = false });
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload == std::vector<uint8_t>{0x68, 0x02, 0x00, 0x01, 0x00, 0x01, 0x00, 0});
    }

    SECTION("ambient level is clamped to the 1-20 range")
    {
        v1.setNoiseControl({ .mode = NoiseControlMode::Ambient, .ambientLevel = 0, .focusOnVoice = false });
        auto sent = FrameCodec::decode(fake.lastSentFrame());
        REQUIRE(sent.payload[7] == 1);
    }
}

TEST_CASE("ProtocolV1: reads the equalizer behind inquired type 0x01", "[protocol][v1]")
{
    FakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    // 57 01 <Bass Boost> 06 <bass +5> <bands 0 1 2 3 4>
    queueReply(fake, {0x57, 0x01, 0x16, 0x06, 15, 10, 11, 12, 13, 14});
    auto eq = v1.getEqualizer();

    REQUIRE(firstRequestPayload(fake) == std::vector<uint8_t>{0x56, 0x01});
    REQUIRE(eq.preset == 0x16);
    REQUIRE(eq.clearBass == 5);
    REQUIRE(eq.bands == std::vector<int>{0, 1, 2, 3, 4});
}

TEST_CASE("ProtocolV1: writes equalizer presets and 0xff custom-band data", "[protocol][v1]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
    v1.setEqualizerPreset(0x16);
    REQUIRE(FrameCodec::decode(fake.sentFrames()[0]).payload == std::vector<uint8_t>{0x58, 0x01, 0x16, 0x00});

    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 1 } });
    v1.setEqualizerCustom(5, {-10, 10, 0, 3, -3});
    REQUIRE(FrameCodec::decode(fake.sentFrames()[1]).payload
            == std::vector<uint8_t>{0x58, 0x01, 0xff, 0x06, 15, 0, 20, 10, 13, 7});
}

TEST_CASE("ProtocolV1: reads firmware version and codec", "[protocol][v1]")
{
    FakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    SECTION("firmware is the ASCII tail after the length byte")
    {
        queueReply(fake, {0x05, 0x02, 0x05, '3', '.', '0', '.', '1'});
        REQUIRE(v1.getFirmwareVersion() == "3.0.1");
        REQUIRE(firstRequestPayload(fake) == std::vector<uint8_t>{0x04, 0x02});
    }

    SECTION("codec byte maps to its name")
    {
        queueReply(fake, {0x19, 0x00, 0x02});
        REQUIRE(v1.getCodec() == "AAC");
        REQUIRE(firstRequestPayload(fake) == std::vector<uint8_t>{0x18, 0x00});
    }
}

TEST_CASE("ProtocolV1: sends VPT and sound position commands", "[protocol][v1]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV1 v1(session);

    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
    v1.setVpt(3); // Concert Hall

    REQUIRE(fake.sentCount() == 1);
    auto vptFrame = FrameCodec::decode(fake.sentFrames()[0]);
    REQUIRE(vptFrame.payload == std::vector<uint8_t>{0x48, 0x01, 0x03});

    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 1 } });
    v1.setSoundPosition(1); // Front Left

    REQUIRE(fake.sentCount() == 2);
    auto posFrame = FrameCodec::decode(fake.sentFrames()[1]);
    REQUIRE(posFrame.payload == std::vector<uint8_t>{0x48, 0x02, 0x01});
}

TEST_CASE("ProtocolV1: reads and writes Speak-to-Chat via Smart Talking Mode", "[protocol][v1]")
{
    // V1 uses inquired type 0x05 (SMART_TALKING_MODE), not V2's 0x0c, and the
    // enable byte is not inverted. These literals are the independent source of
    // truth; a V2 copy-paste will fail them.

    SECTION("GET f6 05, on when value at [3] is nonzero even if [2] is zero")
    {
        FakeTransport fake;
        SonyProtocolSession session(&fake);
        session.connect("11:22:33:44:55:66");
        ProtocolV1 v1(session);

        queueReply(fake, {0xf7, 0x05, 0x00, 0x01});
        REQUIRE(v1.getSpeakToChat() == true);
        REQUIRE(firstRequestPayload(fake) == std::vector<uint8_t>{0xf6, 0x05});
    }

    SECTION("GET treats a zero value at [3] as off")
    {
        FakeTransport fake;
        SonyProtocolSession session(&fake);
        session.connect("11:22:33:44:55:66");
        ProtocolV1 v1(session);

        queueReply(fake, {0xf7, 0x05, 0x00, 0x00});
        REQUIRE(v1.getSpeakToChat() == false);
    }

    SECTION("GET still reads enable from [3] when the middle byte is 0x01")
    {
        FakeTransport fake;
        SonyProtocolSession session(&fake);
        session.connect("11:22:33:44:55:66");
        ProtocolV1 v1(session);

        queueReply(fake, {0xf7, 0x05, 0x01, 0x00});
        REQUIRE(v1.getSpeakToChat() == false);
    }

    SECTION("GET treats payload[2] == 0x02 as an active talking session, not off")
    {
        FakeTransport fake;
        SonyProtocolSession session(&fake);
        session.connect("11:22:33:44:55:66");
        ProtocolV1 v1(session);

        queueReply(fake, {0xf7, 0x05, 0x02, 0x00});
        REQUIRE(v1.getSpeakToChat() == true);
    }

    SECTION("GET rejects a truncated reply")
    {
        FakeTransport fake;
        SonyProtocolSession session(&fake);
        session.connect("11:22:33:44:55:66");
        ProtocolV1 v1(session);

        queueReply(fake, {0xf7, 0x05, 0x00});
        REQUIRE_THROWS_AS(v1.getSpeakToChat(), SonyException);
    }

    SECTION("SET enable writes Standard timeout then the non-inverted on bit")
    {
        ReplyingFakeTransport fake;
        SonyProtocolSession session(&fake);
        session.connect("11:22:33:44:55:66");
        ProtocolV1 v1(session);

        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 0 } });
        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 1 } });
        v1.setSpeakToChat(true);
        REQUIRE(dataRequestPayloads(fake) == std::vector<std::vector<uint8_t>>{
            {0xfc, 0x05, 0x00, 0x00, 0x00, 0x01},
            {0xf8, 0x05, 0x01, 0x01},
        });

        fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 2 } });
        v1.setSpeakToChat(false);
        REQUIRE(dataRequestPayloads(fake).back() == std::vector<uint8_t>{0xf8, 0x05, 0x01, 0x00});
        REQUIRE(dataRequestPayloads(fake).size() == 3);
    }
}

TEST_CASE("ProtocolV1: reads and writes pause-when-taken-off and rejects Table 2 wearing query", "[protocol][v1][wearing]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    REQUIRE_THROWS_AS(v1.getWearingState(), SonyException);
    REQUIRE(fake.sentCount() == 0);

    fake.queueReply({
        SonyFrame{ .type = DataType::Ack, .sequence = 0 },
        SonyFrame{ .type = DataType::DataMdr, .sequence = 1, .payload = {0xf7, 0x03, 0x00, 0x01} }
    });
    REQUIRE(v1.getPauseWhenTakenOff() == true);
    REQUIRE(firstRequestPayload(fake) == std::vector<uint8_t>{0xf6, 0x03});

    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 1 } });
    v1.setPauseWhenTakenOff(false);
    REQUIRE(dataRequestPayloads(fake).back() == std::vector<uint8_t>{0xf8, 0x03, 0x00, 0x00});

    fake.queueReply({ SonyFrame{ .type = DataType::Ack, .sequence = 2 } });
    v1.setPauseWhenTakenOff(true);
    REQUIRE(dataRequestPayloads(fake).back() == std::vector<uint8_t>{0xf8, 0x03, 0x00, 0x01});
}

TEST_CASE("ProtocolV1: unsupported features throw Unsupported", "[protocol][v1]")
{
    FakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");

    ProtocolV1 v1(session);

    REQUIRE_THROWS_AS(v1.getDsee(), SonyException);
    REQUIRE_THROWS_AS(v1.setDsee(true), SonyException);
    REQUIRE_THROWS_AS(v1.getAdaptiveVolume(), SonyException);
    REQUIRE_THROWS_AS(v1.getAutoPowerOff(), SonyException);
    REQUIRE_THROWS_AS(v1.getUltMode(), SonyException);
    REQUIRE(fake.sentCount() == 0);
}

TEST_CASE("ProtocolV1: reads and writes dedicated Extra Bass Boost (0x56/0x58 type 0x02)", "[protocol][v1][extrabass]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    // Negative signed byte (-4 = 0xFC)
    fake.queueReply({
        SonyFrame{.type = DataType::Ack, .sequence = 0},
        SonyFrame{.type = DataType::DataMdr, .sequence = 1, .payload = {0x57, 0x02, 0xFC}}
    });
    CHECK(v1.getExtraBassLevel() == -4);
    CHECK(firstRequestPayload(fake) == std::vector<uint8_t>{0x56, 0x02});

    // Set +8 (clamps out-of-range +15 -> +10 = 0x0A)
    fake.queueReply({SonyFrame{.type = DataType::Ack, .sequence = 1}});
    v1.setExtraBassLevel(15);
    CHECK(dataRequestPayloads(fake).back() == std::vector<uint8_t>{0x58, 0x02, 0x0A});
}

TEST_CASE("ProtocolV1: reads model name and physical color via 0x04/0x05 without emitting 0x22", "[protocol][v1][deviceinfo]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    // 04 01 -> 05 01 0A "WH-1000XM4"
    fake.queueReply({
        SonyFrame{.type = DataType::Ack, .sequence = 0},
        SonyFrame{.type = DataType::DataMdr, .sequence = 1,
                  .payload = {0x05, 0x01, 10, 'W', 'H', '-', '1', '0', '0', '0', 'X', 'M', '4'}}
    });
    // 04 03 -> 05 03 <series=0x11> <color=Silver=0x03>
    fake.queueReply({
        SonyFrame{.type = DataType::Ack, .sequence = 1},
        SonyFrame{.type = DataType::DataMdr, .sequence = 0, .payload = {0x05, 0x03, 0x11, 0x03}}
    });

    const DeviceModelInfo info = v1.getDeviceModelInfo();
    CHECK(info.modelName == "WH-1000XM4");
    CHECK(info.series == 0x11);
    CHECK(info.color == DeviceColor::Silver);

    const auto sent = dataRequestPayloads(fake);
    REQUIRE(sent.size() == 2);
    CHECK(sent[0] == std::vector<uint8_t>{0x04, 0x01});
    CHECK(sent[1] == std::vector<uint8_t>{0x04, 0x03});
    for (const auto& payload : sent) {
        CHECK(payload.at(0) != 0x22);
    }
}

TEST_CASE("ProtocolV1: invalid single battery 0xFF falls through to dual query without sending 0x22", "[protocol][v1][battery]")
{
    ReplyingFakeTransport fake;
    SonyProtocolSession session(&fake);
    session.connect("11:22:33:44:55:66");
    ProtocolV1 v1(session);

    // 10 00 -> 11 00 FF 00 (unknown / invalid)
    fake.queueReply({
        SonyFrame{.type = DataType::Ack, .sequence = 0},
        SonyFrame{.type = DataType::DataMdr, .sequence = 1, .payload = {0x11, 0x00, 0xFF, 0x00}}
    });
    // 10 01 -> 11 01 72 00 00 00 (WH-1000XM4 single-cell echo)
    fake.queueReply({
        SonyFrame{.type = DataType::Ack, .sequence = 1},
        SonyFrame{.type = DataType::DataMdr, .sequence = 0, .payload = {0x11, 0x01, 72, 0x00, 0x00, 0x00}}
    });

    const auto bat = v1.getBattery();
    REQUIRE(bat.main.has_value());
    CHECK(*bat.main == 72);
    CHECK_FALSE(bat.charging);

    const auto sent = dataRequestPayloads(fake);
    REQUIRE(sent.size() == 3);
    CHECK(sent[0] == std::vector<uint8_t>{0x10, 0x00});
    CHECK(sent[1] == std::vector<uint8_t>{0x10, 0x01});
    CHECK(sent[2] == std::vector<uint8_t>{0x10, 0x02});
    for (const auto& payload : sent) {
        CHECK(payload.at(0) != 0x22);
    }
}

TEST_CASE("DeviceEventDispatcher: parses V1 0x11/0x13 battery frames without colliding with V2 codec notifications", "[protocol][v1][battery]")
{
    DeviceEventDispatcher dispatcher;

    // V1 single battery reply (0x11 0x00)
    {
        DeviceState state;
        CHECK(dispatcher.parseNotification(
            SonyFrame{.type = DataType::DataMdr, .payload = {0x11, 0x00, 68, 0x01}},
            state, false, /*isProtocolV1=*/true));
        REQUIRE(state.battery.main.has_value());
        CHECK(*state.battery.main == 68);
        CHECK(state.battery.charging);
    }

    // V1 unsolicited single battery notification (0x13 0x00)
    {
        DeviceState state;
        CHECK(dispatcher.parseNotification(
            SonyFrame{.type = DataType::DataMdr, .payload = {0x13, 0x00, 54, 0x00}},
            state, false, /*isProtocolV1=*/true));
        REQUIRE(state.battery.main.has_value());
        CHECK(*state.battery.main == 54);
        CHECK_FALSE(state.battery.charging);
    }

    // V1 over-ear dual echo notification (0x13 0x01)
    {
        DeviceState state;
        CHECK(dispatcher.parseNotification(
            SonyFrame{.type = DataType::DataMdr, .payload = {0x13, 0x01, 41, 0x00, 0x00, 0x00}},
            state, false, /*isProtocolV1=*/true));
        REQUIRE(state.battery.main.has_value());
        CHECK(*state.battery.main == 41);
        CHECK_FALSE(state.battery.left.has_value());
        CHECK_FALSE(state.battery.right.has_value());
    }

    // V1 0x13 0x02 must NOT fall through to V2 codec parsing.
    {
        DeviceState state;
        CHECK_FALSE(dispatcher.parseNotification(
            SonyFrame{.type = DataType::DataMdr, .payload = {0x13, 0x02, 0x10}},
            state, false, /*isProtocolV1=*/true));
        CHECK(state.codec.empty());
    }

    // V2 0x13 0x02 still parses as codec (LDAC).
    {
        DeviceState state;
        CHECK(dispatcher.parseNotification(
            SonyFrame{.type = DataType::DataMdr, .payload = {0x13, 0x02, 0x10}},
            state, false, /*isProtocolV1=*/false));
        CHECK(state.codec == "LDAC");
    }
}
