#include "common/config.hpp"

namespace gateway {

bool LoadConfigFromFile(const std::string& file_path, GatewayConfig& out_config) {
    (void)file_path;
    (void)out_config;
    // TODO (第 5 关：集成 cJSON 解析 config/gateway.json)：
    // 第 1 步：用 std::ifstream 把整个 file_path 文件内容读到一个 std::string 里；
    // 第 2 步：调用 cJSON_Parse(content.c_str()) 得到 cJSON* root；
    //          （小技巧：可以用 std::unique_ptr<cJSON, decltype(&cJSON_Delete)> 托管 root，
    //           这样不管中间哪里 return，离开函数都会自动调用 cJSON_Delete 防止内存泄漏！）
    // 第 3 步：逐层取出 "server"、"log"、"hal" 子节点里的字段，判断类型正确后写入 out_config；
    // 第 4 步：全部成功返回 true，失败返回 false。
    return false;
}

}  // namespace gateway
