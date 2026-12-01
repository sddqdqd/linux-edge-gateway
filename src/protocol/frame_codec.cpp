#include "protocol/frame_codec.hpp"
#include <cstdint>

namespace gateway {

uint16_t FrameCodec::CalcCrc16Modbus(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0) return 0xFFFF;
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x0001) {
                crc = (crc >> 1) ^ 0xA001;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

std::vector<uint8_t> FrameCodec::Encode(const Frame& frame) {
    if (frame.payload.size() > kMaxPayloadLen) {
        return {};
    }
    std::vector<uint8_t> out;
    out.reserve(kFrameMinLen + frame.payload.size());
    out.push_back(kFrameMagicHigh);
    out.push_back(kFrameMagicLow);
    out.push_back(frame.version);
    out.push_back(frame.cmd);
    out.push_back(static_cast<uint8_t>((frame.seq >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(frame.seq & 0xFF));
    out.push_back(static_cast<uint8_t>((frame.payload.size() >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(frame.payload.size() & 0xFF));
    out.insert(out.end(), frame.payload.begin(), frame.payload.end());
    uint16_t crc = CalcCrc16Modbus(out.data(), out.size());
    out.push_back(static_cast<uint8_t>((crc >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(crc & 0xFF));
    return out;
}

DecodeResult FrameCodec::TryDecode(RingBuffer& rb, Frame& out_frame) {
    while (rb.ReadableBytes() >= 2) {
    uint8_t magic[2] = {};
    rb.Peek(magic, 2);
    if (magic[0] == kFrameMagicHigh && magic[1] == kFrameMagicLow) {
        break;
    }
    rb.Consume(1);
    }

    if (rb.ReadableBytes() < kFrameHeaderLen) {
    return DecodeResult::kNeedMoreData;
    }

    uint8_t header[kFrameHeaderLen]= {};
    uint8_t version, cmd;
    uint16_t seq, payload_len;
    rb.Peek(header, kFrameHeaderLen);
    version = header[2];
    cmd = header[3];
    seq = (static_cast<uint16_t>(header[4]) << 8) | static_cast<uint16_t>(header[5]);
    payload_len = (static_cast<uint16_t>(header[6]) << 8) | static_cast<uint16_t>(header[7]);
    if (version != kProtocolVersionV1 || payload_len > kMaxPayloadLen) {
        rb.Consume(1);
        return DecodeResult::kInvalidHeader;
    }
    size_t total_len = kFrameMinLen + payload_len;
    if (rb.ReadableBytes() < total_len) {
        return DecodeResult::kNeedMoreData;
    }
    std::vector<uint8_t> raw(total_len);
    rb.Peek(raw.data(), total_len);
    uint16_t expected_crc = CalcCrc16Modbus(raw.data(), total_len - kFrameCrcLen);
    uint16_t actual_crc = (static_cast<uint16_t>(raw[total_len - kFrameCrcLen]) << 8) | static_cast<uint16_t>(raw[total_len - kFrameCrcLen + 1]);
    if (expected_crc != actual_crc) {
        rb.Consume(1);
        return DecodeResult::kCrcError;
    }

    out_frame.version = version;
    out_frame.cmd = cmd;
    out_frame.seq = seq;
    out_frame.payload.assign(raw.begin() + kFrameHeaderLen, raw.end() - kFrameCrcLen);
    rb.Consume(total_len);
    return DecodeResult::kOk;
}

}  // namespace gateway
