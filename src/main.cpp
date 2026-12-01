#include <csignal>
#include <iostream>
#include <string>

#include "common/config.hpp"
#include "hal/hal_device.h"
#include "net/reactor_server.hpp"

namespace {

// 全局指针仅用于信号处理函数通知服务器优雅退出
gateway::ReactorServer* g_server = nullptr;

// 当用户在终端按 Ctrl+C (SIGINT) 或系统执行 kill (SIGTERM) 时触发
void SignalHandler(int /*signum*/) {
    // 注意：信号处理函数里不要调用 printf/std::cout/malloc 等非异步信号安全函数，
    // 只做极简的原子标志修改和 eventfd 唤醒即可。
    if (g_server != nullptr) {
        g_server->Stop();
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    std::string config_path = "config/gateway.json";
    bool run_as_daemon = false;

    // 1. 解析命令行启动参数，例如：./edge_gateway --config config/gateway.json --daemon
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--config" && i + 1 < argc) {
            config_path = argv[++i];
        } else if (arg == "--daemon") {
            run_as_daemon = true;
        }
    }

    // 2. 加载 JSON 配置文件（第 5 关未实现前会自动使用默认值）
    gateway::GatewayConfig config;
    if (!gateway::LoadConfigFromFile(config_path, config)) {
        std::cerr << "[WARN] Failed to load config from " << config_path
                  << ", falling back to defaults." << std::endl;
    }

    // 3. 守护进程模式（让程序脱离终端在后台持续运行）
    if (run_as_daemon) {
        // TODO (第 5 关)：
        // 使用 fork() + setsid() + chdir("/") + 重定向 stdin/stdout/stderr 到 /dev/null
        // 或者直接调用 Linux 标准库函数 daemon(1, 0)
        std::cout << "[INFO] Daemon mode requested (TODO)." << std::endl;
    }

    // TODO (第 5 关)：在此初始化 rxi/log.c 日志库（设置日志级别和日志输出文件）

    // 4. 初始化底层硬件抽象层（HAL）
    hal_config_t hal_cfg{};
    hal_cfg.thermal_sysfs_path = config.thermal_sysfs_path.c_str();
    hal_cfg.led_sysfs_path = config.led_sysfs_path.c_str();
    if (hal_init(&hal_cfg) != 0) {
        std::cerr << "[WARN] HAL init returned non-zero (expected on x86 host without board sysfs)."
                  << std::endl;
    }

    // 5. 创建并初始化 Reactor 网络服务器
    gateway::ReactorServer server(config);
    g_server = &server;

    // 注册退出信号处理函数；
    // 关键细节：必须忽略 SIGPIPE！否则当客户端突然断网时，服务端往该 socket write()
    // 会收到 SIGPIPE 信号导致整个网关进程直接被系统杀死。
    std::signal(SIGINT, SignalHandler);
    std::signal(SIGTERM, SignalHandler);
    std::signal(SIGPIPE, SIG_IGN);

    if (!server.Init()) {
        std::cerr << "[ERROR] Failed to initialize ReactorServer." << std::endl;
        hal_deinit();
        return 1;
    }

    std::cout << "[INFO] Edge Gateway starting on " << config.listen_ip << ":"
              << config.listen_port << std::endl;

    // 6. 进入主事件循环（会一直运行直到收到退出信号）
    server.Run();

    // 7. 清理资源并优雅退出
    g_server = nullptr;
    hal_deinit();
    std::cout << "[INFO] Edge Gateway exited cleanly." << std::endl;
    return 0;
}
