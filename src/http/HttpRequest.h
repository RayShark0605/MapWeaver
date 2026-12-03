#pragma once

#include <mapweaver/BudgetLimits.h>
#include <mapweaver/ResourceLocations.h>
#include <mapweaver/ConnectionAuthentication.h>
#include "../budget/BudgetLedger.h"
#include <chrono>
#include <functional>
#include <memory>
#include <vector>

namespace mapweaver
{
namespace detail
{
struct StopRecord;
class SignedImageReference;

// 显式目录中的有界信任包；产品安装携带固定Mozilla资源，调用者可明确提供独立信任包。
// 清单摘要校验内容完整性，不是签名或系统信任发现；不加载用户配置/补链/吊销资源。
class HttpTrustStore
{
public:
    static Result<std::shared_ptr<const HttpTrustStore>> Open(const ResourceLocations& locations, BudgetLedger ledger);
    const std::string& GetPem() const noexcept;

private:
    HttpTrustStore(AllocationLease lease, std::string pem);
    AllocationLease lease;
    std::string pem;
};

// 仅后台执行域创建/增长；发布为const后不修改，最后引用继续持有原账本。
class HttpBody
{
public:
    HttpBody(BudgetLedger ledger, AllocationLease recordLease, bool sensitive = false);
    ~HttpBody();
    Status Append(const unsigned char* bytes, std::size_t numBytes, std::uint64_t limit, bool* exceededBodyLimit = nullptr);
    const unsigned char* GetData() const noexcept;
    std::size_t GetNumBytes() const noexcept;

private:
    BudgetLedger ledger;
    AllocationLease recordLease;
    AllocationLease storageLease;
    std::unique_ptr<unsigned char[]> storage;
    bool sensitive;
    std::size_t numBytes = 0;
    std::size_t capacity = 0;
};

/** @brief 一次明确签发/换码操作的私有表单。不会进入 URL、结果或诊断，最后引用释放时清零。 */
struct SensitiveHttpForm
{
    AllocationLease lease;
    std::string encoded;
    ~SensitiveHttpForm();
};
struct HttpRequest
{
    AllocationLease constructionLease; // 上层请求构造的独立寿命/峰值，不借传输对象的未来预留。
    std::string url;
    bool allowHttp = false; // 仅控制本次初始地址；已开始的HTTP(S)跳转可正常切换协议。
    std::uint64_t sourceId = 0; // 本Runtime已分配的来源桶，不由Host或响应头创建其他桶。
    std::shared_ptr<const HttpTrustStore> trustStore;
    std::shared_ptr<StopRecord> stop;
    std::chrono::steady_clock::time_point deadline;
    std::uint64_t numBodyBytes = 0; // 元数据/图像各自上限与解HTTP正文上限取较小值。
    bool allowTransportRetry = true; // 动态导出会产生新的图像引用，不能由通用传输层重放。
    bool collectWmsDimensionWarnings = false; // 只对有维度的 WMS 地图抓取规范规定的两类 Warning。
    std::shared_ptr<ConnectionAuthentication> authentication;
    ServiceRequestRole role = ServiceRequestRole::Catalog;
    std::shared_ptr<const SensitiveHttpForm> form; ///< 非空固定 POST form，不重试，不跟随任何 3xx。
    std::shared_ptr<ConnectionAuthentication> issueParent; ///< 仅用于阻止已撤销或过期父身份的交换，不产生任何资源认证头。
    bool usesOAuthRefreshGrant = false; ///< 刷新授权不是过期 access token；仍监视原身份撤销，不将资源凭据作为发行请求头。
    std::shared_ptr<const SignedImageReference> signedImage; ///< 仅 ArcGIS 导出回包可创建；url 只保存公开原点，凭证不交给代理解析或重定向。
    bool sensitiveResponseBody = false; ///< ArcGIS 动态导出元数据或发行响应可能含短命权限，正文扩容/销毁时清除原字节。
};

struct HttpResponse
{
    AllocationLease metadataLease; // 最终地址等元数据随响应保留，不在传输退休时提前退额。
    long statusCode = 0;
    bool resourceIdentitySent = false; ///< 最后一跳是否确实发送了资源身份；不记录凭据值，也不代表服务已授权。
    std::shared_ptr<const HttpBody> body;
    std::string contentType;
    std::string effectiveUrl; // 仅内部能力相对引用基址，不进入公开诊断。
    bool noStore = false;
    std::vector<std::string> wmsDimensionWarnings;
    std::uint32_t numAttempts = 0;
    std::uint32_t numRedirects = 0;
};
using TransferId = std::uint64_t;
/** @brief 一次 HTTP 传输的内部结果；只有该响应自身超过配置字节上限时才设置标记。共享账本或原生分配失败不设置。 */
struct HttpTransferResult final : Result<HttpResponse>
{
    HttpTransferResult(Result<HttpResponse> response, const bool exceededBodyLimit) : Result<HttpResponse>(std::move(response)), exceededBodyLimit(exceededBodyLimit)
    {
    }
    bool exceededBodyLimit;
};
using HttpCompletion = std::function<void(HttpTransferResult)>;
} // namespace detail
} // namespace mapweaver
