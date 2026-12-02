#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>

#include "hal/hal_device.h"

// 1. 测试默认路径（WSL2 无硬件节点时的降级逻辑 + 真实 /proc/meminfo 读取）
static void TestDefaultFallbackAndMeminfo() {
    hal_sys_status_t status;
    int rc = hal_get_sys_status(&status);
    assert(rc == 0);
    assert(status.cpu_temp_millic > 0);
    assert(status.mem_total_kb > 0);
    assert(status.mem_avail_kb > 0);
    assert(status.mem_avail_kb <= status.mem_total_kb);

    std::cout << "[PASS] TestDefaultFallbackAndMeminfo "
              << "(temp=" << status.cpu_temp_millic << " mC, "
              << "mem_total=" << status.mem_total_kb << " kB, "
              << "mem_avail=" << status.mem_avail_kb << " kB)\n";

    uint8_t actual = 99;
    rc = hal_set_led(0, 1, &actual);
    assert(rc == 0);
    assert(actual == 1);

    rc = hal_set_led(0, 0, &actual);
    assert(rc == 0);
    assert(actual == 0);
    std::cout << "[PASS] TestDefaultLedFallback\n";
}

// 2. 使用临时文件模拟真实开发板的 sysfs 读写路径
static void TestMockSysfsFiles() {
    const char* mock_temp_path = "/tmp/test_hal_thermal_temp";
    const char* mock_led_path = "/tmp/test_hal_led_brightness";

    // 预先写入模拟 CPU 温度 53800（53.8℃）
    FILE* fp = std::fopen(mock_temp_path, "w");
    assert(fp != nullptr);
    std::fprintf(fp, "53800\n");
    std::fclose(fp);

    hal_config_t cfg;
    cfg.thermal_sysfs_path = mock_temp_path;
    cfg.led_sysfs_path = mock_led_path;
    assert(hal_init(&cfg) == 0);

    // 验证能正确读出温度 53800
    hal_sys_status_t status;
    assert(hal_get_sys_status(&status) == 0);
    assert(status.cpu_temp_millic == 53800);

    // 验证 LED 写入的是纯文本 "1\n" 与 "0\n"
    uint8_t actual = 0;
    assert(hal_set_led(0, 5, &actual) == 0);  // 非 0 归一化为 1
    assert(actual == 1);

    char buf[16] = {0};
    fp = std::fopen(mock_led_path, "r");
    assert(fp != nullptr);
    assert(std::fgets(buf, sizeof(buf), fp) != nullptr);
    std::fclose(fp);
    assert(std::strcmp(buf, "1\n") == 0);

    assert(hal_set_led(0, 0, &actual) == 0);
    assert(actual == 0);

    std::memset(buf, 0, sizeof(buf));
    fp = std::fopen(mock_led_path, "r");
    assert(fp != nullptr);
    assert(std::fgets(buf, sizeof(buf), fp) != nullptr);
    std::fclose(fp);
    assert(std::strcmp(buf, "0\n") == 0);

    // 清理临时文件
    std::remove(mock_temp_path);
    std::remove(mock_led_path);
    std::cout << "[PASS] TestMockSysfsFiles\n";
}

// 3. 空指针参数防御测试
static void TestNullArgs() {
    assert(hal_get_sys_status(nullptr) < 0);
    assert(hal_set_led(0, 1, nullptr) == 0);
    std::cout << "[PASS] TestNullArgs\n";
}

int main() {
    TestDefaultFallbackAndMeminfo();
    TestMockSysfsFiles();
    TestNullArgs();
    hal_deinit();
    std::cout << "ALL hal_sysfs tests passed!\n";
    return 0;
}
