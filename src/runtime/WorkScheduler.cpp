#include "WorkScheduler.h"

#include <algorithm>
#include <limits>

namespace mapweaver
{
namespace detail
{
Status ValidateBudgetLimits(const BudgetLimits& limits)
{
    const auto invalid = []
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, std::string());
    };
    if (limits.numTotalBytes == 0 || limits.numCacheTargetBytes > limits.numTotalBytes || limits.numSessions == 0 || limits.numBindings == 0 || limits.numTasks == 0 || limits.numSessionTasks == 0 || limits.numSessionTasks > limits.numTasks || limits.numWorkNodes == 0 || limits.numSessionWorkNodes == 0 || limits.numSessionWorkNodes > limits.numWorkNodes || limits.numTransfers == 0 || limits.numSourceTransfers == 0 || limits.numSourceTransfers > limits.numTransfers || limits.numCpuSlots == 0 || limits.numStorageSlots == 0)
    {
        return invalid();
    }
    if (limits.numEncodedBodyBytes == 0 || limits.numDecodedBodyBytes == 0 || limits.numMetadataBytes == 0 || limits.numMetadataBytes > limits.numDecodedBodyBytes || limits.numImageBodyBytes == 0 || limits.numImageBodyBytes > limits.numDecodedBodyBytes || limits.numImageSidePixels == 0 || limits.numImagePixels == 0 || limits.numIccBytes == 0 || limits.numTraversalNodes == 0 || limits.numTraversalDepth == 0 || limits.numPlanUnits == 0 || limits.numNotificationTickets == 0 || limits.numDiskPayloadBytes == 0 || limits.numDiskPayloadBytes > limits.numDiskTotalBytes || limits.numDiskRecords == 0 || limits.numSessionWorkPerRound == 0 || limits.numConsecutiveInteractive == 0 || limits.numAutomaticRetries > 1)
    {
        return invalid();
    }
    const auto numMaxMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::duration::max() / 4).count();
    for (const auto duration : {limits.queueTimeout, limits.connectTimeout, limits.transferTimeout, limits.cpuTimeout, limits.viewDeadline, limits.identifyDeadline, limits.metadataDeadline, limits.retryWait})
    {
        if (duration.count() <= 0 || duration.count() > numMaxMilliseconds)
        {
            return invalid();
        }
    }
    if (limits.retryJitter.count() < 0 || limits.retryJitter.count() > 500 || limits.retryWait > std::chrono::seconds(30))
    {
        return invalid();
    }
    if (limits.diskCacheEnabled)
    {
        return Status::Error(StatusCode::UnsupportedInput, OperationStage::Validation, std::string());
    }
    return Status::Ok();
}

WorkScheduler::WorkScheduler(const BudgetLimits& limits)
    : limits(limits)
{
    nodes.reserve(limits.numWorkNodes);
    turns.reserve(limits.numSessions);
}

Status WorkScheduler::Enqueue(const std::uint64_t sessionId, const std::uint64_t workId, const WorkPriority priority, const WorkDomain domain)
{
    if (sessionId == 0 || workId == 0 || std::any_of(nodes.begin(), nodes.end(), [workId](const WorkNode& node)
                                                     {
                                                         return node.workId == workId;
                                                     }))
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Admission, std::string());
    }
    const auto numSessionNodes = std::count_if(nodes.begin(), nodes.end(), [sessionId](const WorkNode& node)
                                               {
                                                   return node.sessionId == sessionId;
                                               });
    if (nodes.size() >= limits.numWorkNodes || static_cast<std::uint64_t>(numSessionNodes) >= limits.numSessionWorkNodes)
    {
        return Status::Error(StatusCode::QueueFull, OperationStage::Admission, std::string());
    }
    const auto turn = std::find_if(turns.begin(), turns.end(), [sessionId](const SessionTurn& value)
                             {
                                 return value.sessionId == sessionId;
                             });
    if (turn == turns.end())
    {
        if (turns.size() >= limits.numSessions)
        {
            return Status::Error(StatusCode::QueueFull, OperationStage::Admission, std::string());
        }
        turns.push_back(SessionTurn{sessionId, 0});
    }
    nodes.push_back(WorkNode{sessionId, workId, priority, domain, false});
    return Status::Ok();
}

