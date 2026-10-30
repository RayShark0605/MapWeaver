#pragma once

#include <mapweaver/ProxyOptions.h>
#include "../budget/BudgetLedger.h"
#include <atomic>

namespace mapweaver
{
namespace detail
{
/** @brief 有界验证代理值，不查询系统、不联网、不包含输入原文诊断。 */
Status ValidateProxyOptions(const ProxyOptions& options);
/** @brief 在途HTTP请求共享的不可变代理值和所属Runtime预算租约。 */
struct ProxyConfiguration
{
    AllocationLease lease;
    ProxyOptions options;
    static Result<std::shared_ptr<const ProxyConfiguration>> Create(const ProxyOptions& options, BudgetLedger ledger);
};
/** @brief 独立代理配置槽；发布/读取原子shared_ptr，不依赖GUI或传输线程互相回调。 */
class ProxyState
{
public:
    std::shared_ptr<const ProxyConfiguration> Read() const
    {
        return std::atomic_load(&configuration);
    }
    void Publish(std::shared_ptr<const ProxyConfiguration> next)
    {
        std::atomic_store(&configuration, std::move(next));
    }

private:
    std::shared_ptr<const ProxyConfiguration> configuration;
};
} // namespace detail
} // namespace mapweaver
