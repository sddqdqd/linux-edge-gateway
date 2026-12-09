#include <csignal>
#include <iostream>
#include <string>
#include <cstdio>
#include <unistd.h>

extern "C" {
#include "log/log.h"
}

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

static std::mutex g_log_mutex;
void LogLockCallback(bool lock, void* /*udata*/) {
if (lock) g_log_mutex.lock();
else      g_log_mutex.unlock();
}

int ParseLogLevel(const std::string& log_level) {
        if (log_level == "TRACE") return LOG_TRACE;
        if (log_level == "DEBUG") return LOG_DEBUG;
        if (log_level == "INFO") return LOG_INFO;
        if (log_level == "WARN") return LOG_WARN;
        if (log_level == "ERROR") return LOG_ERROR;
        if (log_level == "FATAL") return LOG_FATAL;
        return LOG_INFO; // 默认 INFO
}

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
    // 参数1 nochdir=1：保持当前工作目录不变（这样相对路径 ./logs/gateway.log 还能正常找到！）
    // 参数2 noclose=0：把 stdin/stdout/stderr 重定向到 /dev/null
    if (::daemon(1, 0) != 0) {
        std::cerr << "[ERROR] Failed to enter daemon mode." << std::endl;
        return 1;
        }
    }

    // TODO (第 5 关)：在此初始化 rxi/log.c 日志库（设置日志级别和日志输出文件）
    int log_level = ParseLogLevel(config.log_level);
    log_set_level(log_level);
    // 如果配置里关闭了控制台，或者处于守护进程模式，就静默控制台输出
    log_set_quiet(!config.log_enable_console || run_as_daemon);

    FILE* log_fp = std::fopen(config.log_file_path.c_str(), "a");
    if (log_fp != nullptr) {
    log_add_fp(log_fp, log_level);
    }

    log_set_lock(LogLockCallback, nullptr);

    // 4. 初始化底层硬件抽象层（HAL）
    hal_config_t hal_cfg{};
    hal_cfg.thermal_sysfs_path = config.thermal_sysfs_path.c_str();
    hal_cfg.led_sysfs_path = config.led_sysfs_path.c_str();
    if (hal_init(&hal_cfg) != 0) {
    log_warn("HAL init returned non-zero (expected on x86 host without board sysfs).");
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
        log_error("Failed to initialize ReactorServer.");
        hal_deinit();
        if (log_fp) std::fclose(log_fp);
        return 1;
    }

    log_info("Edge Gateway starting on %s:%d", config.listen_ip.c_str(), config.listen_port);
    
    // 6. 进入主事件循环（会一直运行直到收到退出信号）
    server.Run();

    // 7. 清理资源并优雅退出
    g_server = nullptr;
    hal_deinit();
    log_info("Edge Gateway exited cleanly.");

    if (log_fp) std::fclose(log_fp);

    return 0;
}
