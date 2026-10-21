#pragma once

#include <cstdint>
#include <memory>

namespace mapweaver
{
namespace detail
{
class RuntimeState;
struct CloseRecord;
} // namespace detail

/**
 * @brief 一致的只读关闭观察值；工作、用户访问/捕获清理与线程退出分开。
 * @details 只有相应范围真正收束时才静止；超时和队列空不使本值自动成功。
 * 外部只读结果或安全失效票据不阻止范围静止，也不代表模块可以热卸载。
 */
class CloseState
{
public:
    bool IsCloseRequested() const noexcept; ///< 是否已撤销新入场资格。
    bool IsUserAccessClosed() const noexcept; ///< 是否已无用户进入、投递访问或捕获清理。
    bool IsQuiescent() const noexcept; ///< 本范围工作/清理及其拥有线程是否真实收束。
    bool AreOwnedThreadsStopped() const noexcept; ///< Runtime须实际join；不拥有线程的范围无需等待其他会话。

private:
    friend class detail::RuntimeState;
    bool closeRequested = false;
    bool ownedThreadsStopped = false;
    std::uint64_t numUserAccesses = 0;
    std::uint64_t numPendingWork = 0;
    std::uint64_t numPendingCleanup = 0;
};

/** @brief 独立于原通知绑定/门面的关闭观察句柄；查询不泵事件、不调用用户代码、不等待后台。 */
class CloseHandle
{
public:
    /** @return 一致的关闭快照；多线程可并发查询各自合法持有的引用。 */
    CloseState GetState() const;

private:
    friend class detail::RuntimeState;
    explicit CloseHandle(std::shared_ptr<detail::CloseRecord> record);
    std::shared_ptr<detail::CloseRecord> record;
};
} // namespace mapweaver