Result<WorkNode> WorkScheduler::TakeNext(const WorkDomain domain)
{
    std::uint64_t selectedSessionId = 0;
    std::uint64_t firstSessionId = 0;
    bool canContinueRound = false;
    for (const auto& node : nodes)
    {
        if (node.isRunning || node.domain != domain)
        {
            continue;
        }
        if (firstSessionId == 0 || node.sessionId < firstSessionId)
        {
            firstSessionId = node.sessionId;
        }
        if (node.sessionId > lastSessionId && (selectedSessionId == 0 || node.sessionId < selectedSessionId))
        {
            selectedSessionId = node.sessionId;
        }
        if (node.sessionId == lastSessionId)
        {
            canContinueRound = true;
        }
    }
    if (firstSessionId == 0)
    {
        return Result<WorkNode>::Failure(Status::Error(StatusCode::NotReady, OperationStage::Admission, std::string()));
    }
    if (canContinueRound && numCurrentRound < limits.numSessionWorkPerRound)
    {
        selectedSessionId = lastSessionId;
    }
    else if (selectedSessionId == 0)
    {
        selectedSessionId = firstSessionId;
    }
    const auto turn = std::find_if(turns.begin(), turns.end(), [selectedSessionId](const SessionTurn& value)
                             {
                                 return value.sessionId == selectedSessionId;
                             });
    WorkNode* oldest = nullptr;
    WorkNode* selected = nullptr;
    for (auto& node : nodes)
    {
        if (node.isRunning || node.domain != domain || node.sessionId != selectedSessionId)
        {
            continue;
        }
        if (!oldest || node.workId < oldest->workId)
        {
            oldest = &node;
        }
        if (!selected || node.priority < selected->priority || (node.priority == selected->priority && node.workId < selected->workId))
        {
            selected = &node;
        }
    }
    if (turn->numInteractive >= limits.numConsecutiveInteractive)
    {
        selected = oldest;
        turn->numInteractive = 0;
    }
    else if (selected->priority == WorkPriority::Interactive)
    {
        turn->numInteractive++;
    }
    else
    {
        turn->numInteractive = 0;
    }
    // 即使只有一个可执行会话，每轮也重新计数，避免长期单会话累加回绕。
    numCurrentRound = selectedSessionId == lastSessionId && numCurrentRound < limits.numSessionWorkPerRound ? numCurrentRound + 1 : 1;
    lastSessionId = selectedSessionId;
    selected->isRunning = true;
    return Result<WorkNode>::Success(*selected);
}

Status WorkScheduler::Requeue(const std::uint64_t workId, const WorkDomain domain)
{
    const auto node = std::find_if(nodes.begin(), nodes.end(), [workId](const WorkNode& value)
    {
        return value.workId == workId;
    });
    if (node == nodes.end() || !node->isRunning)
    {
        return Status::Error(StatusCode::InternalError, OperationStage::Processing, std::string());
    }
    node->domain = domain;
    node->isRunning = false;
    return Status::Ok();
}

void WorkScheduler::BeginCleanup(const std::uint64_t workId)
{
    const auto node = std::find_if(nodes.begin(), nodes.end(), [workId](const WorkNode& value)
                                   {
                                       return value.workId == workId;
                                   });
    if (node != nodes.end())
    {
        node->isRunning = true;
    }
}

void WorkScheduler::Complete(const std::uint64_t workId)
{
    const auto node = std::find_if(nodes.begin(), nodes.end(), [workId](const WorkNode& value)
                                   {
                                       return value.workId == workId;
                                   });
    if (node == nodes.end())
    {
        return;
    }
    const auto sessionId = node->sessionId;
    nodes.erase(node);
    if (std::none_of(nodes.begin(), nodes.end(), [sessionId](const WorkNode& value)
                     {
                         return value.sessionId == sessionId;
                     }))
    {
        turns.erase(std::remove_if(turns.begin(), turns.end(), [sessionId](const SessionTurn& value)
                                   {
                                       return value.sessionId == sessionId;
                                   }),
                    turns.end());
    }
}

std::chrono::steady_clock::time_point EarlierDeadline(const std::chrono::steady_clock::time_point originalStart, const std::chrono::milliseconds totalDuration, const std::chrono::steady_clock::time_point stageStart, const std::chrono::milliseconds stageDuration)
{
    return std::min(originalStart + totalDuration, stageStart + stageDuration);
}
} // namespace detail
} // namespace mapweaver
