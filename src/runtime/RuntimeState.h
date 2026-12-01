#pragma once

#include <mapweaver/Runtime.h>
#include <mapweaver/NotificationTicket.h>
#include "../budget/BudgetLedger.h"
#include "WorkScheduler.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace mapweaver
{
namespace detail
{
class RuntimeReaper;
class HttpTransport;
class HttpTrustStore;
struct HttpResponse;
class ProxyState;
struct SensitiveHttpForm;
struct PreparedScene;
struct SceneJob;

struct CloseRecord
{
    explicit CloseRecord(AllocationLease lease)
        : lease(std::move(lease))
    {
    }
    std::mutex mutex;
    CloseState value;
    AllocationLease lease;
};

struct CounterPool
{
    explicit CounterPool(const std::uint32_t limit)
        : limit(limit)
    {
    }
    std::atomic<std::uint32_t> used{0};
    const std::uint32_t limit;
};

struct CountLease
{
    explicit CountLease(std::shared_ptr<CounterPool> pool)
        : pool(std::move(pool))
    {
    }
    ~CountLease()
    {
        pool->used.fetch_sub(1);
    }
    std::shared_ptr<CounterPool> pool;
};

struct StopRecord
{
    std::atomic<StatusCode> reason{StatusCode::Ok};
};

struct PublicationGate
{
    bool eligible = true; // 只在所属Runtime控制锁中访问。
};

struct WorkContext
{
    std::shared_ptr<StopRecord> stop;
    std::chrono::steady_clock::time_point deadline;
    bool IsStopRequested() const noexcept;
    Status GetStopStatus() const;
};

struct OAuthRenewal;
struct WorkResult
{
    using CpuContinuation = std::function<WorkResult(const WorkContext&)>;
    using NetworkContinuation = std::function<Status(HttpTransport&, const WorkContext&, std::function<void(WorkResult)>)>;
    static WorkResult Failure(TaskOutcomeKind kind, Status status);
    CpuContinuation continueCpu;
    NetworkContinuation continueNetwork;
    TaskOutcomeKind kind = TaskOutcomeKind::None;
    Status completionStatus = Status::Error(StatusCode::InternalError, OperationStage::Processing, std::string());
    std::shared_ptr<const WmsSourceSnapshot> wmsSource;
    std::shared_ptr<const WmtsSourceSnapshot> wmtsSource;
    std::shared_ptr<const ArcGisSourceSnapshot> arcGisSource;
    std::shared_ptr<ConnectionAuthentication> authentication;
    std::shared_ptr<OAuthRenewal> oauthRenewal; ///< 仅在当前任务仍可发布时把候选令牌装回原连接身份。
    std::shared_ptr<const CrsSnapshot> crs;
    std::shared_ptr<const FrameSnapshot> frame;
    std::shared_ptr<const IdentifySnapshot> identify;
    std::shared_ptr<const BoundsSnapshot> bounds;
    std::shared_ptr<const ViewBoundsSnapshot> viewBounds;
    std::shared_ptr<const CrsCatalogSnapshot> crsCatalog;
    std::shared_ptr<const CrsMetadataSnapshot> crsMetadata;
};

// 后续CRS/HTTP/场景实现提交同一受控工作入口；不是公开任意代码执行或测试成功开关。
struct WorkRequest
{
    using NetworkStart = std::function<Status(HttpTransport&, const WorkContext&, std::function<void(WorkResult)>)>;
    TaskOutcomeKind kind = TaskOutcomeKind::None;
    WorkPriority priority = WorkPriority::CurrentView;
    WorkDomain domain = WorkDomain::Cpu;
    bool replacesMapIntent = false;
    std::shared_ptr<const FrameSnapshot> identifyFrame; // 入场时与本会话实际发布帧校验，不凭相同数值 ID。
    std::vector<std::shared_ptr<ConnectionAuthentication>> resourceIdentities; ///< 终态发布和身份撤销按同一把锁确定先后。
    std::function<WorkResult(const WorkContext&)> execute;
    NetworkStart startNetwork; // 仅控制域启动；完成先排入本域，捕获/原生清理后才退还节点。
    std::shared_ptr<SceneJob> sceneJob; // 仅入场期间绑定完整场景及真实任务/代身份。
    std::chrono::milliseconds browserWait{0}; ///< 仅 OAuth 登录在既有元数据总期限外额外预留明确的人机交互时间。
};

struct EventRecord
{
    AllocationLease lease;
    Notification notification;
    std::uint64_t sequence = 0;
    std::shared_ptr<PublicationGate> gate;
    bool belongsToMap = false;
    bool belongsToIdentify = false;
};

struct SessionRecord
{
    AllocationLease lease;
    std::shared_ptr<CountLease> count;
    SessionState value;
    std::uint32_t numCallbacks = 0;
    bool closing = false;
    bool registered = false;
    std::shared_ptr<CloseHandle> close;
    std::shared_ptr<CloseRecord> closeRecord;
    std::shared_ptr<const PreparedScene> scene;
    std::weak_ptr<const FrameSnapshot> publishedFrame;
    std::uint64_t currentIdentifyId = 0;
};

struct TaskRecord
{
    AllocationLease lease;
    std::uint64_t taskId = 0;
    std::shared_ptr<SessionRecord> session;
    std::shared_ptr<StopRecord> stop;
    std::shared_ptr<PublicationGate> gate;
    std::shared_ptr<EventRecord> event;
    WorkRequest request;
    TaskOutcome outcome;
    TaskState state = TaskState::Queued;
    std::chrono::steady_clock::time_point admitted;
    std::chrono::steady_clock::time_point deadline;
    std::chrono::steady_clock::time_point stageDeadline;
    bool terminal = false;
    bool running = false;
    bool networkActive = false;
    bool networkStartReturned = false;
    bool networkResultReady = false;
    WorkResult networkResult;
};

struct HandlerBundle
{
    std::shared_ptr<INotificationContext> context;
    NotificationHandler handler;
};

struct BindingRecord
{
    AllocationLease lease;
    std::shared_ptr<CountLease> count;
    std::uint64_t bindingId = 0;
    std::shared_ptr<SessionRecord> session;
    std::shared_ptr<HandlerBundle> bundle;
    std::shared_ptr<const EventRecord> latest;
    std::shared_ptr<CloseHandle> close;
    std::shared_ptr<CloseRecord> closeRecord;
    Status status = Status::Ok();
    std::uint64_t nextTicketId = 0;
    std::uint64_t queuedTicketId = 0;
    std::uint64_t lastDelivered = 0;
    std::uint32_t numPosts = 0;
    std::uint32_t numCallbacks = 0;
    bool closing = false;
    bool queued = false;
    bool cleanupInFlight = false;
    bool registered = false;
};

struct TicketState
{
    AllocationLease lease;
    std::shared_ptr<CountLease> count;
    std::weak_ptr<class RuntimeState> runtime;
    std::shared_ptr<const EventRecord> event;
    std::uint64_t bindingId = 0;
    std::uint64_t ticketId = 0;
    std::thread::id postingThread;
    std::atomic<bool> isPosting{true};
    std::atomic<bool> consumed{true}; // 共享控制块建成并正式提交后才允许消费。
};

class RuntimeState : public std::enable_shared_from_this<RuntimeState>
{
public:
    static Result<std::shared_ptr<RuntimeState>> Create(const RuntimeOptions& options);
    Result<std::shared_ptr<MapSession>> CreateMapSession();
    Result<std::shared_ptr<ArcGisOAuthLogin>> BeginArcGisOAuth(std::uint64_t sessionId, const ArcGisOAuthRegistration& registration);
    Result<std::shared_ptr<TaskHandle>> RefreshArcGisOAuth(std::uint64_t sessionId, const std::shared_ptr<ConnectionAuthentication>& identity);
    Result<std::shared_ptr<ConnectionAuthentication>> CreateConnectionAuthentication(const ConnectionAuthSpec& spec, const std::string& secret, std::shared_ptr<const ArcGisTokenInfo> token = {}, std::shared_ptr<ConnectionAuthentication> issueParent = {});
    Result<std::shared_ptr<TaskHandle>> AcquireArcGisToken(std::uint64_t sessionId, const ArcGisTokenRequest& request, const std::string& username, const std::string& password);
    Result<std::shared_ptr<TaskHandle>> ExchangeArcGisToken(std::uint64_t sessionId, const ArcGisFederationRequest& request, const std::shared_ptr<ConnectionAuthentication>& portal);
    Result<std::shared_ptr<ConnectionAuthentication>> CreateBasicConnectionAuthentication(const ConnectionAuthSpec& spec, const std::string& username, const std::string& password);
    Result<std::shared_ptr<TaskHandle>> Submit(std::uint64_t sessionId, WorkRequest request);
    Result<std::shared_ptr<TaskHandle>> ResolveCrs(std::uint64_t sessionId, const CrsDefinition& definition);
    Result<std::shared_ptr<TaskHandle>> ListCrs(std::uint64_t sessionId, const CrsCatalogQuery& query);
    Result<std::shared_ptr<TaskHandle>> InspectCrs(std::uint64_t sessionId, const CrsDefinition& definition);
    Result<std::shared_ptr<TaskHandle>> ResolveLayerBounds(std::uint64_t sessionId, const LayerBoundsSpec& spec);
    Result<std::shared_ptr<TaskHandle>> ResolveViewBounds(std::uint64_t sessionId, const ViewBoundsSpec& spec);
    Result<std::shared_ptr<TaskHandle>> DiscoverWms(std::uint64_t sessionId, const WmsConnectionSpec& connection);
    Result<std::shared_ptr<TaskHandle>> ApplyScene(std::uint64_t sessionId, const SceneSpec& sceneSpec, bool refresh = false);
    Result<std::shared_ptr<const LayerSource>> CreateLayerSource(const WmsLayerSelection& selection);
    Result<std::shared_ptr<const LayerSource>> CreateLayerSource(const XyzSourceSpec& spec);
    Result<std::shared_ptr<const LayerSource>> CreateLayerSource(const WmtsLayerSelection& selection);
    Result<std::shared_ptr<TaskHandle>> DiscoverWmts(std::uint64_t sessionId, const WmtsConnectionSpec& connection);
    Result<std::shared_ptr<const LayerSource>> CreateLayerSource(const ArcGisLayerSelection& selection);
    Result<std::shared_ptr<TaskHandle>> DiscoverArcGis(std::uint64_t sessionId, const ArcGisConnectionSpec& connection);
    Result<std::shared_ptr<TaskHandle>> Identify(std::uint64_t sessionId, const IdentifySpec& spec);
    Status SetProxyOptions(const ProxyOptions& proxyOptions);
    ProxyOptions GetProxyOptions() const;
    BudgetLedger GetBudgetLedger() const;
    Result<std::shared_ptr<NotificationBinding>> Bind(const std::shared_ptr<SessionRecord>& session, std::shared_ptr<INotificationContext> context, NotificationHandler handler);
    std::shared_ptr<CloseHandle> Close();
    std::shared_ptr<CloseHandle> CloseSession(const std::shared_ptr<SessionRecord>& session);
    std::shared_ptr<CloseHandle> CloseBinding(const std::shared_ptr<BindingRecord>& binding);
    SessionState GetSessionState(const std::shared_ptr<SessionRecord>& session) const;
    Status GetBindingStatus(const std::shared_ptr<BindingRecord>& binding) const;
    TaskState GetTaskState(const std::shared_ptr<TaskRecord>& task) const;
    Result<TaskOutcome> GetOutcome(const std::shared_ptr<TaskRecord>& task) const;
    Status Cancel(const std::shared_ptr<TaskRecord>& task);
    TicketResult ExecuteTicket(const std::shared_ptr<TicketState>& ticket) noexcept;
    TicketResult DiscardTicket(const std::shared_ptr<TicketState>& ticket) noexcept;

private:
    using CatalogConsumer = std::function<WorkResult(const HttpResponse&, const std::shared_ptr<const HttpTrustStore>&, std::uint64_t, const WorkContext&)>;
    Result<std::shared_ptr<TaskHandle>> ReadServiceCatalog(std::uint64_t sessionId, TaskOutcomeKind kind, const std::string& url, bool allowHttp, const std::shared_ptr<ConnectionAuthentication>& authentication, CatalogConsumer consume);
    friend class RuntimeReaper;
    RuntimeState(const RuntimeOptions& options, BudgetLedger ledger, AllocationLease lease);
    std::shared_ptr<CloseHandle> MakeCloseHandle(const AllocationLease& lease, std::shared_ptr<CloseRecord>& record);
    void StartThreads();
    void ControlLoop() noexcept;
    void CpuLoop() noexcept;
    void ThreadExited() noexcept;
    void JoinOwnedThreads();
    bool IsReadyToJoin() const;
    void UpdateCloseStatesLocked();
    void CloseSessionLocked(const std::shared_ptr<SessionRecord>& session);
    void FaultBindingLocked(const std::shared_ptr<BindingRecord>& binding, StatusCode code);
    void FinishLocked(const std::shared_ptr<TaskRecord>& task, WorkResult result);
    bool ContinueLocked(const std::shared_ptr<TaskRecord>& task, WorkResult& result);
    void StopTaskLocked(const std::shared_ptr<TaskRecord>& task, StatusCode code);
    void SweepDeadlinesLocked();
    std::chrono::steady_clock::time_point NextDeadlineLocked() const;
    std::shared_ptr<TaskRecord> TakeWorkLocked(WorkDomain domain);
    void RunWork(std::shared_ptr<TaskRecord> task) noexcept;
    void RunNetworkWork(std::shared_ptr<TaskRecord> task) noexcept;
    void QueueNetworkResult(const std::shared_ptr<TaskRecord>& task, WorkResult result);
    bool CompleteNetworkOne();
    void FinishCleanupLocked(const std::shared_ptr<TaskRecord>& task);
    bool PostOne();
    bool CleanupOne();
    bool IsEventEligibleLocked(const std::shared_ptr<BindingRecord>& binding, const std::shared_ptr<const EventRecord>& event) const;
    void PruneClosedLocked();
    void NotifyLocked();

    const RuntimeOptions options;
    BudgetLedger ledger;
    AllocationLease lease;
    mutable std::mutex mutex;
    std::shared_ptr<const void> ownerIdentity = std::make_shared<const int>(0);
    std::shared_ptr<std::mutex> authPublication = std::make_shared<std::mutex>();
    Result<std::shared_ptr<TaskHandle>> SubmitArcGisTokenForm(std::uint64_t sessionId, const std::string& endpoint, bool allowHttp, ArcGisTokenInfo info, std::vector<ResourceAccessScope> scopes, std::shared_ptr<const SensitiveHttpForm> form, std::shared_ptr<ConnectionAuthentication> portal);
    std::vector<std::weak_ptr<ConnectionAuthentication>> connectionIdentities; ///< 只为关闭时撤销，不作为共享账号库或秘密查找接口。
    std::condition_variable changed;
    WorkScheduler scheduler;
    std::shared_ptr<CounterPool> sessionQuota;
    std::shared_ptr<CounterPool> bindingQuota;
    std::shared_ptr<CounterPool> ticketQuota;
    std::vector<std::shared_ptr<SessionRecord>> sessions;
    std::vector<std::shared_ptr<BindingRecord>> bindings;
    std::vector<std::shared_ptr<TaskRecord>> tasks;
    std::vector<std::thread> threads;
    std::shared_ptr<HttpTransport> httpTransport;
    std::vector<std::function<bool()>> pendingBrowserReturns; ///< 仅控制线程访问，每项绑定一个已准入任务；完成、取消或超时后立即移除。
    std::mutex oauthRefreshAdmission; ///< 仅串行化续期任务的受理及同一任务句柄的共享，不持跨 HTTP。
    std::shared_ptr<ProxyState> proxyState;
    std::shared_ptr<CloseRecord> closeRecord;
    std::shared_ptr<CloseHandle> close;
    std::uint64_t lastSessionId = 0;
    std::uint64_t lastTaskId = 0;
    std::uint64_t lastBindingId = 0;
    std::uint64_t lastSourceId = 0;
    std::uint64_t lastInstanceId = 0;
    std::uint64_t lastEventSequence = 0;
    std::size_t numThreadsExited = 0;
    bool closing = false;
    bool startupComplete = false;
    bool threadsJoined = false;
    std::uint64_t changeVersion = 0;
};
} // namespace detail
} // namespace mapweaver
