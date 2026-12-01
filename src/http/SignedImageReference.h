#pragma once

#include "UrlPolicy.h"
#include "../budget/BudgetLedger.h"
#include <vector>

namespace mapweaver
{
namespace detail
{
/** @brief 只校验连接自己的非秘密目标根；支持同一原点下的当前路径和按段后代，拒绝查询与不明确的路径。 */
Status ValidateSignedImageTargets(const std::vector<std::string>& roots);
Status ValidateSignedImageConnectionOrigin(const std::string& origin);                   ///< 空值使用此次连接地址；非空只能是没有路径或查询的字面原点。
std::uint64_t GetSignedImageTargetBytes(const std::vector<std::string>& roots) noexcept; ///< 仅用于已校验的有限配置副本。
class SignedImageReference;
struct ExportImageAddress
{
    std::string routingUrl; ///< 普通引用保留原地址；签名引用则仅保留无路径和查询的原点交给 PAC/日志元数据。
    std::shared_ptr<const SignedImageReference> signature;
};
/** @brief 只有已核验的 ArcGIS 导出回包可以产生此短命下载权限。不会进入连接、场景或下一次刷新。 */
class SignedImageReference final
{
public:
    SignedImageReference(const SignedImageReference&) = delete;
    SignedImageReference& operator=(const SignedImageReference&) = delete;
    ~SignedImageReference();
    const std::string& GetWireUrl() const noexcept; ///< 仅供本次 curl GET 借用，不用于代理发现或结果诊断。
    static Result<ExportImageAddress> Resolve(const std::string& connectionUrl, const ValidatedUrl& responseUrl, const std::string& href, const std::vector<std::string>& roots, BudgetLedger ledger);

private:
    SignedImageReference(AllocationLease lease, std::string wireUrl);
    AllocationLease lease;
    std::string wireUrl;
};
} // namespace detail
} // namespace mapweaver
