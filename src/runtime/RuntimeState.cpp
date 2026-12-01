#include "RuntimeState.h"
#include "LayerSourceRecord.h"
#include "SceneExecution.h"
#include "../crs/CrsResolver.h"
#include "../http/NativeMemory.h"
#include "../http/HttpTransport.h"
#include "../http/ConnectionAuth.h"
#include "../http/ProxyState.h"
#include "../arcgis/OAuthRefreshMaterial.h"

#include <algorithm>
#include <limits>
#include <list>
#include <system_error>
#include <utility>

namespace mapweaver
{
namespace detail
{
namespace
{
Status Failure(const StatusCode code, const OperationStage stage = OperationStage::Admission)
{
    return Status::Error(code, stage, std::string());
}

std::shared_ptr<CountLease> TryAcquire(const std::shared_ptr<CounterPool>& pool)
{
    auto used = pool->used.load();
    while (used < pool->limit)
    {
        if (pool->used.compare_exchange_weak(used, used + 1))
        {
            try
            {
                return std::make_shared<CountLease>(pool);
            }
            catch (...)
            {
                pool->used.fetch_sub(1);
                throw;
            }
        }
    }
    return {};
}

// 记录与共享控制块的保守预留。兑现后共享同一租约，不假报为分配器/RSS实测。
constexpr std::uint64_t numSharedOverheadBytes = 256;
constexpr std::uint64_t numSessionBytes = sizeof(SessionRecord) + sizeof(MapSession) + sizeof(CloseRecord) + sizeof(CloseHandle) + 4 * numSharedOverheadBytes;
constexpr std::uint64_t numBindingBytes = sizeof(BindingRecord) + sizeof(NotificationBinding) + sizeof(HandlerBundle) + sizeof(CloseRecord) + sizeof(CloseHandle) + 6 * numSharedOverheadBytes;
constexpr std::uint64_t numTaskBytes = sizeof(TaskRecord) + sizeof(TaskHandle) + sizeof(EventRecord) + sizeof(StopRecord) + sizeof(PublicationGate) + 6 * numSharedOverheadBytes;
constexpr std::uint64_t numTicketBytes = sizeof(TicketState) + sizeof(NotificationTicket) + 3 * numSharedOverheadBytes;
} // namespace

// 进程内拥有者先于每个Runtime建立，最后在进程正常退出时收束自身线程。
// Runtime门面、CPU/控制线程都不join；这里只join已实际返回的线程，无detach或门面引用环。
class RuntimeReaper
{
public:
    static RuntimeReaper& Instance()
    {
        static RuntimeReaper owner;
        return owner;
    }
    void Add(const std::shared_ptr<RuntimeState>& runtime)
    {
        const std::lock_guard<std::mutex> lock(mutex);
        runtimes.push_back(runtime);
        changed.notify_all();
    }
    void Wake()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        changed.notify_all();
    }
    ~RuntimeReaper()
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            changed.notify_all();
        }
        thread.join();
    }

private:
    RuntimeReaper()
        : thread([this]
                 {
                     Run();
                 })
    {
    }
    void Run()
    {
        std::unique_lock<std::mutex> lock(mutex);
        for (;;)
        {
            if (stopping)
            {
                for (const auto& runtime : runtimes)
                {
                    runtime->Close();
                }
            }
            const auto ready = std::find_if(runtimes.begin(), runtimes.end(), [](const std::shared_ptr<RuntimeState>& runtime)
                                            {
                                                return runtime->IsReadyToJoin();
                                            });
            if (ready != runtimes.end())
            {
                auto runtime = std::move(*ready);
                runtimes.erase(ready);
                lock.unlock();
                runtime->JoinOwnedThreads();
                runtime.reset();
                lock.lock();
                continue;
            }
            if (stopping && runtimes.empty())
            {
                break;
            }
            changed.wait(lock);
        }
    }

    std::mutex mutex;
    std::condition_variable changed;
    std::list<std::shared_ptr<RuntimeState>> runtimes;
    bool stopping = false;
    std::thread thread;
};

bool WorkContext::IsStopRequested() const noexcept
{
    return stop->reason.load() != StatusCode::Ok || std::chrono::steady_clock::now() >= deadline;
}
Status WorkContext::GetStopStatus() const
{
    const auto reason = stop->reason.load();
    if (reason != StatusCode::Ok)
    {
        return Failure(reason, OperationStage::Processing);
    }
    return std::chrono::steady_clock::now() >= deadline ? Failure(StatusCode::DeadlineExceeded, OperationStage::Processing) : Status::Ok();
}
WorkResult WorkResult::Failure(const TaskOutcomeKind kind, Status status)
{
    WorkResult result;
    result.kind = kind;
    result.completionStatus = status.IsSuccess() ? detail::Failure(StatusCode::InternalError, OperationStage::Processing) : std::move(status);
    return result;
}

RuntimeState::RuntimeState(const RuntimeOptions& options, BudgetLedger ledger, AllocationLease lease)
    : options(options), ledger(std::move(ledger)), lease(std::move(lease)), scheduler(options.budgetLimits), sessionQuota(std::make_shared<CounterPool>(options.budgetLimits.numSessions)), bindingQuota(std::make_shared<CounterPool>(options.budgetLimits.numBindings)), ticketQuota(std::make_shared<CounterPool>(options.budgetLimits.numNotificationTickets))
{
    sessions.reserve(options.budgetLimits.numSessions);
    bindings.reserve(options.budgetLimits.numBindings);
    tasks.reserve(options.budgetLimits.numTasks);
    threads.reserve(static_cast<std::size_t>(options.budgetLimits.numCpuSlots) + 1);
    close = MakeCloseHandle(this->lease, closeRecord);
    proxyState = std::make_shared<ProxyState>();
}

