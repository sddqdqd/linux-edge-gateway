#include "common/config.hpp"
#include <fstream>
#include <cjson/cJSON.h>
#include <string>
#include <memory>

namespace gateway {

bool LoadConfigFromFile(const std::string& file_path, GatewayConfig& out_config) {
    gateway::GatewayConfig default_config;  // 默认配置
    out_config = default_config;  // 先用默认配置填充
    std::ifstream ifs(file_path);
    if (!ifs.is_open()) {
        return false;  // 打开文件失败，保留默认配置
    }
    std::string content, line;
    while (std::getline(ifs, line)) {
        content += line;
    }
    cJSON* root = cJSON_Parse(content.c_str());
    if (!root) {
        return false;  // JSON 解析失败，保留默认配置
    }
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root_ptr(root, &cJSON_Delete);  // 托管 root，防止内存泄漏

    // 1. 取出 "server" 子对象
    cJSON* server = cJSON_GetObjectItemCaseSensitive(root_ptr.get(), "server");
    if (cJSON_IsObject(server)) {
    // 取字符串：listen_ip
    cJSON* ip = cJSON_GetObjectItemCaseSensitive(server, "listen_ip");
    if (cJSON_IsString(ip) && ip->valuestring != nullptr) {
        out_config.listen_ip = ip->valuestring;
    }

    // 取整数并顺手防非法值：listen_port
    cJSON* port = cJSON_GetObjectItemCaseSensitive(server, "listen_port");
    if (cJSON_IsNumber(port) && port->valueint > 0 && port->valueint <= 65535) {
        out_config.listen_port = static_cast<uint16_t>(port->valueint);
    }

    cJSON* threads = cJSON_GetObjectItemCaseSensitive(server, "worker_threads");
    if (cJSON_IsNumber(threads) && threads->valueint > 0) {
        out_config.worker_threads = static_cast<size_t>(threads->valueint);
    }

    cJSON* heartbeat = cJSON_GetObjectItemCaseSensitive(server, "heartbeat_timeout_sec");
    if (cJSON_IsNumber(heartbeat) && heartbeat->valueint > 0) {
        out_config.heartbeat_timeout_sec = heartbeat->valueint;
    }

    cJSON* max_conn = cJSON_GetObjectItemCaseSensitive(server, "max_connections");
    if (cJSON_IsNumber(max_conn) && max_conn->valueint > 0) {
        out_config.max_connections = static_cast<size_t>(max_conn->valueint);
    }
    }

    cJSON* log = cJSON_GetObjectItemCaseSensitive(root_ptr.get(), "log");
    if (cJSON_IsObject(log)) {
    cJSON* level = cJSON_GetObjectItemCaseSensitive(log, "level");
    if (cJSON_IsString(level) && level->valuestring != nullptr) {
        out_config.log_level = level->valuestring;
    }

    cJSON* file_path = cJSON_GetObjectItemCaseSensitive(log, "file_path");
    if (cJSON_IsString(file_path) && file_path->valuestring != nullptr) {
        out_config.log_file_path = file_path->valuestring;  
    }

    cJSON* enable_console = cJSON_GetObjectItemCaseSensitive(log, "enable_console");
    if (cJSON_IsBool(enable_console)) {
        out_config.log_enable_console = cJSON_IsTrue(enable_console);
    }
    }

    cJSON* hal = cJSON_GetObjectItemCaseSensitive(root_ptr.get(), "hal");
    if (cJSON_IsObject(hal)) {
    cJSON* thermal = cJSON_GetObjectItemCaseSensitive(hal, "thermal_sysfs_path");
    if (cJSON_IsString(thermal) && thermal->valuestring != nullptr) {
        out_config.thermal_sysfs_path = thermal->valuestring;   
    }

    cJSON* led = cJSON_GetObjectItemCaseSensitive(hal, "led_sysfs_path");
    if (cJSON_IsString(led) && led->valuestring != nullptr) {
        out_config.led_sysfs_path = led->valuestring;
    }
    }
    return true;  
}


}  // namespace gateway
