#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iostream>
#include <limits>
#include <random>
#include <vector>

#include "protocol/ring_buffer.hpp"

using gateway::RingBuffer;

// 1. 基础读写、Peek、Consume 与写满截断测试
static void TestBasic() {
    RingBuffer rb(5);
    assert(rb.Capacity() == 5);
    assert(rb.ReadableBytes() == 0);
    assert(rb.WritableBytes() == 5);

    uint8_t data1[3] = {1, 2, 3};
    assert(rb.Write(data1, 3) == 3);
    assert(rb.ReadableBytes() == 3);
    assert(rb.WritableBytes() == 2);

    uint8_t out[5] = {};
    assert(rb.Peek(out, 3));
    assert(out[0] == 1 && out[1] == 2 && out[2] == 3);
    // Peek 不应改变可读字节数
    assert(rb.ReadableBytes() == 3);

    // 再写 3 字节，但只剩 2 字节空位，应截断为写入 2 字节
    uint8_t data2[3] = {4, 5, 6};
    assert(rb.Write(data2, 3) == 2);
    assert(rb.ReadableBytes() == 5);
    assert(rb.WritableBytes() == 0);

    // 已满时再写应返回 0
    assert(rb.Write(data2, 1) == 0);

    rb.Consume(2);
    assert(rb.ReadableBytes() == 3);
    assert(rb.Peek(out, 3));
    assert(out[0] == 3 && out[1] == 4 && out[2] == 5);
}

// 2. 强制触发 Write 的两段 memcpy 回绕 + Peek 跨数组末尾回绕 + 非零 offset
static void TestWrapAround() {
    RingBuffer rb(5);

    // 写入 4 字节 -> write_pos = 4, read_pos = 0, size = 4
    uint8_t a[4] = {10, 20, 30, 40};
    assert(rb.Write(a, 4) == 4);

    // 消费 2 字节 -> write_pos = 4, read_pos = 2, size = 2（剩余 [30, 40]）
    rb.Consume(2);
    assert(rb.ReadableBytes() == 2);

    // 再写入 3 字节 -> size_left = 5 - 4 = 1 < 3，必进 Write 的 else 两段 memcpy 分支
    // 写入后底层数组应为: [60, 70, 30, 40, 50]，逻辑顺序为 [30, 40, 50, 60, 70]
    uint8_t b[3] = {50, 60, 70};
    assert(rb.Write(b, 3) == 3);
    assert(rb.ReadableBytes() == 5);
    assert(rb.WritableBytes() == 0);

    // 整段跨尾 Peek
    uint8_t full[5] = {};
    assert(rb.Peek(full, 5, 0));
    uint8_t expected_full[5] = {30, 40, 50, 60, 70};
    assert(std::memcmp(full, expected_full, 5) == 0);

    // 非零 offset 且跨数组末尾 Peek（从逻辑下标 2 开始看 3 字节 -> [50, 60, 70]）
    uint8_t slice[3] = {};
    assert(rb.Peek(slice, 3, 2));
    assert(slice[0] == 50 && slice[1] == 60 && slice[2] == 70);

    // 消费跨过数组末尾（消费 4 字节后只剩 [70]）
    rb.Consume(4);
    assert(rb.ReadableBytes() == 1);
    uint8_t last = 0;
    assert(rb.Peek(&last, 1));
    assert(last == 70);
}

// 3. 异常输入、防溢出、超额消费、Clear 与零容量测试
static void TestEdgeCases() {
    RingBuffer rb(8);
    uint8_t buf[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t out[8] = {};

    // nullptr 与 len == 0
    assert(rb.Write(nullptr, 5) == 0);
    assert(rb.Write(buf, 0) == 0);
    assert(rb.Peek(nullptr, 0, 0) == true);
    assert(rb.Peek(nullptr, 1, 0) == false);

    assert(rb.Write(buf, 4) == 4);
    assert(rb.Peek(nullptr, 2, 0) == false);
    assert(rb.Peek(out, 5, 0) == false);

    // 无符号加法溢出防护测试
    const size_t kMax = std::numeric_limits<size_t>::max();
    assert(rb.Peek(out, kMax, 1) == false);
    assert(rb.Peek(out, 1, kMax) == false);
    assert(rb.Peek(out, kMax, kMax) == false);

    // 超额 Consume 与 Clear
    rb.Consume(kMax);
    assert(rb.ReadableBytes() == 0);
    assert(rb.WritableBytes() == 8);

    assert(rb.Write(buf, 6) == 6);
    rb.Clear();
    assert(rb.ReadableBytes() == 0);
    assert(rb.WritableBytes() == 8);
    assert(rb.Write(buf, 8) == 8);

    // 零容量缓冲区不能除零崩溃
    RingBuffer rb0(0);
    assert(rb0.Capacity() == 0);
    assert(rb0.Write(buf, 4) == 0);
    assert(rb0.Peek(out, 1) == false);
    assert(rb0.Peek(out, 0) == true);
    rb0.Consume(10);
    rb0.Clear();
}

// 4. 随机压力测试：用 std::deque<uint8_t> 作为标准对照模型，连续跑 10000 轮随机操作
static void TestRandomStress() {
    const size_t kCap = 17;  // 故意选质数容量，最大化触发各种回绕边界
    RingBuffer rb(kCap);
    std::deque<uint8_t> ref;

    std::mt19937 rng(20261130);
    std::uniform_int_distribution<int> op_dist(0, 3);
    std::uniform_int_distribution<size_t> len_dist(0, 25);
    std::uniform_int_distribution<int> byte_dist(0, 255);

    for (int step = 0; step < 10000; ++step) {
        int op = op_dist(rng);
        if (op == 0 || op == 1) {
            // 随机写入
            size_t len = len_dist(rng);
            std::vector<uint8_t> in(len);
            for (size_t i = 0; i < len; ++i) {
                in[i] = static_cast<uint8_t>(byte_dist(rng));
            }
            size_t expected_write = std::min(len, kCap - ref.size());
            size_t actual_write = rb.Write(in.empty() ? nullptr : in.data(), len);
            assert(actual_write == expected_write);
            for (size_t i = 0; i < expected_write; ++i) {
                ref.push_back(in[i]);
            }
        } else if (op == 2) {
            // 随机 offset + len 偷看并逐字节校验
            size_t offset = len_dist(rng);
            size_t len = len_dist(rng);
            std::vector<uint8_t> out(len, 0);
            bool expected_ok = (offset <= ref.size() && len <= ref.size() - offset);
            bool actual_ok = rb.Peek(out.empty() ? nullptr : out.data(), len, offset);
            assert(actual_ok == expected_ok);
            if (actual_ok) {
                for (size_t i = 0; i < len; ++i) {
                    assert(out[i] == ref[offset + i]);
                }
            }
        } else {
            // 随机消费
            size_t len = len_dist(rng);
            size_t expected_consume = std::min(len, ref.size());
            rb.Consume(len);
            for (size_t i = 0; i < expected_consume; ++i) {
                ref.pop_front();
            }
        }

        assert(rb.ReadableBytes() == ref.size());
        assert(rb.WritableBytes() == kCap - ref.size());
    }
}

int main() {
    TestBasic();
    TestWrapAround();
    TestEdgeCases();
    TestRandomStress();
    std::cout << "[PASS] All RingBuffer tests (including 10,000 random stress ops) passed!" << std::endl;
    return 0;
}
