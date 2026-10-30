#include "ProxyState.h"
#include "UrlPolicy.h"

namespace mapweaver
{
namespace detail
{
namespace
{
Status InvalidProxy()
{
    return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "Proxy configuration is incomplete, invalid or exceeds its bounded input limits");
}
std::uint64_t TextBytes(const ProxyOptions& options)
{
    std::uint64_t bytes = options.host.size() + options.username.size() + options.password.size();
    for (const auto& bypass : options.bypassHosts)
    {
        bytes += bypass.size();
    }
    return bytes;
}
} // namespace
Status ValidateProxyOptions(const ProxyOptions& options)
{
    if ((options.mode != ProxyMode::Direct && options.mode != ProxyMode::System && options.mode != ProxyMode::Custom) || (options.type != ProxyType::Http && options.type != ProxyType::Socks5)
        || options.host.size() > 4096 || options.username.size() > 16384 || options.password.size() > 16384 || options.bypassHosts.size() > 256)
    {
        return InvalidProxy();
    }
    std::uint64_t total = options.host.size() + options.username.size() + options.password.size();
    for (const auto& bypass : options.bypassHosts)
    {
        if (bypass.size() > 4096 || bypass.find_first_of("\r\n\0", 0, 3) != std::string::npos)
        {
            return InvalidProxy();
        }
        total += bypass.size();
        if (total > 65536)
        {
            return InvalidProxy();
        }
    }
    if (total > 65536 || options.host.find_first_of("/\\?#@ \t\r\n\0", 0, 11) != std::string::npos || options.username.find('\0') != std::string::npos || options.password.find('\0') != std::string::npos)
    {
        return InvalidProxy();
    }
    if (options.mode == ProxyMode::Custom)
    {
        if (options.host.empty() || !options.port)
        {
            return InvalidProxy();
        }
        const auto host = options.host.find(':') != std::string::npos && options.host.front() != '[' ? "[" + options.host + "]" : options.host;
        if (!ValidateUrl("http://" + host + ":" + std::to_string(options.port) + "/", true).IsSuccess())
        {
            return InvalidProxy();
        }
    }
    return Status::Ok();
}
Result<std::shared_ptr<const ProxyConfiguration>> ProxyConfiguration::Create(const ProxyOptions& options, BudgetLedger ledger)
{
    using Output = Result<std::shared_ptr<const ProxyConfiguration>>;
    const auto valid = ValidateProxyOptions(options);
    if (!valid.IsSuccess())
    {
        return Output::Failure(valid);
    }
    if (options.mode == ProxyMode::Direct && options.type == ProxyType::Http && options.host.empty() && !options.port && options.username.empty() && options.password.empty() && options.bypassHosts.empty())
    {
        return Output::Success(nullptr); // 保留旧SDK默认直连的零额外配置分配。
    }
    const auto reserved = ledger.TryReserve(1024 + TextBytes(options) * 4 + options.bypassHosts.size() * 128);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto configuration = std::make_shared<ProxyConfiguration>();
    configuration->lease = *reserved.GetValue();
    configuration->options = options;
    return Output::Success(configuration);
}
} // namespace detail
} // namespace mapweaver
