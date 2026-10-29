#pragma once

#include <mapweaver/TaskOutcome.h>

namespace mapweaver
{
namespace detail
{
class RuntimeState;
struct TaskRecord;
} // namespace detail

/**
 * @brief 逻辑任务的非阻塞取消/查询句柄；丢弃句柄不会取消会话仍拥有的任务。
 * @details 可在任意调用线程释放合法引用；同一个shared_ptr变量的读写由调用者同步。
 * 任务终态与真正停止分开，取消不强杀线程，不撤销已经进入的用户回调。
 */
class TaskHandle
{
public:
    /** @return 撤销请求已接受；已决定的终态不被重写，尚未进入的通知仍可撤销。 */
    Status Cancel();
    TaskState GetState() const; ///< 一致读取工作状态，不驱动通知队列。
    /** @return 未终态为NotReady；成功取记录后仍须检查记录内的完成状态。 */
    Result<TaskOutcome> GetOutcome() const;
    /** @return 范围任务成功快照；未终态NotReady、类别错误WrongResultKind，失败保持实际原因。 */
    Result<std::shared_ptr<const BoundsSnapshot>> GetBounds() const;

private:
    friend class detail::RuntimeState;
    TaskHandle(std::shared_ptr<detail::RuntimeState> runtime, std::shared_ptr<detail::TaskRecord> record);
    std::shared_ptr<detail::RuntimeState> runtime;
    std::shared_ptr<detail::TaskRecord> record;
};
} // namespace mapweaver
