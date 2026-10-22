#pragma once

#include <mapweaver/BudgetLimits.h>
#include <mapweaver/ResourceLocations.h>
#include "../budget/BudgetLedger.h"
#include <chrono>
#include <functional>
#include <memory>

namespace mapweaver
{
namespace detail
{
struct StopRecord;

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
    HttpBody(BudgetLedger ledger, AllocationLease recordLease);
    Status Append(const unsigned char* bytes, std::size_t numBytes, std::uint64_t limit);
    const unsigned char* GetData() const noexcept;
    std::size_t GetNumBytes() const noexcept;

private:
    BudgetLedger ledger;
    AllocationLease recordLease;
    AllocationLease storageLease;
    std::unique_ptr<unsigned char[]> storage;
    std::size_t numBytes = 0;
    std::size_t capacity = 0;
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
};

struct HttpResponse
{
    AllocationLease metadataLease; // 最终地址等元数据随响应保留，不在传输退休时提前退额。
    long statusCode = 0;
    std::shared_ptr<const HttpBody> body;
    std::string contentType;
    std::string effectiveUrl; // 仅内部能力相对引用基址，不进入公开诊断。
    bool noStore = false;
    std::uint32_t numAttempts = 0;
    std::uint32_t numRedirects = 0;
};
using TransferId = std::uint64_t;
using HttpCompletion = std::function<void(Result<HttpResponse>)>;
} // namespace detail
} // namespace mapweaver