Result<std::shared_ptr<RuntimeState>> RuntimeState::Create(const RuntimeOptions& options)
{
    if (options.coordinateOperationPolicy != CoordinateOperationPolicy::Strict && options.coordinateOperationPolicy != CoordinateOperationPolicy::BestAvailable)
    {
        return Result<std::shared_ptr<RuntimeState>>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "Coordinate operation policy is not recognized"));
    }
    EnsureNativeLifetimeOwner(); // 必须先于RuntimeReaper登记，正常退出先收束运行时再清理原生公共状态。
    const auto valid = ValidateBudgetLimits(options.budgetLimits);
    if (!valid.IsSuccess())
    {
        return Result<std::shared_ptr<RuntimeState>>::Failure(valid);
    }
    const auto validProxy = ValidateProxyOptions(options.proxyOptions);
    if (!validProxy.IsSuccess())
    {
        return Result<std::shared_ptr<RuntimeState>>::Failure(validProxy);
    }
    // 容量先预留，再创建对应容器。线程控制的预留不宣称覆盖OS虚拟栈或任意宿主捕获。
    const auto& limits = options.budgetLimits;
    const std::uint64_t numBaseBytes = sizeof(RuntimeState) + 4096 + static_cast<std::uint64_t>(options.resourceLocations.resourceDirectory.size()) + static_cast<std::uint64_t>(limits.numSessions) * 64 + static_cast<std::uint64_t>(limits.numBindings) * 32 + static_cast<std::uint64_t>(limits.numTasks) * 32 + static_cast<std::uint64_t>(limits.numWorkNodes) * sizeof(WorkNode) + (static_cast<std::uint64_t>(limits.numCpuSlots) + 1) * 65536;
    BudgetLedger ledger(limits.numTotalBytes);
    const auto reserved = ledger.TryReserve(numBaseBytes);
    if (!reserved.IsSuccess())
    {
        return Result<std::shared_ptr<RuntimeState>>::Failure(reserved.GetStatus());
    }
    auto runtime = std::shared_ptr<RuntimeState>(new RuntimeState(options, std::move(ledger), *reserved.GetValue()));
    const auto proxyConfiguration = ProxyConfiguration::Create(options.proxyOptions, runtime->ledger);
    if (!proxyConfiguration.IsSuccess())
    {
        return Result<std::shared_ptr<RuntimeState>>::Failure(proxyConfiguration.GetStatus());
    }
    runtime->proxyState->Publish(*proxyConfiguration.GetValue());
    RuntimeReaper::Instance().Add(runtime);
    try
    {
        runtime->StartThreads();
    }
    catch (const std::system_error&)
    {
        return Result<std::shared_ptr<RuntimeState>>::Failure(Failure(StatusCode::InternalError));
    }
    catch (...)
    {
        runtime->Close();
        throw;
    }
    return Result<std::shared_ptr<RuntimeState>>::Success(std::move(runtime));
}

Status RuntimeState::SetProxyOptions(const ProxyOptions& next)
{
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing)
        {
            return Status::Error(StatusCode::Closed, OperationStage::Validation, "Runtime is closed");
        }
    }
    const auto prepared = ProxyConfiguration::Create(next, ledger);
    if (!prepared.IsSuccess())
    {
        return prepared.GetStatus();
    }
    const std::lock_guard<std::mutex> lock(mutex);
    if (closing)
    {
        return Status::Error(StatusCode::Closed, OperationStage::Validation, "Runtime is closed");
    }
    proxyState->Publish(*prepared.GetValue());
    NotifyLocked();
    return Status::Ok();
}
ProxyOptions RuntimeState::GetProxyOptions() const
{
    const auto configuration = proxyState->Read();
    return configuration ? configuration->options : ProxyOptions();
}

std::shared_ptr<CloseHandle> RuntimeState::MakeCloseHandle(const AllocationLease& reservation, std::shared_ptr<CloseRecord>& record)
{
    record = std::make_shared<CloseRecord>(reservation);
    return std::shared_ptr<CloseHandle>(new CloseHandle(record));
}

void RuntimeState::StartThreads()
{
    std::unique_lock<std::mutex> lock(mutex);
    try
    {
        threads.emplace_back([this]
                             {
                                 ControlLoop();
                             });
        for (std::uint32_t index = 0; index < options.budgetLimits.numCpuSlots; index++)
        {
            threads.emplace_back([this]
                                 {
                                     CpuLoop();
                                 });
        }
        startupComplete = true;
        NotifyLocked();
    }
    catch (...)
    {
        closing = true;
        startupComplete = true;
        UpdateCloseStatesLocked();
        NotifyLocked();
        lock.unlock();
        RuntimeReaper::Instance().Wake();
        throw;
    }
}

Result<std::shared_ptr<MapSession>> RuntimeState::CreateMapSession()
{
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing)
        {
            return Result<std::shared_ptr<MapSession>>::Failure(Failure(StatusCode::Closed));
        }
        PruneClosedLocked();
    }
    const auto count = TryAcquire(sessionQuota);
    if (!count)
    {
        return Result<std::shared_ptr<MapSession>>::Failure(Failure(StatusCode::ResourceExhausted));
    }
    const auto reserved = ledger.TryReserve(numSessionBytes);
    if (!reserved.IsSuccess())
    {
        return Result<std::shared_ptr<MapSession>>::Failure(reserved.GetStatus());
    }
    const auto session = std::make_shared<SessionRecord>();
    session->lease = *reserved.GetValue();
    session->count = count;
    session->close = MakeCloseHandle(session->lease, session->closeRecord);
    // 分配和未接纳门面的异常清理都在控制锁外；共享控制块失败不能递归取得控制锁。
    auto facade = std::shared_ptr<MapSession>(new MapSession(shared_from_this(), session));
    const std::lock_guard<std::mutex> lock(mutex);
    if (closing)
    {
        return Result<std::shared_ptr<MapSession>>::Failure(Failure(StatusCode::Closed));
    }
    if (lastSessionId == std::numeric_limits<std::uint64_t>::max())
    {
        return Result<std::shared_ptr<MapSession>>::Failure(Failure(StatusCode::IdentityExhausted));
    }
    PruneClosedLocked();
    session->value.sessionId = lastSessionId + 1;
    session->value.isOpen = true;
    sessions.push_back(session);
    session->registered = true;
    lastSessionId++;
    UpdateCloseStatesLocked();
    return Result<std::shared_ptr<MapSession>>::Success(std::move(facade));
}

