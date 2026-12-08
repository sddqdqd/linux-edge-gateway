#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <thread>
#include <vector>

#include "common/config.hpp"
#include "net/reactor_server.hpp"
#include "protocol/frame_codec.hpp"
#include "protocol/ring_buffer.hpp"

using namespace gateway;

namespace {

uint16_t ReadBe16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t ReadBe32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

int ConnectToServer(uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);

    // 设置收发超时，防止测试卡死
    struct timeval tv{};
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    assert(::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) == 1);

    int ret = -1;
    for (int retry = 0; retry < 30; ++retry) {
        ret = ::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
        if (ret == 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    assert(ret == 0);
    return fd;
}

void SendAll(int fd, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(fd, data + sent, len - sent, 0);
        assert(n > 0);
        sent += static_cast<size_t>(n);
    }
}

Frame RecvFrame(int fd, RingBuffer& rx_buf) {
    uint8_t tmp[1024];
    while (true) {
        Frame frame;
        DecodeResult res = FrameCodec::TryDecode(rx_buf, frame);
        if (res == DecodeResult::kOk) {
            return frame;
        }
        assert(res == DecodeResult::kNeedMoreData);
        ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        assert(n > 0);
        size_t w = rx_buf.Write(tmp, static_cast<size_t>(n));
        assert(w == static_cast<size_t>(n));
    }
}

Frame BuildReq(Command cmd, uint16_t seq, std::vector<uint8_t> payload = {}) {
    Frame f;
    f.version = kProtocolVersionV1;
    f.cmd = static_cast<uint8_t>(cmd);
    f.seq = seq;
    f.payload = std::move(payload);
    return f;
}

void TestBasicCommands(uint16_t port) {
    std::cout << "[Test 1] 4 条业务命令 + 非法参数 + 未知命令..." << std::endl;
    int fd = ConnectToServer(port);
    RingBuffer rx_buf(8192);

    // 1. 心跳 Ping/Pong
    {
        auto raw = FrameCodec::Encode(BuildReq(Command::kHeartbeatReq, 1001));
        SendAll(fd, raw.data(), raw.size());
        Frame resp = RecvFrame(fd, rx_buf);
        assert(resp.cmd == (static_cast<uint8_t>(Command::kHeartbeatReq) | static_cast<uint8_t>(Command::kResponseMask)));
        assert(resp.seq == 1001);
        assert(resp.payload.size() == 5);
        assert(resp.payload[0] == static_cast<uint8_t>(StatusCode::kOk));
        uint32_t uptime = ReadBe32(&resp.payload[1]);
        assert(uptime > 0);
    }

    // 2. 系统状态查询
    {
        auto raw = FrameCodec::Encode(BuildReq(Command::kSysStatusReq, 1002));
        SendAll(fd, raw.data(), raw.size());
        Frame resp = RecvFrame(fd, rx_buf);
        assert(resp.cmd == (static_cast<uint8_t>(Command::kSysStatusReq) | static_cast<uint8_t>(Command::kResponseMask)));
        assert(resp.seq == 1002);
        assert(resp.payload.size() == 13);
        assert(resp.payload[0] == static_cast<uint8_t>(StatusCode::kOk));
        uint32_t mem_total = ReadBe32(&resp.payload[5]);
        assert(mem_total > 0);
    }

    // 3. LED 控制（正常 + 参数长度非法）
    {
        auto raw = FrameCodec::Encode(BuildReq(Command::kLedControlReq, 1003, {0, 1}));
        SendAll(fd, raw.data(), raw.size());
        Frame resp = RecvFrame(fd, rx_buf);
        assert(resp.cmd == (static_cast<uint8_t>(Command::kLedControlReq) | static_cast<uint8_t>(Command::kResponseMask)));
        assert(resp.seq == 1003);
        assert(resp.payload.size() == 3);
        assert(resp.payload[0] == static_cast<uint8_t>(StatusCode::kOk));
        assert(resp.payload[1] == 0);
        assert(resp.payload[2] == 1);

        // 非法参数（只传 1 字节）
        auto bad_raw = FrameCodec::Encode(BuildReq(Command::kLedControlReq, 1004, {0}));
        SendAll(fd, bad_raw.data(), bad_raw.size());
        Frame bad_resp = RecvFrame(fd, rx_buf);
        assert(bad_resp.seq == 1004);
        assert(bad_resp.payload.size() == 1);
        assert(bad_resp.payload[0] == static_cast<uint8_t>(StatusCode::kErrInvalidParam));
    }

    // 4. 网关统计查询
    {
        auto raw = FrameCodec::Encode(BuildReq(Command::kGatewayStatsReq, 1005));
        SendAll(fd, raw.data(), raw.size());
        Frame resp = RecvFrame(fd, rx_buf);
        assert(resp.cmd == (static_cast<uint8_t>(Command::kGatewayStatsReq) | static_cast<uint8_t>(Command::kResponseMask)));
        assert(resp.seq == 1005);
        assert(resp.payload.size() == 11);
        assert(resp.payload[0] == static_cast<uint8_t>(StatusCode::kOk));
        uint16_t active_conns = ReadBe16(&resp.payload[1]);
        uint32_t rx_frames = ReadBe32(&resp.payload[3]);
        assert(active_conns >= 1);
        assert(rx_frames >= 5);
    }

    // 5. 未知命令字
    {
        Frame unknown_req;
        unknown_req.version = kProtocolVersionV1;
        unknown_req.cmd = 0x7F;
        unknown_req.seq = 1006;
        auto raw = FrameCodec::Encode(unknown_req);
        SendAll(fd, raw.data(), raw.size());
        Frame resp = RecvFrame(fd, rx_buf);
        assert(resp.seq == 1006);
        assert(resp.payload.size() == 1);
        assert(resp.payload[0] == static_cast<uint8_t>(StatusCode::kErrUnknownCmd));
    }

    ::close(fd);
    std::cout << "  -> PASSED!" << std::endl;
}

