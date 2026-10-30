#pragma once

#include "../budget/BudgetLedger.h"
#include <mapweaver/ProxyOptions.h>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace mapweaver
{
namespace detail
{
/** @brief 一次读取的系统代理值；不修改系统设置，不把配置内容写入诊断。 */
struct SystemProxyConfig
{
    bool autoDetect = false; ///< Windows自动发现WPAD；其他平台不据此假称支持。
    std::string autoConfigUrl; ///< Windows PAC的UTF-8地址；空表示没有显式PAC。
    std::string proxy; ///< Windows按协议列表或POSIX环境快照，非最终代理端点。
    std::string bypass; ///< 常见分号/逗号分隔的例外列表。
};

/** @brief 只读当前用户Windows配置或POSIX常见代理环境；读取失败明确返回失败。 */
Result<SystemProxyConfig> ReadSystemProxyConfig();
/** @brief 纯解析手动配置及例外；需要PAC/WPAD时返回NotReady，不发起网络。 */
Result<ProxyOptions> ResolveSystemProxyConfig(const std::string& url, const SystemProxyConfig& config);
/**
 * @brief 有界、无DNS的例外匹配；无效URL或无效模式不匹配。
 * @details 支持域名及子域、*通配、可选端口、<local>、IPv4/IPv6和CIDR；不执行正则。
 * 每项最长4096字节，最多256项；IP网络匹配只比较URL中的数字地址，不解析主机名。
 */
bool IsProxyBypassed(const std::string& url, const std::vector<std::string>& bypassHosts);

/**
 * @brief 系统代理单URL解析，Windows PAC/WPAD复用异步WinHTTP，输出仅Direct或Custom。
 * @details 所有成员由所属控制线程串行调用；原生回调只发布受锁保护的完成/退休状态。
 * 结果就绪与原生退休独立：正常调用者持续Poll并保留对象至IsIdle，再释放或启动传输。
 * 自动解析失败仅可使用系统已配置的有效手动代理兜底，绝不凭错误补直连。
 * Cancel不阻塞，不静默直连；析构仅作异常收尾兜底，取消并等待真实句柄关闭，无detach。
 * WinHTTP不声明SOCKS版本或要求TLS-to-proxy时明确UnsupportedInput；当前只采用首个有序候选。
 */
class SystemProxyResolution
{
public:
    /** @brief 持有URL/配置副本及原账本租约，使用逻辑HTTP请求的同一绝对期限。 */
    static Result<std::shared_ptr<SystemProxyResolution>> Create(const std::string& url, const SystemProxyConfig& config, BudgetLedger ledger, std::chrono::steady_clock::time_point deadline);
    ~SystemProxyResolution();
    SystemProxyResolution(const SystemProxyResolution&) = delete;
    SystemProxyResolution& operator=(const SystemProxyResolution&) = delete;
    /** @brief 非阻塞推进完成、总期限及原生关闭；不运行用户回调。 */
    void Poll();
    /** @brief 请求取消并关闭真实解析句柄；继续保留对象至IsIdle。 */
    void Cancel();
    /** @return 是否已有成功值或明确失败；成功不表示原生回调已全部退休。 */
    bool IsReady() const noexcept;
    /** @return 没有原生工作/回调会继续访问本对象时为true。 */
    bool IsIdle() const noexcept;
    /** @return 拥有最终配置的副本，未就绪返回NotReady；失败不含原始配置。 */
    Result<ProxyOptions> GetResult() const;

private:
    struct Impl;
    explicit SystemProxyResolution(std::unique_ptr<Impl> implementation);
    std::unique_ptr<Impl> implementation;
};
} // namespace detail
} // namespace mapweaver