Result<std::shared_ptr<TaskHandle>> RuntimeState::Submit(const std::uint64_t sessionId, WorkRequest request)
{
    if ((!request.execute && !request.startNetwork) || (request.execute && request.startNetwork) || (request.startNetwork && request.domain != WorkDomain::Control) || request.kind == TaskOutcomeKind::None)
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Failure(StatusCode::InvalidArgument));
    }
    std::shared_ptr<SessionRecord> session;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        const auto found = std::find_if(sessions.begin(), sessions.end(), [sessionId](const std::shared_ptr<SessionRecord>& value)
                                        {
                                            return value->value.sessionId == sessionId;
                                        });
        if (closing || found == sessions.end() || (*found)->closing)
        {
            return Result<std::shared_ptr<TaskHandle>>::Failure(Failure(StatusCode::Closed));
        }
        session = *found;
        if (tasks.size() >= options.budgetLimits.numTasks || session->value.numActiveTasks >= options.budgetLimits.numSessionTasks)
        {
            return Result<std::shared_ptr<TaskHandle>>::Failure(Failure(StatusCode::QueueFull));
        }
    }
    const auto reserved = ledger.TryReserve(numTaskBytes);
    if (!reserved.IsSuccess())
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(reserved.GetStatus());
    }
    const auto task = std::make_shared<TaskRecord>();
    task->lease = *reserved.GetValue();
    task->session = session;
    task->stop = std::make_shared<StopRecord>();
    task->gate = std::make_shared<PublicationGate>();
    task->event = std::make_shared<EventRecord>();
    task->event->lease = task->lease;
    task->event->gate = task->gate;
    task->event->belongsToMap = request.replacesMapIntent || request.kind == TaskOutcomeKind::Identify;
    task->event->belongsToIdentify = request.kind == TaskOutcomeKind::Identify;
    task->request = std::move(request);
    auto facade = std::shared_ptr<TaskHandle>(new TaskHandle(shared_from_this(), task));
    // 二次检查和实际提交共用同一线性化点；失败只释放未入场的准备对象。
    const std::lock_guard<std::mutex> lock(mutex);
    if (closing || session->closing)
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Failure(StatusCode::Closed));
    }
    if (tasks.size() >= options.budgetLimits.numTasks || session->value.numActiveTasks >= options.budgetLimits.numSessionTasks)
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Failure(StatusCode::QueueFull));
    }
    if (lastTaskId == std::numeric_limits<std::uint64_t>::max() || (task->request.replacesMapIntent && session->value.generation == std::numeric_limits<std::uint64_t>::max()))
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Failure(StatusCode::IdentityExhausted));
    }
    const bool identifying = task->request.kind == TaskOutcomeKind::Identify;
    if (identifying && (!task->request.identifyFrame || session->publishedFrame.lock() != task->request.identifyFrame))
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Failure(StatusCode::InvalidArgument));
    }
    task->request.identifyFrame.reset();
    task->taskId = lastTaskId + 1;
    task->event->notification.sessionId = sessionId;
    task->event->notification.taskId = task->taskId;
    task->event->notification.generation = session->value.generation + (task->request.replacesMapIntent ? 1 : 0);
    if (task->request.sceneJob)
    {
        const auto& job = task->request.sceneJob;
        if (job->isRefresh)
        {
            job->scene = session->scene;
        }
        if (!job->scene)
        {
            return Result<std::shared_ptr<TaskHandle>>::Failure(Failure(StatusCode::NoScene));
        }
        for (const auto& layer : job->scene->spec.layers)
        {
            if (layer.isVisible && layer.source && LayerSourceAccess::Read(*layer.source).authentication)
            {
                task->request.resourceIdentities.push_back(LayerSourceAccess::Read(*layer.source).authentication);
            }
        }
        job->metadata.sessionId = sessionId;
        job->metadata.taskId = task->taskId;
        job->metadata.generation = task->event->notification.generation;
    }
    task->admitted = std::chrono::steady_clock::now();
    task->deadline = task->admitted + (task->request.replacesMapIntent ? options.budgetLimits.viewDeadline : identifying ? options.budgetLimits.identifyDeadline : options.budgetLimits.metadataDeadline) + task->request.browserWait;
    task->stageDeadline = std::min(task->deadline, task->admitted + options.budgetLimits.queueTimeout);
    const auto queued = scheduler.Enqueue(sessionId, task->taskId, task->request.priority, task->request.domain);
    if (!queued.IsSuccess())
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(queued);
    }
    tasks.push_back(task); // vector已按任务上限预留，无新的容器分配。
    lastTaskId++;
    session->value.numActiveTasks++;
    if (identifying || task->request.replacesMapIntent)
    {
        session->currentIdentifyId = identifying ? task->taskId : 0;
        for (const auto& old : tasks)
        {
            if (old != task && old->session == session && old->request.kind == TaskOutcomeKind::Identify)
            {
                StopTaskLocked(old, StatusCode::Canceled);
            }
        }
    }
    if (task->request.replacesMapIntent)
    {
        if (task->request.sceneJob)
        {
            session->scene = task->request.sceneJob->scene;
            task->request.sceneJob.reset(); // 实际工作捕获继续拥有；不把可变工作缓冲留在任务门面。
        }
        session->publishedFrame.reset();
        session->value.generation++;
        session->value.currentTaskId = task->taskId;
        for (const auto& old : tasks)
        {
            if (old != task && old->session == session && old->request.replacesMapIntent)
            {
                StopTaskLocked(old, StatusCode::Canceled);
            }
        }
    }
    UpdateCloseStatesLocked();
    NotifyLocked();
    return Result<std::shared_ptr<TaskHandle>>::Success(std::move(facade));
}

Result<std::shared_ptr<TaskHandle>> RuntimeState::ResolveCrs(const std::uint64_t sessionId, const CrsDefinition& definition)
{
    if (definition.text.empty() || definition.text.size() > 65536)
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "CRS definition length is invalid"));
    }
    if (definition.text.size() > options.budgetLimits.numMetadataBytes)
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(Status::Error(StatusCode::ResourceExhausted, OperationStage::Admission, "CRS definition exceeds the metadata byte budget"));
    }
    const auto reserved = ledger.TryReserve(4096 + static_cast<std::uint64_t>(definition.text.size()) * 2 + static_cast<std::uint64_t>(options.resourceLocations.resourceDirectory.size()) * 2);
    if (!reserved.IsSuccess())
    {
        return Result<std::shared_ptr<TaskHandle>>::Failure(reserved.GetStatus());
    }
    WorkRequest request;
    request.kind = TaskOutcomeKind::Crs;
    request.execute = [definition, locations = options.resourceLocations, limits = options.budgetLimits, workLedger = ledger, identity = ownerIdentity, inputLease = *reserved.GetValue()](const WorkContext& context)
    {
        const auto resolved = CrsResolver::Resolve(definition, locations, workLedger, identity, context, limits);
        if (!resolved.IsSuccess())
        {
            return WorkResult::Failure(TaskOutcomeKind::Crs, resolved.GetStatus());
        }
        WorkResult result;
        result.kind = TaskOutcomeKind::Crs;
        result.completionStatus = Status::Ok();
        result.crs = *resolved.GetValue();
        return result;
    };
    return Submit(sessionId, std::move(request));
}
BudgetLedger RuntimeState::GetBudgetLedger() const
{
    return ledger;
}