void TestStickyHalfAndCorrupt(uint16_t port) {
    std::cout << "[Test 2] 粘包 + 逐字节半包 + 脏数据/CRC 篡改重同步..." << std::endl;
    int fd = ConnectToServer(port);
    RingBuffer rx_buf(8192);

    // 1. 粘包：3 帧拼在一起一次发送
    auto f1 = FrameCodec::Encode(BuildReq(Command::kHeartbeatReq, 2001));
    auto f2 = FrameCodec::Encode(BuildReq(Command::kHeartbeatReq, 2002));
    auto f3 = FrameCodec::Encode(BuildReq(Command::kHeartbeatReq, 2003));
    std::vector<uint8_t> sticky;
    sticky.insert(sticky.end(), f1.begin(), f1.end());
    sticky.insert(sticky.end(), f2.begin(), f2.end());
    sticky.insert(sticky.end(), f3.begin(), f3.end());
    SendAll(fd, sticky.data(), sticky.size());

    // 线程池并行执行，3 帧回包顺序不强求严格有序，校验集合完整即可
    bool seen[3] = {false, false, false};
    for (int i = 0; i < 3; ++i) {
        Frame r = RecvFrame(fd, rx_buf);
        assert(r.seq >= 2001 && r.seq <= 2003);
        seen[r.seq - 2001] = true;
    }
    assert(seen[0] && seen[1] && seen[2]);

    // 2. 半包：逐字节慢速发送
    auto half = FrameCodec::Encode(BuildReq(Command::kHeartbeatReq, 2004));
    for (size_t i = 0; i < half.size(); ++i) {
        SendAll(fd, &half[i], 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Frame half_resp = RecvFrame(fd, rx_buf);
    assert(half_resp.seq == 2004);

    // 3. 脏数据 + CRC 篡改帧 + 正常帧
    std::vector<uint8_t> dirty = {0x12, 0x34, 0xAA, 0x00, 0x55};
    auto bad_crc = FrameCodec::Encode(BuildReq(Command::kHeartbeatReq, 2005));
    bad_crc.back() ^= 0xFF;  // 篡改 CRC
    auto good_after = FrameCodec::Encode(BuildReq(Command::kHeartbeatReq, 2006));

    std::vector<uint8_t> mix;
    mix.insert(mix.end(), dirty.begin(), dirty.end());
    mix.insert(mix.end(), bad_crc.begin(), bad_crc.end());
    mix.insert(mix.end(), good_after.begin(), good_after.end());
    SendAll(fd, mix.data(), mix.size());

    Frame sync_resp = RecvFrame(fd, rx_buf);
    assert(sync_resp.seq == 2006);

    // 查统计确认 crc_errors >= 1
    auto stat_raw = FrameCodec::Encode(BuildReq(Command::kGatewayStatsReq, 2007));
    SendAll(fd, stat_raw.data(), stat_raw.size());
    Frame stat_resp = RecvFrame(fd, rx_buf);
    uint32_t crc_errs = ReadBe32(&stat_resp.payload[7]);
    assert(crc_errs >= 1);

    ::close(fd);
    std::cout << "  -> PASSED!" << std::endl;
}

void TestConcurrentClients(uint16_t port) {
    std::cout << "[Test 3] 10 客户端并发 × 每人 50 帧 = 500 帧压测..." << std::endl;
    constexpr int kClients = 10;
    constexpr int kFramesPerClient = 50;
    std::vector<std::thread> threads;

    for (int c = 0; c < kClients; ++c) {
        threads.emplace_back([port, c]() {
            int fd = ConnectToServer(port);
            RingBuffer rx_buf(8192);
            for (int i = 0; i < kFramesPerClient; ++i) {
                uint16_t seq = static_cast<uint16_t>(c * 100 + i + 1);
                auto raw = FrameCodec::Encode(BuildReq(Command::kHeartbeatReq, seq));
                SendAll(fd, raw.data(), raw.size());
                Frame resp = RecvFrame(fd, rx_buf);
                assert(resp.seq == seq);
                assert(resp.payload.size() == 5);
                assert(resp.payload[0] == static_cast<uint8_t>(StatusCode::kOk));
            }
            ::close(fd);
        });
    }
    for (auto& t : threads) {
        t.join();
    }
    std::cout << "  -> PASSED!" << std::endl;
}

void TestIdleTimeout(uint16_t port) {
    std::cout << "[Test 4] 心跳超时自动踢人 (timeout=2s)..." << std::endl;
    int fd = ConnectToServer(port);
    // 什么都不发，等待服务端 SweepTimeoutConnections 踢掉
    uint8_t buf[16];
    ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
    assert(n == 0);  // 对端（服务端）已主动关闭连接
    ::close(fd);
    std::cout << "  -> PASSED!" << std::endl;
}

}  // namespace

int main() {
    std::signal(SIGPIPE, SIG_IGN);

    GatewayConfig cfg;
    cfg.listen_ip = "127.0.0.1";
    cfg.listen_port = 18888;
    cfg.worker_threads = 4;
    cfg.max_connections = 32;
    cfg.heartbeat_timeout_sec = 2;

    ReactorServer server(cfg);
    assert(server.Init());

    std::thread server_thread([&server]() {
        server.Run();
    });

    TestBasicCommands(cfg.listen_port);
    TestStickyHalfAndCorrupt(cfg.listen_port);
    TestConcurrentClients(cfg.listen_port);
    TestIdleTimeout(cfg.listen_port);

    std::cout << "[Test 5] 优雅停机 (Stop + eventfd 唤醒)..." << std::endl;
    auto t0 = std::chrono::steady_clock::now();
    server.Stop();
    server_thread.join();
    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
    assert(elapsed_ms < 500);
    std::cout << "  -> PASSED! (停机耗时 " << elapsed_ms << " ms)" << std::endl;

    std::cout << "\n=== ALL REACTOR SERVER TESTS PASSED! ===" << std::endl;
    return 0;
}
