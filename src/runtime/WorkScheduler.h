#pragma once

#include <mapweaver/BudgetLimits.h>
#include <mapweaver/Result.h>
#include <vector>

namespace mapweaver
{
namespace detail
{
enum class WorkPriority
{
    Interactive,
    CurrentView,
    Background
};
enum class WorkDomain
{
    Control,
    Cpu
};

struct WorkNode
{
    std::uint64_t sessionId = 0;
    std::uint64_t workId = 0;
    WorkPriority priority = WorkPriority::CurrentView;
    WorkDomain domain = WorkDomain::Cpu;
    bool isRunning = false;
};

// 由Runtime统一控制锁拥有；排队和执行节点均占额度，Complete后才退还。
class WorkScheduler
{
public:
    explicit WorkScheduler(const BudgetLimits& limits);
    Status Enqueue(std::uint64_t sessionId, std::uint64_t workId, WorkPriority priority, WorkDomain domain);
    Result<WorkNode> TakeNext(WorkDomain domain);
    Status Requeue(std::uint64_t workId, WorkDomain domain); // 同一节点转阶段，不释放配额或分配新身份。
    void BeginCleanup(std::uint64_t workId);
    void Complete(std::uint64_t workId);

private:
    struct SessionTurn
    {
        std::uint64_t sessionId = 0;
        std::uint32_t numInteractive = 0;
    };
    BudgetLimits limits;
    std::vector<WorkNode> nodes;
    std::vector<SessionTurn> turns;
    std::uint64_t lastSessionId = 0;
    std::uint32_t numCurrentRound = 0;
};

// 只接收受验证且可表示的时长；重试沿用originalStart，不重置逻辑总期限。
std::chrono::steady_clock::time_point EarlierDeadline(std::chrono::steady_clock::time_point originalStart, std::chrono::milliseconds totalDuration, std::chrono::steady_clock::time_point stageStart, std::chrono::milliseconds stageDuration);
Status ValidateBudgetLimits(const BudgetLimits& limits);
} // namespace detail
} // namespace mapweaver