Result<std::shared_ptr<NotificationBinding>> RuntimeState::Bind(const std::shared_ptr<SessionRecord>& session, std::shared_ptr<INotificationContext> context, NotificationHandler handler)
{
    if (!context || !handler)
    {
        return Result<std::shared_ptr<NotificationBinding>>::Failure(Failure(StatusCode::InvalidArgument));
    }
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (closing || session->closing)
        {
            return Result<std::shared_ptr<NotificationBinding>>::Failure(Failure(StatusCode::Closed));
        }
    }
    const auto count = TryAcquire(bindingQuota);
    if (!count)
    {
        return Result<std::shared_ptr<NotificationBinding>>::Failure(Failure(StatusCode::ResourceExhausted));
    }
    const auto reserved = ledger.TryReserve(numBindingBytes);
    if (!reserved.IsSuccess())
    {
        return Result<std::shared_ptr<NotificationBinding>>::Failure(reserved.GetStatus());
    }
    const auto binding = std::make_shared<BindingRecord>();
    binding->lease = *reserved.GetValue();
    binding->count = count;
    binding->session = session;
    binding->close = MakeCloseHandle(binding->lease, binding->closeRecord);
    binding->bundle = std::make_shared<HandlerBundle>();
    binding->bundle->context = std::move(context);
    binding->bundle->handler = std::move(handler);
    auto facade = std::shared_ptr<NotificationBinding>(new NotificationBinding(shared_from_this(), binding));
    // 未入场捕获的析构同样可能重入；准备对象声明在锁之前，异常/拒绝先解锁再销毁。
    const std::lock_guard<std::mutex> lock(mutex);
    if (closing || session->closing)
    {
        return Result<std::shared_ptr<NotificationBinding>>::Failure(Failure(StatusCode::Closed));
    }
    if (lastBindingId == std::numeric_limits<std::uint64_t>::max())
    {
        return Result<std::shared_ptr<NotificationBinding>>::Failure(Failure(StatusCode::IdentityExhausted));
    }
    binding->bindingId = lastBindingId + 1;
    bindings.push_back(binding);
    binding->registered = true;
    lastBindingId++;
    UpdateCloseStatesLocked();
    return Result<std::shared_ptr<NotificationBinding>>::Success(std::move(facade));
}

void RuntimeState::CloseSessionLocked(const std::shared_ptr<SessionRecord>& session)
{
    session->closing = true;
    session->value.isOpen = false;
    session->scene.reset(); // 撤销内部后续刷新状态；外部帧及运行中的捕获仍由原账本拥有。
    for (const auto& task : tasks)
    {
        if (task->session == session)
        {
            StopTaskLocked(task, StatusCode::Canceled);
        }
    }
    for (const auto& binding : bindings)
    {
        if (binding->session == session)
        {
            binding->closing = true;
            binding->latest.reset();
        }
    }
}

std::shared_ptr<CloseHandle> RuntimeState::Close()
{
    const std::lock_guard<std::mutex> lock(mutex);
    closing = true;
    for (const auto& weak : connectionIdentities)
    {
        const auto identity = weak.lock();
        if (identity)
        {
            identity->Revoke();
        }
    }
    connectionIdentities.clear();
    for (const auto& session : sessions)
    {
        CloseSessionLocked(session);
    }
    UpdateCloseStatesLocked();
    NotifyLocked();
    return close;
}
std::shared_ptr<CloseHandle> RuntimeState::CloseSession(const std::shared_ptr<SessionRecord>& session)
{
    const std::lock_guard<std::mutex> lock(mutex);
    CloseSessionLocked(session);
    UpdateCloseStatesLocked();
    NotifyLocked();
    return session->close;
}
std::shared_ptr<CloseHandle> RuntimeState::CloseBinding(const std::shared_ptr<BindingRecord>& binding)
{
    const std::lock_guard<std::mutex> lock(mutex);
    binding->closing = true;
    binding->latest.reset();
    UpdateCloseStatesLocked();
    NotifyLocked();
    return binding->close;
}
SessionState RuntimeState::GetSessionState(const std::shared_ptr<SessionRecord>& session) const
{
    const std::lock_guard<std::mutex> lock(mutex);
    return session->value;
}
Status RuntimeState::GetBindingStatus(const std::shared_ptr<BindingRecord>& binding) const
{
    const std::lock_guard<std::mutex> lock(mutex);
    return binding->status;
}
TaskState RuntimeState::GetTaskState(const std::shared_ptr<TaskRecord>& task) const
{
    const std::lock_guard<std::mutex> lock(mutex);
    return task->state;
}
Result<TaskOutcome> RuntimeState::GetOutcome(const std::shared_ptr<TaskRecord>& task) const
{
    const std::lock_guard<std::mutex> lock(mutex);
    return task->terminal ? Result<TaskOutcome>::Success(task->outcome) : Result<TaskOutcome>::Failure(Failure(StatusCode::NotReady, OperationStage::Processing));
}
Status RuntimeState::Cancel(const std::shared_ptr<TaskRecord>& task)
{
    const std::lock_guard<std::mutex> lock(mutex);
    StopTaskLocked(task, StatusCode::Canceled);
    UpdateCloseStatesLocked();
    NotifyLocked();
    return Status::Ok();
}

void RuntimeState::FaultBindingLocked(const std::shared_ptr<BindingRecord>& binding, const StatusCode code)
{
    if (binding->status.IsSuccess())
    {
        binding->status = Failure(code, OperationStage::Notification);
    }
    binding->closing = true;
    binding->latest.reset();
}

bool RuntimeState::IsEventEligibleLocked(const std::shared_ptr<BindingRecord>& binding, const std::shared_ptr<const EventRecord>& event) const
{
    if (closing || binding->closing || binding->session->closing || !event->gate->eligible || event->sequence <= binding->lastDelivered)
    {
        return false;
    }
    return (!event->belongsToMap || event->notification.generation == binding->session->value.generation) && (!event->belongsToIdentify || event->notification.taskId == binding->session->currentIdentifyId);
}

