#pragma once
#include "sony/transport/FakeTransport.h"
#include "sony/protocol/FrameCodec.h"
#include <atomic>
// Alternating sequence numbers and subtype-specific replies exercise real
// request matching rather than bypassing the session machinery.
class ReplyTransport : public sony::transport::FakeTransport {
public:
    std::vector<std::string> attempts;
    std::string failAddress;
    void connect(const sony::transport::DeviceAddress& address) override {
        attempts.push_back(address.str());
        if (address.str() == failAddress) throw sony::SonyException(sony::SonyErrorCode::TransportFailure, "Device is off");
        seq = 0; clearIncoming(); FakeTransport::connect(address);
    }
    size_t send(std::span<const std::byte> data) override {
        const auto count = FakeTransport::send(data);
        std::vector<uint8_t> bytes;
        for (auto b : data) bytes.push_back(static_cast<uint8_t>(b));
        auto frame = sony::protocol::FrameCodec::decode(bytes);
        using namespace sony::protocol;
        if (frame.type == DataType::DataMdrNo2) {
            queueIncoming(FrameCodec::encode({DataType::Ack, static_cast<uint8_t>(1 - (frame.sequence & 1)), {}}));
            return count;
        }
        if (frame.type != DataType::DataMdr) return count;
        queueIncoming(FrameCodec::encode({DataType::Ack, static_cast<uint8_t>(1 - (frame.sequence & 1)), {}}));
        const auto& p = frame.payload;
        if (p.empty()) return count;
        std::vector<uint8_t> reply;
        if (p[0] == 0) reply = {1,0};
        if (p[0] == 0x12 && p.size() >= 2 && p[1] == 0x02) reply = {0x13,0x02,0x02}; // AAC
        if (p[0] == 0x12 && p.size() >= 2 && p[1] == 0x03) reply = {0x13,0x03,0x02,0x01}; // DSEE Extreme VALID
        if (p[0] == 0x22) {
            if (p[1] == 9) reply = {0x23,9,81,0,79,0};
            else reply = {0x23,p[1],85,0};
        }
        if (p[0] == 0x66) reply = {0x67,p[1],1,1,0,0,0};
        if (p[0] == 0x66 && p[1] == 0x15) reply = {0x67,0x15,1,1,0,2,0,1};
        if (p[0] == 0x56 && p.size() >= 2 && p[1] == 0x03) reply = {0x57,0x03,0x00,0x01,0x06,10,11,12,13,14,15};
        else if (p[0] == 0x56 && p.size() >= 2 && p[1] == 0x02) reply = {0x57,0x02,0x04};
        else if (p[0] == 0x56) reply = {0x57,0,0,6,10,11,12,13,14,15};
        if (p[0] == 0xd0 && p.size() >= 2 && p[1] == 0xd1) {
            reply = {0xd1,0xd1,0x00,0x01,18,'M','U','L','T','I','P','O','I','N','T','_','S','E','T','T','I','N','G',0x00};
        }
        if (p[0] == 0xd6 && p.size() >= 2 && p[1] == 0xd1) reply = {0xd7,0xd1,0x00,0x00}; // ON
        if (p[0] == 0xe0 && p.size() >= 2 && p[1] == 0x01) reply = {0xe1,0x01,0x02};
        if (p[0] == 0xe2 && p.size() >= 2 && p[1] == 0x01) reply = {0xe3,0x01,0x01};
        if (p[0] == 0xe6) {
            if (p.size() >= 2 && p[1] == 0x01) reply = {0xe7,0x01,0x00};
            else if (p.size() >= 2 && p[1] == 0x00) reply = {0xe7,0x00,0x00};
        }
        if (!reply.empty()) notify(reply);
        return count;
    }
    void notify(std::vector<uint8_t> payload) {
        queueIncoming(sony::protocol::FrameCodec::encode({sony::protocol::DataType::DataMdr,
            static_cast<uint8_t>(seq++ & 1), std::move(payload)}));
    }
private:
    std::atomic<unsigned> seq{0};
};
