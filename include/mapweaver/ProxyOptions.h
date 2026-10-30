#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mapweaver
{
/** @brief 直连、跟随系统或显式自定义代理；正式桌面缺省System，旧SDK缺省Direct。 */
enum class ProxyMode
{
    Direct,
    System,
    Custom
};
/** @brief HTTP代理支持HTTPS目标的CONNECT；Socks5由代理解析目标名称。 */
enum class ProxyType
{
    Http,
    Socks5
};
/**
 * @brief 拥有代理配置值；host为主机名/IP而非带路径的URL，port为显式端口。
 * @details Custom才使用端点和认证；bypassHosts为主机/IP/通配例外，空列表表示无例外。
 * username/password只用于代理，不是源站认证。核心不落盘、不输出秘密诊断；调用者
 * 负责值与副本的保存政策。更新只影响新HTTP请求，在途重试/跳转保留原配置快照。
 */
struct ProxyOptions
{
    ProxyMode mode = ProxyMode::Direct;
    ProxyType type = ProxyType::Http;
    std::string host;
    std::uint16_t port = 0;
    std::string username;
    std::string password;
    std::vector<std::string> bypassHosts;
};
} // namespace mapweaver