TicketResult RuntimeState::ExecuteTicket(const std::shared_ptr<TicketState>& ticket) noexcept
{
    std::shared_ptr<HandlerBundle> bundle;
    std::shared_ptr<BindingRecord> binding;
    try
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            const auto found = std::find_if(bindings.begin(), bindings.end(), [&](const std::shared_ptr<BindingRecord>& value)
                                            {
                                                return value->bindingId == ticket->bindingId;
                                            });
            if (found == bindings.end())
            {
                return TicketResult::Invalidated;
            }
            binding = *found;
            if (binding->queuedTicketId == ticket->ticketId)
            {
                binding->queued = false;
            }
            if (ticket->isPosting.load() && ticket->postingThread == std::this_thread::get_id())
            {
                FaultBindingLocked(binding, StatusCode::NotificationInlineExecution);
                UpdateCloseStatesLocked();
                NotifyLocked();
                return TicketResult::InlineRejected;
            }
            if (!IsEventEligibleLocked(binding, ticket->event) || (binding->latest && binding->latest->sequence > ticket->event->sequence))
            {
                NotifyLocked();
                return TicketResult::Invalidated;
            }
            if (binding->session->numCallbacks != 0)
            {
                binding->latest = ticket->event;
                NotifyLocked();
                return TicketResult::Deferred;
            }
            binding->lastDelivered = ticket->event->sequence;
            binding->numCallbacks++;
            binding->session->numCallbacks++;
            bundle = binding->bundle;
            UpdateCloseStatesLocked();
        }
        bool failed = false;
        try
        {
            bundle->handler(ticket->event->notification);
        }
        catch (...)
        {
            failed = true;
        }
        // 最后一个临时用户捕获引用在归还访问租约之前消失；真正销毁由清理域负责。
        bundle.reset();
        {
            const std::lock_guard<std::mutex> lock(mutex);
            binding->numCallbacks--;
            binding->session->numCallbacks--;
            if (failed)
            {
                FaultBindingLocked(binding, StatusCode::NotificationHandlerException);
            }
            UpdateCloseStatesLocked();
            NotifyLocked();
        }
        return failed ? TicketResult::HandlerFailed : TicketResult::Executed;
    }
    catch (...)
    {
        return TicketResult::Invalidated;
    }
}

TicketResult RuntimeState::DiscardTicket(const std::shared_ptr<TicketState>& ticket) noexcept
{
    try
    {
        const std::lock_guard<std::mutex> lock(mutex);
        const auto found = std::find_if(bindings.begin(), bindings.end(), [&](const std::shared_ptr<BindingRecord>& binding)
                                        {
                                            return binding->bindingId == ticket->bindingId;
                                        });
        if (found == bindings.end() || (*found)->closing)
        {
            return TicketResult::Invalidated;
        }
        const auto binding = *found;
        if (binding->queuedTicketId == ticket->ticketId)
        {
            binding->queued = false;
        }
        FaultBindingLocked(binding, StatusCode::NotificationDiscarded);
        UpdateCloseStatesLocked();
        NotifyLocked();
        return TicketResult::Discarded;
    }
    catch (...)
    {
        return TicketResult::Invalidated;
    }
}

void RuntimeState::FinishLocked(const std::shared_ptr<TaskRecord>& task, WorkResult result)
{
    if (task->terminal)
    {
        return;
    }
    std::unique_lock<std::mutex> authorization;
    if (!task->request.resourceIdentities.empty())
    {
        authorization = std::unique_lock<std::mutex>(*authPublication);
        if (std::any_of(task->request.resourceIdentities.begin(), task->request.resourceIdentities.end(), [](const auto& identity) { return identity->IsRevoked(); }))
        {
            result = WorkResult::Failure(task->request.kind, Status::Error(StatusCode::CredentialRevoked, OperationStage::Processing, "连接身份已撤销，未发布旧身份的结果"));
        }
        task->request.resourceIdentities.clear();
    }
    if (result.kind != task->request.kind)
    {
        result = WorkResult::Failure(task->request.kind, Failure(StatusCode::InternalError, OperationStage::Processing));
    }
    if (result.oauthRenewal && result.completionStatus.IsSuccess())
    {
        const auto installed = authorization.owns_lock() && task->gate->eligible && result.authentication ? ConnectionAuthAccess::PublishOAuthRenewal(*result.oauthRenewal, *result.authentication) : Failure(StatusCode::Canceled, OperationStage::Processing);
        if (installed.IsSuccess())
        {
            result.authentication = result.oauthRenewal->original;
        }
        else
        {
            result = WorkResult::Failure(task->request.kind, installed);
        }
    }
    const bool hasValue = (result.kind == TaskOutcomeKind::Authentication && result.authentication) || (result.kind == TaskOutcomeKind::Identify && result.identify) || (result.kind == TaskOutcomeKind::WmsSource && result.wmsSource) || (result.kind == TaskOutcomeKind::WmtsSource && result.wmtsSource) || (result.kind == TaskOutcomeKind::ArcGisSource && result.arcGisSource) || (result.kind == TaskOutcomeKind::Crs && result.crs) || (result.kind == TaskOutcomeKind::Frame && result.frame) || (result.kind == TaskOutcomeKind::Bounds && result.bounds) || (result.kind == TaskOutcomeKind::ViewBounds && result.viewBounds) || (result.kind == TaskOutcomeKind::CrsCatalog && result.crsCatalog) || (result.kind == TaskOutcomeKind::CrsMetadata && result.crsMetadata);
    const bool partial = result.completionStatus.GetCode() == StatusCode::PartialResult && ((result.kind == TaskOutcomeKind::Frame && result.frame) || (result.kind == TaskOutcomeKind::Identify && result.identify));
    if ((result.completionStatus.IsSuccess() && !hasValue) || (result.completionStatus.GetCode() == StatusCode::PartialResult && !partial))
    {
        result = WorkResult::Failure(task->request.kind, Failure(StatusCode::InternalError, OperationStage::Processing));
    }
    task->outcome.kind = result.kind;
    task->outcome.completionStatus = std::move(result.completionStatus);
    if (result.kind == TaskOutcomeKind::Identify)
    {
        task->outcome.identify = std::move(result.identify);
    }
    if (task->outcome.completionStatus.IsSuccess() || partial)
    {
        task->outcome.wmsSource = std::move(result.wmsSource);
        task->outcome.wmtsSource = std::move(result.wmtsSource);
        task->outcome.arcGisSource = std::move(result.arcGisSource);
        task->outcome.authentication = std::move(result.authentication);
        task->outcome.crs = std::move(result.crs);
        task->outcome.frame = std::move(result.frame);
        if (task->outcome.frame && task->session->value.currentTaskId == task->taskId && task->gate->eligible)
        {
            task->session->publishedFrame = task->outcome.frame;
        }
        task->outcome.bounds = std::move(result.bounds);
        task->outcome.viewBounds = std::move(result.viewBounds);
        task->outcome.crsCatalog = std::move(result.crsCatalog);
        task->outcome.crsMetadata = std::move(result.crsMetadata);
    }
    const auto code = task->outcome.completionStatus.GetCode();
    task->state = code == StatusCode::Ok ? TaskState::Succeeded : partial ? TaskState::Partial : code == StatusCode::Canceled       ? TaskState::Canceled
                                                              : code == StatusCode::DeadlineExceeded ? TaskState::TimedOut
                                                                                                     : TaskState::Failed;
    task->terminal = true;
    task->event->notification.taskState = task->state;
    task->event->notification.revision = 1;
    task->event->notification.outcome = task->outcome;
    if (task->gate->eligible && !task->session->closing)
    {
        if (lastEventSequence == std::numeric_limits<std::uint64_t>::max())
        {
            for (const auto& binding : bindings)
            {
                FaultBindingLocked(binding, StatusCode::IdentityExhausted);
            }
        }
        else
        {
            lastEventSequence++;
            task->event->sequence = lastEventSequence;
            for (const auto& binding : bindings)
            {
                if (binding->session == task->session && !binding->closing)
                {
                    binding->latest = task->event;
                }
            }
        }
    }
    NotifyLocked();
}

