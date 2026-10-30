#pragma once

#include "HttpRequest.h"

namespace mapweaver
{
namespace detail
{
class ProxyState;
/**
 * @brief 匿名GET的私有有界后端，不是公开HTTP客户端或另一套工作线程池。
 * @details Create、Start、Cancel、Close及Poll由同一控制线程串行调用。
 * C回调不抛异常；内部完成在Poll内、原生调用已返回且句柄已移除后调用，不是用户通知。
 * 完成函数不得重入Poll；内部异常交给Runtime控制域关闭收束，不跨越C栈。
 * 控制线程停止后，独立收尾拥有者才可独占销毁本对象；析构真实join剩余DNS，绝不detach。
 */
class HttpTransport
{
public:
    /** @brief 使用同一Runtime账本及固定预算创建；不加载系统CA或用户配置。 */
    static Result<std::shared_ptr<HttpTransport>> Create(BudgetLedger ledger, const BudgetLimits& limits, std::shared_ptr<ProxyState> proxyState = {});
    ~HttpTransport();
    HttpTransport(const HttpTransport&) = delete;
    HttpTransport& operator=(const HttpTransport&) = delete;
    /**
     * @brief 验证、预留并排队一次逻辑GET；成功不表示已经发出网络请求。
     * @param request 已有来源桶、明确HTTP许可、绝对总期限与显式信任包；接管所有权。
     * @param completion 非空的内部完成函数；正常收束恰好一次且只在所属控制域调用。
     * @return 成功为非零身份；失败没有接收完成函数，不产生物理传输。
     */
    Result<TransferId> Start(HttpRequest request, HttpCompletion completion);
    /** @brief 撤销身份；原生DNS仍存活时不提前退额或发布内部完成。 */
    void Cancel(TransferId transferId);
    /** @brief 停止接收并撤销所有工作；调用本身不阻塞等待join。 */
    void Close();
    /** @brief 执行原生推进、合作取消及完成；不得与其他成员并发。 */
    void Poll();
    /** @brief 所有记录及其实际DNS工作是否已退休；不表示整个Runtime已静止。 */
    bool IsIdle() const noexcept;
    /** @brief 所属控制线程退出前释放其私有OpenSSL线程状态。 */
    void EndControlThread() noexcept;

private:
    struct Impl;
    explicit HttpTransport(std::unique_ptr<Impl> implementation);
    std::unique_ptr<Impl> implementation;
};
} // namespace detail
} // namespace mapweaver
