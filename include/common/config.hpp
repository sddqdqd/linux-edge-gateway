#pragma once

#include <cstdint>
#include <string>

namespace gateway {

/**
 * @brief 网关全局运行配置结构体
 *
 * 结构体里的 "= xxx" 是 C++11 的“类内成员默认值”：
 * 即使配置文件不存在或解析失败，这些字段也有安全可用的默认参数。
 */
struct GatewayConfig {
    // ================= 服务端网络与并发参数 =================
    std::string listen_ip = "0.0.0.0";      // 监听 IP，"0.0.0.0" 表示监听本机所有网卡
    uint16_t listen_port = 9000;            // 监听 TCP 端口号
    size_t worker_threads = 4;              // 业务线程池里的工作线程数量
    int heartbeat_timeout_sec = 30;         // 客户端超过多少秒没发消息就判定掉线并踢掉
    size_t max_connections = 128;           // 允许同时在线的最大客户端连接数

    // ================= 日志参数 =================
    std::string log_level = "INFO";
    std::string log_file_path = "./logs/gateway.log";
    bool log_enable_console = true;

    // ================= 底层硬件节点路径（V1 阶段） =================
    // 在 i.MX6ULL 开发板上，读写这些 Linux sysfs 虚拟文件就能读取 CPU 温度和控制 LED
    std::string thermal_sysfs_path = "/sys/class/thermal/thermal_zone0/temp";
    std::string led_sysfs_path = "/sys/class/leds/red/brightness";
};

/**
 * @brief 从 JSON 配置文件加载参数到 out_config
 *
 * @param file_path  配置文件路径（例如 "config/gateway.json"）
 * @param out_config 输出参数（引用传递，函数内部直接修改调用方的结构体）
 * @return true  解析成功
 * @return false 打开文件或 JSON 格式有误（此时保留默认值）
 */
bool LoadConfigFromFile(const std::string& file_path, GatewayConfig& out_config);

}  // namespace gateway