void RuntimeState::StopTaskLocked(const std::shared_ptr<TaskRecord>& task, const StatusCode code)
{
    task->gate->eligible = false;
    task->stop->reason.store(code);
    if (!task->terminal)
    {
        FinishLocked(task, WorkResult::Failure(task->request.kind, Failure(code, OperationStage::Processing)));
    }
}

void RuntimeState::SweepDeadlinesLocked()
{
    const auto now = std::chrono::steady_clock::now();
    for (const auto& task : tasks)
    {
        if (!task->terminal && now >= task->stageDeadline)
        {
            StopTaskLocked(task, StatusCode::DeadlineExceeded);
        }
    }
}
std::chrono::steady_clock::time_point RuntimeState::NextDeadlineLocked() const
{
    auto deadline = std::chrono::steady_clock::time_point::max();
    for (const auto& task : tasks)
    {
        if (!task->terminal)
        {
            deadline = std::min(deadline, task->stageDeadline);
        }
    }
    return deadline;
}

std::shared_ptr<TaskRecord> RuntimeState::TakeWorkLocked(const WorkDomain domain)
{
    const auto selected = scheduler.TakeNext(domain);
    if (!selected.IsSuccess())
    {
        return {};
    }
    const auto workId = selected.GetValue()->workId;
    const auto task = *std::find_if(tasks.begin(), tasks.end(), [workId](const std::shared_ptr<TaskRecord>& value)
                                    {
                                        return value->taskId == workId;
                                    });
    task->running = true;
    task->stageDeadline = task->request.startNetwork ? task->deadline : std::min(task->deadline, std::chrono::steady_clock::now() + options.budgetLimits.cpuTimeout);
    if (!task->terminal)
    {
        task->state = TaskState::Running;
    }
    // CPU取得工作会把排队截止改为阶段截止；唤醒控制域重算最早定时，不能继续睡旧期限。
    NotifyLocked();
    return task;
}

void RuntimeState::RunWork(std::shared_ptr<TaskRecord> task) noexcept
{
    if (task->request.startNetwork)
    {
        RunNetworkWork(std::move(task));
        return;
    }
    auto execute = std::move(task->request.execute);
    WorkResult result;
    try
    {
        const WorkContext context{task->stop, task->stageDeadline};
        result = context.IsStopRequested() ? WorkResult::Failure(task->request.kind, context.GetStopStatus()) : execute(context);
    }
    catch (const std::bad_alloc&)
    {
        result = WorkResult::Failure(task->request.kind, Failure(StatusCode::ResourceExhausted, OperationStage::Processing));
    }
    catch (...)
    {
        result = WorkResult::Failure(task->request.kind, Failure(StatusCode::InternalError, OperationStage::Processing));
    }
    // 工作捕获也可能持有核心资源；先在工作域实际销毁，再结算节点/收束屏障。
    execute = {};
    std::unique_lock<std::mutex> lock(mutex);
    if (!task->terminal && std::chrono::steady_clock::now() >= task->stageDeadline)
    {
        StopTaskLocked(task, StatusCode::DeadlineExceeded);
    }
    if (ContinueLocked(task, result))
    {
        return;
    }
    lock.unlock();
    result.continueCpu = {};
    result.continueNetwork = {};
    lock.lock();
    FinishLocked(task, std::move(result));
    FinishCleanupLocked(task);
    NotifyLocked();
}
void RuntimeState::QueueNetworkResult(const std::shared_ptr<TaskRecord>& task, WorkResult result)
{
    const std::lock_guard<std::mutex> lock(mutex);
    if (!task->networkResultReady)
    {
        task->networkResult = std::move(result);
        task->networkResultReady = true;
        NotifyLocked();
    }
}
void RuntimeState::RunNetworkWork(std::shared_ptr<TaskRecord> task) noexcept
{
    auto start = std::move(task->request.startNetwork);
    {
        const std::lock_guard<std::mutex> lock(mutex);
        task->networkActive = true;
    }
    try
    {
        const WorkContext context{task->stop, task->stageDeadline};
        Status status = context.GetStopStatus();
        if (status.IsSuccess() && !httpTransport)
        {
            const auto created = HttpTransport::Create(ledger, options.budgetLimits, proxyState);
            if (!created.IsSuccess())
            {
                status = created.GetStatus();
            }
            else
            {
                httpTransport = *created.GetValue();
            }
        }
        if (status.IsSuccess())
        {
            status = start(*httpTransport, context, [this, task](WorkResult result)
                           {
                               QueueNetworkResult(task, std::move(result));
                           });
        }
        if (!status.IsSuccess())
        {
            QueueNetworkResult(task, WorkResult::Failure(task->request.kind, std::move(status)));
        }
    }
    catch (const std::bad_alloc&)
    {
        QueueNetworkResult(task, WorkResult::Failure(task->request.kind, Failure(StatusCode::ResourceExhausted, OperationStage::Processing)));
    }
    catch (...)
    {
        QueueNetworkResult(task, WorkResult::Failure(task->request.kind, Failure(StatusCode::InternalError, OperationStage::Processing)));
    }
    start = {}; // 仍在控制域且不持状态锁；先销毁启动捕获，才允许节点退额。
    const std::lock_guard<std::mutex> lock(mutex);
    task->networkStartReturned = true;
    NotifyLocked();
}
bool RuntimeState::CompleteNetworkOne()
{
    std::unique_lock<std::mutex> lock(mutex);
    const bool nativeIdle = !httpTransport || httpTransport->IsIdle();
    const auto found = std::find_if(tasks.begin(), tasks.end(), [this, nativeIdle](const std::shared_ptr<TaskRecord>& task)
                                    {
                                        return task->networkActive && task->networkStartReturned && (task->networkResultReady || (closing && nativeIdle));
                                    });
    if (found == tasks.end())
    {
        return false;
    }
    const auto task = *found;
    task->networkActive = false;
    // 内部完成若抛出，控制域先关闭；只在所有真实传输/解析均已退休后收束遗留节点。
    auto result = task->networkResultReady ? std::move(task->networkResult) : WorkResult::Failure(task->request.kind, Failure(StatusCode::Canceled, OperationStage::Processing));
    if (ContinueLocked(task, result))
    {
        return true;
    }
    lock.unlock();
    result.continueCpu = {};
    result.continueNetwork = {};
    lock.lock();
    FinishLocked(task, std::move(result));
    FinishCleanupLocked(task);
    NotifyLocked();
    return true;
}
bool RuntimeState::ContinueLocked(const std::shared_ptr<TaskRecord>& task, WorkResult& result)
{
    if (task->terminal || (!result.continueCpu && !result.continueNetwork))
    {
        return false;
    }
    if (!result.completionStatus.IsSuccess() || result.kind != task->request.kind || (result.continueCpu && result.continueNetwork) || result.crs || result.wmsSource || result.frame || result.bounds || result.identify)
    {
        result.completionStatus = Failure(StatusCode::InternalError, OperationStage::Processing);
        return false;
    }
    if (std::chrono::steady_clock::now() >= task->deadline)
    {
        StopTaskLocked(task, StatusCode::DeadlineExceeded);
        return false;
    }
    const auto domain = result.continueNetwork ? WorkDomain::Control : WorkDomain::Cpu;
    const auto status = scheduler.Requeue(task->taskId, domain);
    if (!status.IsSuccess())
    {
        result.completionStatus = status;
        return false;
    }
    task->request.domain = domain;
    task->request.execute = std::move(result.continueCpu);
    task->request.startNetwork = std::move(result.continueNetwork);
    task->running = false;
    task->networkActive = false;
    task->networkStartReturned = false;
    task->networkResultReady = false;
    task->stageDeadline = std::min(task->deadline, std::chrono::steady_clock::now() + options.budgetLimits.queueTimeout);
    NotifyLocked();
    return true;
}
void RuntimeState::FinishCleanupLocked(const std::shared_ptr<TaskRecord>& task)
{
    scheduler.Complete(task->taskId);
    task->session->value.numActiveTasks--;
    tasks.erase(std::remove(tasks.begin(), tasks.end(), task), tasks.end());
    UpdateCloseStatesLocked();
}

