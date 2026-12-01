#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

#include "protocol/frame_codec.hpp"
#include "protocol/ring_buffer.hpp"

using gateway::Command;
using gateway::DecodeResult;
using gateway::Frame;
using gateway::FrameCodec;
using gateway::RingBuffer;

// 1. 标准 CRC-16/MODBUS 向量测试
static void TestCrc16Modbus() {
    const uint8_t sample[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    // 国际标准 CRC-16/MODBUS("123456789") == 0x4B37
    assert(FrameCodec::CalcCrc16Modbus(sample, sizeof(sample)) == 0x4B37);
    assert(FrameCodec::CalcCrc16Modbus(nullptr, 0) == 0xFFFF);
    assert(FrameCodec::CalcCrc16Modbus(nullptr, 5) == 0xFFFF);
}

// 2. 编码大端布局校验、往返解码、最大/超长载荷边界测试
static void TestEncodeDecodeBasic() {
    // 2.1 空载荷心跳帧（对照 docs/protocol.md 第 5 节示例）
    Frame ping;
    ping.version = gateway::kProtocolVersionV1;
    ping.cmd = static_cast<uint8_t>(Command::kHeartbeatReq);
    ping.seq = 0x1234;
    ping.payload = {};

    std::vector<uint8_t> raw = FrameCodec::Encode(ping);
    assert(raw.size() == gateway::kFrameMinLen);
    // 验证大端字段布局
    assert(raw[0] == 0xAA && raw[1] == 0x55);
    assert(raw[2] == 0x01);
    assert(raw[3] == 0x01);
    assert(raw[4] == 0x12 && raw[5] == 0x34);  // Seq 大端
    assert(raw[6] == 0x00 && raw[7] == 0x00);  // PayloadLen 大端

    RingBuffer rb(1024);
    assert(rb.Write(raw.data(), raw.size()) == raw.size());
    Frame decoded;
    assert(FrameCodec::TryDecode(rb, decoded) == DecodeResult::kOk);
    assert(decoded.version == ping.version);
    assert(decoded.cmd == ping.cmd);
    assert(decoded.seq == ping.seq);
    assert(decoded.payload.empty());
    assert(rb.ReadableBytes() == 0);

    // 2.2 最大允许载荷 (4096 字节)
    Frame max_frame;
    max_frame.cmd = static_cast<uint8_t>(Command::kLedControlReq);
    max_frame.seq = 0xBEEF;
    max_frame.payload.resize(gateway::kMaxPayloadLen);
    for (size_t i = 0; i < max_frame.payload.size(); ++i) {
        max_frame.payload[i] = static_cast<uint8_t>(i & 0xFF);
    }
    std::vector<uint8_t> max_raw = FrameCodec::Encode(max_frame);
    assert(max_raw.size() == gateway::kFrameMinLen + gateway::kMaxPayloadLen);

    RingBuffer big_rb(8192);
    assert(big_rb.Write(max_raw.data(), max_raw.size()) == max_raw.size());
    Frame max_decoded;
    assert(FrameCodec::TryDecode(big_rb, max_decoded) == DecodeResult::kOk);
    assert(max_decoded.seq == 0xBEEF);
    assert(max_decoded.payload == max_frame.payload);

    // 2.3 超过最大载荷 (4097 字节) 应拒绝编码并返回空数组
    Frame too_big;
    too_big.payload.resize(gateway::kMaxPayloadLen + 1, 0xAB);
    assert(FrameCodec::Encode(too_big).empty());
}

// 3. TCP 粘包测试：连续 5 帧一次性写入，循环全部拆出
static void TestStickyPackets() {
    RingBuffer rb(4096);
    std::vector<Frame> sent;
    for (uint16_t i = 0; i < 5; ++i) {
        Frame f;
        f.cmd = static_cast<uint8_t>(Command::kSysStatusReq);
        f.seq = static_cast<uint16_t>(100 + i);
        f.payload = {static_cast<uint8_t>(i), static_cast<uint8_t>(i + 10), static_cast<uint8_t>(i + 20)};
        sent.push_back(f);

        std::vector<uint8_t> bytes = FrameCodec::Encode(f);
        assert(rb.Write(bytes.data(), bytes.size()) == bytes.size());
    }

    for (size_t i = 0; i < sent.size(); ++i) {
        Frame out;
        assert(FrameCodec::TryDecode(rb, out) == DecodeResult::kOk);
        assert(out.cmd == sent[i].cmd);
        assert(out.seq == sent[i].seq);
        assert(out.payload == sent[i].payload);
    }
    Frame dummy;
    assert(FrameCodec::TryDecode(rb, dummy) == DecodeResult::kNeedMoreData);
    assert(rb.ReadableBytes() == 0);
}

// 4. TCP 极端半包测试：每次只喂入 1 个字节
static void TestByteByByteHalfPacket() {
    Frame f;
    f.cmd = static_cast<uint8_t>(Command::kLedControlReq);
    f.seq = 42;
    f.payload = {0x01, 0x01, 0xFE, 0xDC};
    std::vector<uint8_t> raw = FrameCodec::Encode(f);

    RingBuffer rb(64);
    Frame out;
    for (size_t i = 0; i < raw.size() - 1; ++i) {
        assert(rb.Write(&raw[i], 1) == 1);
        assert(FrameCodec::TryDecode(rb, out) == DecodeResult::kNeedMoreData);
    }
    // 最后一个字节到达，应立即解包成功
    assert(rb.Write(&raw.back(), 1) == 1);
    assert(FrameCodec::TryDecode(rb, out) == DecodeResult::kOk);
    assert(out.seq == 42 && out.payload == f.payload);
    assert(rb.ReadableBytes() == 0);
}

// 5. 专项回归测试：6 字节脏数据 + 真帧头前 2 字节 (0xAA 0x55) 半包
static void TestGarbageFollowedByMagicHalfPacket() {
    Frame f;
    f.cmd = static_cast<uint8_t>(Command::kGatewayStatsReq);
    f.seq = 777;
    f.payload = {0xDE, 0xAD, 0xBE, 0xEF};
    std::vector<uint8_t> raw = FrameCodec::Encode(f);

    RingBuffer rb(64);
    // 先写入 6 字节脏数据 + 真帧头前 2 字节，共 8 字节
    const uint8_t garbage[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    assert(rb.Write(garbage, 6) == 6);
    assert(rb.Write(raw.data(), 2) == 2);

    Frame out;
    // 滑掉 6 字节脏数据后只剩 0xAA 0x55，必须返回 kNeedMoreData，绝不能吞掉 0xAA
    assert(FrameCodec::TryDecode(rb, out) == DecodeResult::kNeedMoreData);
    assert(rb.ReadableBytes() == 2);

    // 再喂入剩余字节，必须顺利解出完整帧
    assert(rb.Write(raw.data() + 2, raw.size() - 2) == raw.size() - 2);
    assert(FrameCodec::TryDecode(rb, out) == DecodeResult::kOk);
    assert(out.seq == 777 && out.payload == f.payload);
    assert(rb.ReadableBytes() == 0);
}

// 6. 假帧头（错误版本 / 超长长度 / 0xAA 0xAA 0x55）+ CRC 篡改重同步测试
static void TestResyncOnErrors() {
    Frame good;
    good.cmd = static_cast<uint8_t>(Command::kHeartbeatReq);
    good.seq = 999;
    good.payload = {0x07, 0x08};
    std::vector<uint8_t> good_raw = FrameCodec::Encode(good);

    // 6.1 假帧头（坏版本号 0x99）+ 嵌套 0xAA + 合法帧
    {
        RingBuffer rb(128);
        const uint8_t fake_ver[8] = {0xAA, 0x55, 0x99, 0x01, 0x00, 0x01, 0x00, 0x00};
        const uint8_t extra_aa = 0xAA;
        rb.Write(fake_ver, sizeof(fake_ver));
        rb.Write(&extra_aa, 1);
        rb.Write(good_raw.data(), good_raw.size());

        Frame out;
        bool got_invalid = false;
        bool got_ok = false;
        while (true) {
            DecodeResult res = FrameCodec::TryDecode(rb, out);
            if (res == DecodeResult::kInvalidHeader) {
                got_invalid = true;
            } else if (res == DecodeResult::kOk) {
                got_ok = true;
                break;
            } else if (res == DecodeResult::kNeedMoreData) {
                break;
            }
        }
        assert(got_invalid && got_ok);
        assert(out.seq == 999 && out.payload == good.payload);
    }

    // 6.2 假帧头（超长长度 0xFFFF）+ 合法帧
    {
        RingBuffer rb(128);
        const uint8_t fake_len[8] = {0xAA, 0x55, 0x01, 0x01, 0x00, 0x01, 0xFF, 0xFF};
        rb.Write(fake_len, sizeof(fake_len));
        rb.Write(good_raw.data(), good_raw.size());

        Frame out;
        bool got_invalid = false;
        bool got_ok = false;
        while (true) {
            DecodeResult res = FrameCodec::TryDecode(rb, out);
            if (res == DecodeResult::kInvalidHeader) {
                got_invalid = true;
            } else if (res == DecodeResult::kOk) {
                got_ok = true;
                break;
            } else if (res == DecodeResult::kNeedMoreData) {
                break;
            }
        }
        assert(got_invalid && got_ok);
        assert(out.seq == 999 && out.payload == good.payload);
    }

    // 6.3 CRC 校验错误帧 + 合法帧（验证错误重同步不会卡死连接）
    {
        RingBuffer rb(128);
        std::vector<uint8_t> bad_crc = good_raw;
        bad_crc[8] ^= 0xFF;  // 篡改载荷第 1 字节，破坏 CRC
        rb.Write(bad_crc.data(), bad_crc.size());
        rb.Write(good_raw.data(), good_raw.size());

        Frame out;
        bool got_crc_err = false;
        bool got_ok = false;
        while (true) {
            DecodeResult res = FrameCodec::TryDecode(rb, out);
            if (res == DecodeResult::kCrcError) {
                got_crc_err = true;
            } else if (res == DecodeResult::kOk) {
                got_ok = true;
                break;
            } else if (res == DecodeResult::kNeedMoreData) {
                break;
            }
        }
        assert(got_crc_err && got_ok);
        assert(out.seq == 999 && out.payload == good.payload);
    }
}

int main() {
    TestCrc16Modbus();
    TestEncodeDecodeBasic();
    TestStickyPackets();
    TestByteByByteHalfPacket();
    TestGarbageFollowedByMagicHalfPacket();
    TestResyncOnErrors();
    std::cout << "[PASS] All FrameCodec tests passed!" << std::endl;
    return 0;
}