bool RuntimeState::CleanupOne()
{
    std::shared_ptr<BindingRecord> binding;
    std::shared_ptr<HandlerBundle> bundle;
    std::shared_ptr<TaskRecord> task;
    std::function<WorkResult(const WorkContext&)> execute;
    WorkRequest::NetworkStart startNetwork;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        for (const auto& candidate : bindings)
        {
            if (candidate->closing && candidate->bundle && candidate->numPosts == 0 && candidate->numCallbacks == 0 && !candidate->cleanupInFlight)
            {
                binding = candidate;
                binding->cleanupInFlight = true;
                bundle = std::move(binding->bundle);
                break;
            }
        }
        if (!binding)
        {
            const auto found = std::find_if(tasks.begin(), tasks.end(), [](const std::shared_ptr<TaskRecord>& value)
                                            {
                                                return value->terminal && !value->running;
                                            });
            if (found != tasks.end())
            {
                task = *found;
                task->running = true; // 清理占据原节点；CPU不能再次取得它。
                scheduler.BeginCleanup(task->taskId);
                execute = std::move(task->request.execute);
                startNetwork = std::move(task->request.startNetwork);
            }
        }
        if (!binding && !task)
        {
            return false;
        }
        UpdateCloseStatesLocked();
    }
    bundle.reset();
    execute = {};
    startNetwork = {};
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (binding)
        {
            binding->cleanupInFlight = false;
        }
        if (task)
        {
            FinishCleanupLocked(task);
        }
        UpdateCloseStatesLocked();
        PruneClosedLocked();
        NotifyLocked();
    }
    return true;
}

bool RuntimeState::PostOne()
{
    std::shared_ptr<BindingRecord> binding;
    std::shared_ptr<HandlerBundle> bundle;
    std::shared_ptr<TicketState> ticketState;
    std::shared_ptr<NotificationTicket> ticket;
    try
    {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            const auto found = std::find_if(bindings.begin(), bindings.end(), [](const std::shared_ptr<BindingRecord>& value)
                                            {
                                                return !value->closing && !value->queued && value->latest && value->session->numCallbacks == 0;
                                            });
            if (found == bindings.end())
            {
                return false;
            }
            binding = *found;
            if (!IsEventEligibleLocked(binding, binding->latest))
            {
                binding->latest.reset();
                return true;
            }
            const auto count = TryAcquire(ticketQuota);
            const auto reserved = ledger.TryReserve(numTicketBytes);
            if (!count || !reserved.IsSuccess())
            {
                FaultBindingLocked(binding, StatusCode::ResourceExhausted);
                UpdateCloseStatesLocked();
                return true;
            }
            if (binding->nextTicketId == std::numeric_limits<std::uint64_t>::max())
            {
                FaultBindingLocked(binding, StatusCode::IdentityExhausted);
                UpdateCloseStatesLocked();
                return true;
            }
            ticketState = std::make_shared<TicketState>();
            ticketState->lease = *reserved.GetValue();
            ticketState->count = count;
            ticketState->runtime = shared_from_this();
            ticketState->event = binding->latest;
            ticketState->bindingId = binding->bindingId;
            ticketState->ticketId = binding->nextTicketId + 1;
            ticketState->postingThread = std::this_thread::get_id();
            ticket = std::shared_ptr<NotificationTicket>(new NotificationTicket(ticketState));
            ticketState->consumed.store(false);
            binding->latest.reset();
            binding->nextTicketId++;
            binding->queuedTicketId = ticketState->ticketId;
            binding->queued = true;
            binding->numPosts++;
            bundle = binding->bundle;
            UpdateCloseStatesLocked();
        }
        const auto result = bundle->context->TryPost(ticket);
        ticketState->isPosting.store(false);
        bundle.reset();
        if (result != PostResult::Accepted)
        {
            ticketState->consumed.store(true);
            const std::lock_guard<std::mutex> lock(mutex);
            binding->queued = false;
            FaultBindingLocked(binding, result == PostResult::Inactive ? StatusCode::NotificationContextInactive : StatusCode::NotificationRejected);
        }
        ticket.reset(); // 适配未持有的已接受票据在无状态锁处明确丢弃。
        {
            const std::lock_guard<std::mutex> lock(mutex);
            binding->numPosts--;
            UpdateCloseStatesLocked();
            NotifyLocked();
        }
        return true;
    }
    catch (...)
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (binding)
        {
            FaultBindingLocked(binding, StatusCode::ResourceExhausted);
        }
        UpdateCloseStatesLocked();
        NotifyLocked();
        return true;
    }
}

void RuntimeState::ControlLoop() noexcept
{
    for (;;)
    {
        try
        {
            std::uint64_t observedVersion = 0;
            {
                const std::lock_guard<std::mutex> lock(mutex);
                SweepDeadlinesLocked();
                UpdateCloseStatesLocked();
                PruneClosedLocked();
                observedVersion = changeVersion;
            }
            if (httpTransport)
            {
                httpTransport->Poll();
            }
            for (auto pending = pendingBrowserReturns.begin(); pending != pendingBrowserReturns.end();)
            {
                if ((*pending)())
                {
                    pending = pendingBrowserReturns.erase(pending);
                }
                else
                {
                    pending++;
                }
            }
            if (CompleteNetworkOne() || CleanupOne() || PostOne())
            {
                continue;
            }
            std::unique_lock<std::mutex> lock(mutex);
            // 选择投递/清理与等待之间可能有新提交；版本谓词禁止丢失这次唤醒。
            if (changeVersion != observedVersion)
            {
                continue;
            }
            const auto work = closing ? std::shared_ptr<TaskRecord>() : TakeWorkLocked(WorkDomain::Control);
            if (work)
            {
                lock.unlock();
                RunWork(work);
                continue;
            }
            if (closing && tasks.empty() && bindings.empty())
            {
                break;
            }
            auto nextWake = httpTransport && !httpTransport->IsIdle() ? std::min(NextDeadlineLocked(), std::chrono::steady_clock::now() + std::chrono::milliseconds(5)) : NextDeadlineLocked();
            if (!pendingBrowserReturns.empty())
            {
                nextWake = std::min(nextWake, std::chrono::steady_clock::now() + std::chrono::milliseconds(20));
            }
            changed.wait_until(lock, nextWake, [this, observedVersion]
                               {
                                   return changeVersion != observedVersion;
                               });
        }
        catch (...)
        {
            Close();
        }
    }
    if (httpTransport)
    {
        httpTransport->EndControlThread();
    }
    ThreadExited();
}

void RuntimeState::CpuLoop() noexcept
{
    for (;;)
    {
        std::shared_ptr<TaskRecord> task;
        {
            std::unique_lock<std::mutex> lock(mutex);
            SweepDeadlinesLocked();
            if (closing)
            {
                break;
            }
            task = TakeWorkLocked(WorkDomain::Cpu);
            if (!task)
            {
                changed.wait(lock);
                continue;
            }
        }
        RunWork(std::move(task));
    }
    ThreadExited();
}

void RuntimeState::ThreadExited() noexcept
{
    {
        const std::lock_guard<std::mutex> lock(mutex);
        numThreadsExited++;
        NotifyLocked();
    }
    RuntimeReaper::Instance().Wake();
}
bool RuntimeState::IsReadyToJoin() const
{
    const std::lock_guard<std::mutex> lock(mutex);
    return startupComplete && closing && numThreadsExited == threads.size();
}
void RuntimeState::JoinOwnedThreads()
{
    for (auto& thread : threads)
    {
        if (thread.joinable())
        {
            thread.join();
        }
    }
    httpTransport.reset(); // 独立收尾拥有者完成multi/DNS销毁与join后，才报告ownedThreadsStopped。
    const std::lock_guard<std::mutex> lock(mutex);
    threadsJoined = true;
    UpdateCloseStatesLocked();
}

void RuntimeState::UpdateCloseStatesLocked()
{
    for (const auto& binding : bindings)
    {
        const std::lock_guard<std::mutex> lock(binding->closeRecord->mutex);
        auto& value = binding->closeRecord->value;
        value.closeRequested = binding->closing;
        value.ownedThreadsStopped = true;
        value.numUserAccesses = static_cast<std::uint64_t>(binding->numCallbacks) + binding->numPosts;
        value.numPendingCleanup = binding->bundle || binding->cleanupInFlight ? 1 : 0;
    }
    for (const auto& session : sessions)
    {
        const std::lock_guard<std::mutex> lock(session->closeRecord->mutex);
        auto& value = session->closeRecord->value;
        value.closeRequested = session->closing;
        value.ownedThreadsStopped = true;
        value.numPendingWork = session->value.numActiveTasks;
        value.numUserAccesses = 0;
        value.numPendingCleanup = 0;
        for (const auto& binding : bindings)
        {
            if (binding->session == session)
            {
                value.numUserAccesses += static_cast<std::uint64_t>(binding->numCallbacks) + binding->numPosts;
                value.numPendingCleanup += binding->bundle || binding->cleanupInFlight ? 1 : 0;
            }
        }
    }
    const std::lock_guard<std::mutex> lock(closeRecord->mutex);
    auto& value = closeRecord->value;
    value.closeRequested = closing;
    value.ownedThreadsStopped = threadsJoined;
    value.numPendingWork = tasks.size();
    value.numUserAccesses = 0;
    value.numPendingCleanup = 0;
    for (const auto& binding : bindings)
    {
        value.numUserAccesses += static_cast<std::uint64_t>(binding->numCallbacks) + binding->numPosts;
        value.numPendingCleanup += binding->bundle || binding->cleanupInFlight ? 1 : 0;
    }
}

void RuntimeState::PruneClosedLocked()
{
    bindings.erase(std::remove_if(bindings.begin(), bindings.end(), [](const std::shared_ptr<BindingRecord>& binding)
                                  {
                                      return binding->closing && !binding->bundle && !binding->cleanupInFlight && binding->numCallbacks == 0 && binding->numPosts == 0;
                                  }),
                   bindings.end());
    sessions.erase(std::remove_if(sessions.begin(), sessions.end(), [&](const std::shared_ptr<SessionRecord>& session)
                                  {
                                      return session->closing && session->value.numActiveTasks == 0 && std::none_of(bindings.begin(), bindings.end(), [&](const std::shared_ptr<BindingRecord>& binding)
                                                                                                                    {
                                                                                                                        return binding->session == session;
                                                                                                                    });
                                  }),
                   sessions.end());
}

void RuntimeState::NotifyLocked()
{
    changeVersion++;
    changed.notify_all();
}
} // namespace detail
} // namespace mapweaver
