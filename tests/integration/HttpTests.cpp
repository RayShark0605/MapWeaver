#include "../support/FixtureClient.h"
#include <openssl/ssl.h>
#include <curl/curl.h>
#include "http/NativeMemory.h"
#include <limits>
#include <array>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <vector>
#include "../support/ManualNotificationContext.h"
#include "../support/DnsBarrier.h"

extern "C"
{
extern decltype(::CRYPTO_malloc) MapWeaverPrivate_CRYPTO_malloc;
extern decltype(::CRYPTO_realloc) MapWeaverPrivate_CRYPTO_realloc;
}

using namespace mapweaver;
using namespace mapweaver_test;

namespace
{
class HostCurlScope
{
public:
    HostCurlScope()
    {
        REQUIRE(OPENSSL_init_ssl(OPENSSL_INIT_NO_ATEXIT | OPENSSL_INIT_NO_LOAD_CONFIG, nullptr) == 1);
#ifdef _WIN32
        const auto count = GetEnvironmentVariableW(L"SSLKEYLOGFILE", nullptr, 0);
        std::wstring savedKeylog(count, L'\0');
        if (count != 0)
        {
            REQUIRE(GetEnvironmentVariableW(L"SSLKEYLOGFILE", &savedKeylog[0], count) == count - 1);
            savedKeylog.pop_back();
        }
        REQUIRE(_wputenv_s(L"SSLKEYLOGFILE", L"") == 0);
#else
        const auto* keylog = std::getenv("SSLKEYLOGFILE");
        const std::string savedKeylog = keylog == nullptr ? std::string() : keylog;
        REQUIRE(unsetenv("SSLKEYLOGFILE") == 0);
#endif
        const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
        // 只使原始宿主参考库不导出秘密，产品仍面对正式夹具的陷阱环境。
#ifdef _WIN32
        REQUIRE(_wputenv_s(L"SSLKEYLOGFILE", savedKeylog.c_str()) == 0);
#else
        REQUIRE((savedKeylog.empty() ? unsetenv("SSLKEYLOGFILE") : setenv("SSLKEYLOGFILE", savedKeylog.c_str(), 1)) == 0);
#endif
        REQUIRE(initialized == CURLE_OK);
    }
    ~HostCurlScope()
    {
        curl_global_cleanup();
        OPENSSL_cleanup();
    }
};
void RunHostHttps(FixtureClient& client)
{
    auto request = client.Request("valid", "/ok");
    const auto easy = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>(curl_easy_init(), curl_easy_cleanup);
    REQUIRE(easy != nullptr);
    const auto& pem = request.trustStore->GetPem();
    curl_blob blob{const_cast<char*>(pem.data()), pem.size(), CURL_BLOB_NOCOPY};
    std::string body;
    const auto write = +[](char* bytes, const std::size_t size, const std::size_t count, void* pointer) noexcept -> std::size_t
    {
        if (size != 1 || count > 1024)
        {
            return 0;
        }
        try
        {
            static_cast<std::string*>(pointer)->append(bytes, count);
            return count;
        }
        catch (...)
        {
            return 0;
        }
    };
    REQUIRE(curl_easy_setopt(easy.get(), CURLOPT_URL, request.url.c_str()) == CURLE_OK);
    // 这个 easy 属于未适配的宿主参考库，仅验证共存。它须明确直连夹具，不能消耗留给产品测的诱饵代理请求。
    REQUIRE(curl_easy_setopt(easy.get(), CURLOPT_PROXY, "") == CURLE_OK);
    REQUIRE(curl_easy_setopt(easy.get(), CURLOPT_CAINFO_BLOB, &blob) == CURLE_OK);
    REQUIRE(curl_easy_setopt(easy.get(), CURLOPT_TIMEOUT_MS, 3000L) == CURLE_OK);
    REQUIRE(curl_easy_setopt(easy.get(), CURLOPT_NOSIGNAL, 1L) == CURLE_OK);
    REQUIRE(curl_easy_setopt(easy.get(), CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1) == CURLE_OK);
    REQUIRE(curl_easy_setopt(easy.get(), CURLOPT_WRITEFUNCTION, write) == CURLE_OK);
    REQUIRE(curl_easy_setopt(easy.get(), CURLOPT_WRITEDATA, &body) == CURLE_OK);
    REQUIRE(curl_easy_perform(easy.get()) == CURLE_OK);
    CHECK(body == "fixture-response");
}
} // namespace

TEST_CASE("HostHttpsBeforeAndAfterPrivateCore")
{
    const HostCurlScope host;
    FixtureClient client(BudgetLimits(), false);
    RunHostHttps(client);
    const auto created = detail::HttpTransport::Create(client.ledger, client.limits);
    REQUIRE(created.IsSuccess());
    client.transport = *created.GetValue();
    REQUIRE(client.Run(client.Request("valid", "/ok")).IsSuccess());
    RunHostHttps(client);
    client.transport->Close();
    CHECK(client.RequestCount("/ok") == 3);
}

TEST_CASE("PrivateCoreBeforeHostHttps")
{
    FixtureClient client;
    REQUIRE(client.Run(client.Request("valid", "/ok")).IsSuccess());
    const HostCurlScope host;
    RunHostHttps(client);
    REQUIRE(client.Run(client.Request("valid", "/ok")).IsSuccess());
    CHECK(client.RequestCount("/ok") == 3);
}

TEST_CASE("HostTlsInitializedBeforeCore")
{
    REQUIRE(OPENSSL_init_ssl(OPENSSL_INIT_NO_ATEXIT | OPENSSL_INIT_NO_LOAD_CONFIG, nullptr) == 1);
    struct HostCleanup
    {
        ~HostCleanup()
        {
            OPENSSL_cleanup();
        }
    } cleanup;
    const auto hostContext = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>(SSL_CTX_new(TLS_client_method()), SSL_CTX_free);
    REQUIRE(hostContext != nullptr);
    detail::BudgetLedger ledger(512ULL * 1024 * 1024);
    const auto created = detail::HttpTransport::Create(ledger, BudgetLimits());
    INFO("Backend status=" << static_cast<int>(created.GetStatus().GetCode()) << " " << created.GetStatus().GetDiagnostic());
    REQUIRE(created.IsSuccess());
}

TEST_CASE("HttpRejectsUnrepresentableNativeLimits")
{
    std::vector<BudgetLimits> invalid;
    if (std::numeric_limits<long>::max() < std::numeric_limits<std::int64_t>::max())
    {
        BudgetLimits connect;
        connect.connectTimeout = std::chrono::milliseconds(static_cast<std::int64_t>(std::numeric_limits<long>::max()) + 1);
        invalid.push_back(connect);
        BudgetLimits transfer;
        transfer.transferTimeout = connect.connectTimeout;
        invalid.push_back(transfer);
        BudgetLimits count;
        count.numTransfers = std::numeric_limits<std::uint32_t>::max();
        invalid.push_back(count);
    }
    BudgetLimits encoded;
    encoded.numEncodedBodyBytes = std::numeric_limits<std::uint64_t>::max();
    invalid.push_back(encoded);
    for (const auto& limits : invalid)
    {
        detail::BudgetLedger ledger(limits.numTotalBytes);
        const auto created = detail::HttpTransport::Create(ledger, limits);
        CHECK_FALSE(created.IsSuccess());
        CHECK(created.GetStatus().GetCode() == StatusCode::InvalidArgument);
    }
}

TEST_CASE("NativeReallocationChargesNewBlockToCurrentOwner")
{
    detail::BudgetLedger backendLedger(512ULL * 1024 * 1024);
    REQUIRE(detail::HttpTransport::Create(backendLedger, BudgetLimits()).IsSuccess());
    const std::uint64_t numOwnerBytes = 128 * 1024;
    detail::BudgetLedger first(numOwnerBytes);
    detail::BudgetLedger second(numOwnerBytes);
    const auto firstDomain = std::make_shared<detail::NativeMemoryDomain>(first);
    const auto secondDomain = std::make_shared<detail::NativeMemoryDomain>(second);
    std::unique_ptr<void, decltype(&detail::FreeNativeBytes)> memory(nullptr, detail::FreeNativeBytes);
    {
        const detail::NativeMemoryScope scope(firstDomain);
        memory.reset(MapWeaverPrivate_CRYPTO_malloc(128, __FILE__, __LINE__));
    }
    REQUIRE(memory != nullptr);
    static_cast<unsigned char*>(memory.get())[0] = 27;
    const auto pressure = first.TryReserve(numOwnerBytes - first.GetUsedBytes());
    REQUIRE(pressure.IsSuccess());
    void* replacement = nullptr;
    {
        const detail::NativeMemoryScope scope(secondDomain);
        replacement = MapWeaverPrivate_CRYPTO_realloc(memory.get(), 256, __FILE__, __LINE__);
    }
    REQUIRE(replacement != nullptr);
    (void)memory.release(); // 原生成功realloc已经释放旧物理块，不重复释放。
    memory.reset(replacement);
    CHECK(static_cast<const unsigned char*>(memory.get())[0] == 27);
    CHECK(first.GetUsedBytes() == pressure.GetValue()->GetNumBytes());
    CHECK(second.GetUsedBytes() >= 256);
    memory.reset();
    CHECK(second.GetUsedBytes() == 0);
}

TEST_CASE("ProcessCleanupExitsWithOriginalBudgetFullyReserved")
{
    // 先登记持有者，使其晚于私有后端销毁；覆盖进程退出时仍存活的合法租约。
    static detail::AllocationLease retainedPressure;
    FixtureClient client;
    REQUIRE(client.Run(client.Request("valid", "/ok")).IsSuccess());
    client.transport.reset();
    const auto pressure = client.ledger.TryReserve(client.limits.numTotalBytes - client.ledger.GetUsedBytes());
    REQUIRE(pressure.IsSuccess());
    retainedPressure = *pressure.GetValue();
    CHECK(client.ledger.GetUsedBytes() == client.limits.numTotalBytes);
}

TEST_CASE("QueuedCancelKeepsReasonAfterQueueTimeout")
{
    detail::BudgetLedger ledger(512ULL * 1024 * 1024);
    BudgetLimits limits;
    limits.queueTimeout = std::chrono::milliseconds(1);
    const auto created = detail::HttpTransport::Create(ledger, limits);
    REQUIRE(created.IsSuccess());
    const auto transport = *created.GetValue();
    const auto completed = std::make_shared<std::unique_ptr<Result<detail::HttpResponse>>>();
    detail::HttpRequest request;
    request.url = "http://never-requested.example.invalid/unused";
    request.allowHttp = true;
    request.sourceId = 1;
    request.numBodyBytes = 64;
    request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    const auto started = transport->Start(std::move(request), [completed](Result<detail::HttpResponse> response)
                                             {
                                                 completed->reset(new Result<detail::HttpResponse>(std::move(response)));
                                             });
    REQUIRE(started.IsSuccess());
    transport->Cancel(*started.GetValue());
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    transport->Poll();
    REQUIRE(*completed != nullptr);
    CHECK((*completed)->GetStatus().GetCode() == StatusCode::Canceled);
    CHECK(transport->IsIdle());
}

TEST_CASE("HostTlsRemainsUsableAfterCoreInitialization")
{
    detail::BudgetLedger ledger(512ULL * 1024 * 1024);
    const auto created = detail::HttpTransport::Create(ledger, BudgetLimits());
    REQUIRE(created.IsSuccess());
    const auto hostContext = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>(SSL_CTX_new(TLS_client_method()), SSL_CTX_free);
    REQUIRE(hostContext != nullptr);
}

TEST_CASE("StrictTlsNoFallback")
{
    FixtureClient client;
    const auto valid = client.Run(client.Request("valid", "/ok"));
    REQUIRE(valid.IsSuccess());
    CHECK(FixtureClient::Body(*valid.GetValue()) == "fixture-response");
    for (const auto* name : {"expired", "wrong-host", "missing-chain"})
    {
        const auto failed = client.Run(client.Request(name, "/ok"));
        CHECK_FALSE(failed.IsSuccess());
        CHECK(failed.GetStatus().GetCode() == StatusCode::TlsValidationFailed);
        CHECK(failed.GetStatus().GetDiagnostic().find("localhost") == std::string::npos);
    }
    CHECK_FALSE(client.Run(client.Request("valid", "/ok", "wrong")).IsSuccess());
    CHECK(client.RequestCount("/ok") == 1);
}

TEST_CASE("RedirectEveryHop")
{
    FixtureClient client;
    REQUIRE(client.Run(client.Request("http", "/redirect/4")).IsSuccess());
    CHECK_FALSE(client.Run(client.Request("http", "/redirect/5")).IsSuccess());
    CHECK_FALSE(client.Run(client.Request("http", "/loop")).IsSuccess());
    CHECK(client.RequestCount("/loop") <= 6);
    const auto declaredHttp = client.Run(client.Request("valid", "/downgrade"));
    REQUIRE(declaredHttp.IsSuccess());
    CHECK(declaredHttp.GetValue()->effectiveUrl == client.Url("http", "/ok"));
    CHECK(FixtureClient::Body(*declaredHttp.GetValue()) == "fixture-response");
    const auto secretRedirect = client.Run(client.Request("http", "/redirect-secret"));
    CHECK_FALSE(secretRedirect.IsSuccess());
    CHECK(secretRedirect.GetStatus().GetDiagnostic().find("fixture-secret-sentinel") == std::string::npos);
    CHECK(client.RequestCount("/ok") == 2);
}

TEST_CASE("MixedSchemeRedirectsKeepOriginalDeadline")
{
    FixtureClient client;
    const auto completed = client.Run(client.Request("valid", "/mixed-redirect/2"));
    REQUIRE(completed.IsSuccess());
    CHECK(completed.GetValue()->numRedirects == 3);
    CHECK(completed.GetValue()->effectiveUrl == client.Url("http", "/ok"));
    CHECK(FixtureClient::Body(*completed.GetValue()) == "fixture-response");
    CHECK(client.RequestCount("/mixed-redirect/2") == 1);
    CHECK(client.RequestCount("/mixed-redirect/1") == 1);
    CHECK(client.RequestCount("/mixed-redirect/0") == 1);
    CHECK(client.Run(client.Request("valid", "/mixed-redirect/6")).GetStatus().GetCode() == StatusCode::RedirectRejected);
    CHECK(client.RequestCount("/ok") == 1);
    // 两段分别小于700ms、累计超过原期限；错误地每跳重置700ms会请求最终端点并成功。
    const auto expired = client.Run(client.Request("valid", "/mixed-deadline-first", "trusted", std::chrono::milliseconds(700)));
    CHECK(expired.GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    CHECK(client.RequestCount("/mixed-deadline-first") == 1);
    CHECK(client.RequestCount("/mixed-deadline-second") == 1);
    CHECK(client.RequestCount("/mixed-deadline-finished") == 0);
}

TEST_CASE("EncodedDecodedLimits")
{
    BudgetLimits limits;
    limits.numEncodedBodyBytes = 1024;
    limits.numDecodedBodyBytes = 4096;
    limits.numMetadataBytes = 4096;
    limits.numImageBodyBytes = 4096;
    FixtureClient client(limits);
    CHECK_FALSE(client.Run(client.Request("http", "/encoded-large")).IsSuccess());
    CHECK_FALSE(client.Run(client.Request("http", "/unknown-length-large")).IsSuccess());
    CHECK_FALSE(client.Run(client.Request("http", "/gzip-large")).IsSuccess());
    const auto valid = client.Run(client.Request("http", "/gzip"));
    REQUIRE(valid.IsSuccess());
    CHECK(FixtureClient::Body(*valid.GetValue()) == "fixture-response");
}

TEST_CASE("AtMostOnePhysicalRetry")
{
    BudgetLimits limits;
    limits.retryJitter = std::chrono::milliseconds(0);
    FixtureClient client(limits);
    REQUIRE(client.Run(client.Request("http", "/retry-once")).IsSuccess());
    CHECK(client.RequestCount("/retry-once") == 2);
    const auto refused = client.Run(client.Request("http", "/retry-always"));
    CHECK_FALSE(refused.IsSuccess());
    CHECK(refused.GetStatus().GetCode() == StatusCode::HttpError);
    CHECK(refused.GetStatus().GetDiagnostic().find("503") != std::string::npos);
    CHECK(client.RequestCount("/retry-always") == 2);
    CHECK_FALSE(client.Run(client.Request("http", "/retry-too-late")).IsSuccess());
    CHECK(client.RequestCount("/retry-too-late") == 1);
    CHECK_FALSE(client.Run(client.Request("http", "/retry-after", "trusted", std::chrono::milliseconds(100))).IsSuccess());
    CHECK(client.RequestCount("/retry-after") == 1);
    const auto beforeWait = std::chrono::steady_clock::now();
    CHECK_FALSE(client.Run(client.Request("http", "/retry-after")).IsSuccess());
    CHECK(std::chrono::steady_clock::now() - beforeWait >= std::chrono::seconds(1));
    CHECK(client.RequestCount("/retry-after") == 3);
    CHECK_FALSE(client.Run(client.Request("http", "/drop")).IsSuccess());
    CHECK(client.RequestCount("/drop") == 2);
}

TEST_CASE("UnknownLengthTruncationAndDeadline")
{
    FixtureClient client;
    const auto unknown = client.Run(client.Request("http", "/unknown-length"));
    REQUIRE(unknown.IsSuccess());
    CHECK(FixtureClient::Body(*unknown.GetValue()) == "fixture-response");
    CHECK_FALSE(client.Run(client.Request("http", "/truncated")).IsSuccess());
    const auto slow = client.Run(client.Request("http", "/slow", "trusted", std::chrono::milliseconds(100)));
    REQUIRE_FALSE(slow.IsSuccess());
    CHECK(slow.GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    CHECK(client.RequestCount("/slow") == 1);
}

TEST_CASE("InterimResponseDoesNotDefineFinalBodyMetadata")
{
    FixtureClient client;
    const auto response = client.Run(client.Request("http", "/interim-headers"));
    REQUIRE(response.IsSuccess());
    CHECK(FixtureClient::Body(*response.GetValue()) == "fixture-response");
    CHECK_FALSE(response.GetValue()->noStore);
    CHECK(client.RequestCount("/interim-headers") == 1);
}

TEST_CASE("CancelCloseAndRetainedBody")
{
    FixtureClient client;
    const auto retained = client.Run(client.Request("valid", "/ok"));
    REQUIRE(retained.IsSuccess());
    const auto canceled = std::make_shared<std::unique_ptr<Result<detail::HttpResponse>>>();
    const auto started = client.transport->Start(client.Request("http", "/slow"), [canceled](Result<detail::HttpResponse> response)
                                                 {
                                                     canceled->reset(new Result<detail::HttpResponse>(std::move(response)));
                                                 });
    REQUIRE(started.IsSuccess());
    client.transport->Poll();
    client.transport->Cancel(*started.GetValue());
    REQUIRE(WaitFor([&]
                    {
                        client.transport->Poll();
                        return *canceled != nullptr;
                    }));
    CHECK((*canceled)->GetStatus().GetCode() == StatusCode::Canceled);
    client.transport->Close();
    REQUIRE(WaitFor([&]
                    {
                        client.transport->Poll();
                        return client.transport->IsIdle();
                    }));
    CHECK(FixtureClient::Body(*retained.GetValue()) == "fixture-response");
}

namespace
{
struct HttpStageObservation
{
    std::mutex mutex;
    std::unique_ptr<Result<detail::HttpResponse>> response;
};
detail::WorkRequest NetworkStage(detail::HttpRequest httpRequest, std::shared_ptr<HttpStageObservation> observation)
{
    detail::WorkRequest work;
    work.kind = TaskOutcomeKind::WmsSource;
    work.domain = detail::WorkDomain::Control;
    work.startNetwork = [request = std::move(httpRequest), observation](detail::HttpTransport& transport, const detail::WorkContext& context, std::function<void(detail::WorkResult)> complete) mutable
    {
        request.stop = context.stop;
        request.deadline = std::min(request.deadline, context.deadline);
        const auto started = transport.Start(std::move(request), [observation, complete = std::move(complete)](Result<detail::HttpResponse> response)
                                             {
                                                 const auto status = response.IsSuccess() ? Status::Error(StatusCode::UnsupportedInput, OperationStage::Processing, "Transport stage has no WMS document") : response.GetStatus();
                                                 {
                                                     const std::lock_guard<std::mutex> lock(observation->mutex);
                                                     observation->response.reset(new Result<detail::HttpResponse>(std::move(response)));
                                                 }
                                                 // 测试没有能力解析器/来源对象，不把传输成功伪装为发现成功。
                                                 complete(detail::WorkResult::Failure(TaskOutcomeKind::WmsSource, status));
                                             });
        return started.IsSuccess() ? Status::Ok() : started.GetStatus();
    };
    return work;
}
detail::HttpRequest RuntimeRequest(FixtureClient& client, RuntimeFixture& runtime, const std::string& route)
{
    auto request = client.Request("valid", route);
    ResourceLocations locations;
    locations.resourceDirectory = client.metadata.at("resources").at("trusted").get<std::string>();
    const auto trust = detail::HttpTrustStore::Open(locations, runtime.state->GetBudgetLedger());
    REQUIRE(trust.IsSuccess());
    request.trustStore = *trust.GetValue();
    return request;
}
} // namespace

TEST_CASE("RuntimeNetworkStageUsesOwnedControlAndCloses")
{
    FixtureClient client(BudgetLimits(), false);
    RuntimeFixture runtime;
    const auto observation = std::make_shared<HttpStageObservation>();
    const auto submitted = runtime.Submit(NetworkStage(RuntimeRequest(client, runtime, "/ok"), observation));
    REQUIRE(submitted.IsSuccess());
    const auto task = *submitted.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return task->GetOutcome().IsSuccess();
                    }));
    CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::UnsupportedInput);
    const auto close = runtime.state->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    const std::lock_guard<std::mutex> lock(observation->mutex);
    REQUIRE(observation->response != nullptr);
    REQUIRE(observation->response->IsSuccess());
    CHECK(FixtureClient::Body(*observation->response->GetValue()) == "fixture-response");
    CHECK(client.RequestCount("/ok") == 1);
}

TEST_CASE("RuntimeNetworkCancelDoesNotWaitForSlowResponse")
{
    FixtureClient client(BudgetLimits(), false);
    RuntimeFixture runtime;
    const auto observation = std::make_shared<HttpStageObservation>();
    const auto submitted = runtime.Submit(NetworkStage(RuntimeRequest(client, runtime, "/slow"), observation));
    REQUIRE(submitted.IsSuccess());
    const auto task = *submitted.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return client.RequestCount("/slow") == 1;
                    }));
    REQUIRE(task->Cancel().IsSuccess());
    REQUIRE(task->GetOutcome().IsSuccess());
    CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::Canceled);
    const auto start = std::chrono::steady_clock::now();
    const auto close = runtime.state->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
    const std::lock_guard<std::mutex> lock(observation->mutex);
    REQUIRE(observation->response != nullptr);
    CHECK(observation->response->GetStatus().GetCode() == StatusCode::Canceled);
}

TEST_CASE("RuntimeNetworkCompletionExceptionCannotOrphanWork")
{
    FixtureClient client(BudgetLimits(), false);
    RuntimeFixture runtime;
    const auto entered = std::make_shared<std::atomic<bool>>(false);
    detail::WorkRequest work;
    work.kind = TaskOutcomeKind::WmsSource;
    work.domain = detail::WorkDomain::Control;
    work.startNetwork = [request = RuntimeRequest(client, runtime, "/ok"), entered](detail::HttpTransport& transport, const detail::WorkContext& context, std::function<void(detail::WorkResult)>) mutable
    {
        request.stop = context.stop;
        request.deadline = context.deadline;
        const auto started = transport.Start(std::move(request), [entered](Result<detail::HttpResponse>)
                                             {
                                                 entered->store(true);
                                                 throw std::runtime_error("Internal completion failure");
                                             });
        return started.IsSuccess() ? Status::Ok() : started.GetStatus();
    };
    const auto submitted = runtime.Submit(std::move(work));
    REQUIRE(submitted.IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        return entered->load();
                    }));
    const auto close = runtime.state->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    REQUIRE((*submitted.GetValue())->GetOutcome().IsSuccess());
    CHECK((*submitted.GetValue())->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::Canceled);
}

TEST_CASE("RuntimeDnsCloseWaitsForRealResolverJoin")
{
    FixtureClient client(BudgetLimits(), false);
    RuntimeFixture runtime;
    DnsBarrier barrier; // 断言失败时先打开原生解析屏障，再销毁运行时夹具。
    auto request = RuntimeRequest(client, runtime, "/ok");
    const auto logicalDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    request.deadline = logicalDeadline;
    request.url = client.Url("http", "/ok");
    request.url.replace(request.url.find("localhost"), 9, "held-dns.example.invalid");
    request.allowHttp = true;
    const auto observation = std::make_shared<HttpStageObservation>();
    const auto submitted = runtime.Submit(NetworkStage(std::move(request), observation));
    REQUIRE(submitted.IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        return barrier.HasEntered();
                    }));
    const auto pendingBytes = runtime.state->GetBudgetLedger().GetUsedBytes();
    CHECK(pendingBytes >= 1024 * 1024);
    CHECK(barrier.GetMaximumStackBytes() > 0);
    CHECK(barrier.GetMaximumStackBytes() <= 1024 * 1024);
    const auto beforeClose = std::chrono::steady_clock::now();
    const auto close = runtime.state->Close();
    CHECK(std::chrono::steady_clock::now() - beforeClose < std::chrono::seconds(1));
    CHECK_FALSE(close->GetState().IsQuiescent());
    const auto task = *submitted.GetValue();
    REQUIRE(task->GetOutcome().IsSuccess());
    CHECK(task->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::Canceled);
    std::this_thread::sleep_until(logicalDeadline + std::chrono::milliseconds(20));
    CHECK_FALSE(close->GetState().IsQuiescent());
    barrier.Release();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(runtime.state->GetBudgetLedger().GetUsedBytes() < pendingBytes);
    CHECK(client.RequestCount("/ok") == 0);
    const std::lock_guard<std::mutex> lock(observation->mutex);
    REQUIRE(observation->response != nullptr);
    CHECK(observation->response->GetStatus().GetCode() == StatusCode::Canceled);
}

TEST_CASE("SmallBodyLimitDoesNotShrinkCertificateChain")
{
    FixtureClient client;
    auto request = client.Request("valid", "/ok");
    request.numBodyBytes = 64;
    const auto response = client.Run(std::move(request));
    REQUIRE(response.IsSuccess());
    CHECK(FixtureClient::Body(*response.GetValue()) == "fixture-response");
}

TEST_CASE("HeldDnsDoesNotDelayUnrelatedTransferRetirement")
{
    FixtureClient client;
    DnsBarrier barrier;
    using ResponseSlot = std::unique_ptr<Result<detail::HttpResponse>>;
    const auto responses = std::make_shared<std::array<ResponseSlot, 2>>();
    auto held = client.Request("http", "/ok");
    held.url.replace(held.url.find("localhost"), 9, "held-dns.example.invalid");
    const auto started = client.transport->Start(std::move(held), [responses](Result<detail::HttpResponse> response)
                                                 {
                                                     (*responses)[0].reset(new Result<detail::HttpResponse>(std::move(response)));
                                                 });
    REQUIRE(started.IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        client.transport->Poll();
                        return barrier.HasEntered();
                    }));
    auto normal = client.Request("valid", "/ok");
    normal.sourceId = 2;
    REQUIRE(client.transport->Start(std::move(normal), [responses](Result<detail::HttpResponse> response)
                                      {
                                          (*responses)[1].reset(new Result<detail::HttpResponse>(std::move(response)));
                                      }).IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        client.transport->Poll();
                        return (*responses)[1] != nullptr;
                    }));
    REQUIRE((*responses)[1]->IsSuccess());
    CHECK(FixtureClient::Body(*(*responses)[1]->GetValue()) == "fixture-response");
    CHECK((*responses)[0] == nullptr);
    client.transport->Cancel(*started.GetValue());
    client.transport->Poll();
    CHECK((*responses)[0] == nullptr);
    barrier.Release();
    REQUIRE(WaitFor([&]
                    {
                        client.transport->Poll();
                        return client.transport->IsIdle();
                    }));
    REQUIRE((*responses)[0] != nullptr);
    CHECK((*responses)[0]->GetStatus().GetCode() == StatusCode::Canceled);
    CHECK(client.RequestCount("/ok") == 1);
}

TEST_CASE("PhysicalSlotsRespectSourceAndQueueDeadline")
{
    BudgetLimits limits;
    limits.numTransfers = 2;
    limits.numSourceTransfers = 1;
    limits.queueTimeout = std::chrono::milliseconds(50);
    limits.numAutomaticRetries = 0;
    FixtureClient client(limits);
    using ResponseSlot = std::unique_ptr<Result<detail::HttpResponse>>;
    const auto responses = std::make_shared<std::array<ResponseSlot, 3>>();
    std::array<detail::TransferId, 3> identities{};
    for (std::size_t index = 0; index < identities.size(); index++)
    {
        auto request = client.Request("http", "/slow");
        request.sourceId = index == 2 ? 2 : 1;
        const auto started = client.transport->Start(std::move(request), [responses, index](Result<detail::HttpResponse> response)
                                                     {
                                                         (*responses)[index].reset(new Result<detail::HttpResponse>(std::move(response)));
                                                     });
        REQUIRE(started.IsSuccess());
        identities[index] = *started.GetValue();
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(400);
    while (!(*responses)[1] && std::chrono::steady_clock::now() < deadline)
    {
        client.transport->Poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE((*responses)[1] != nullptr);
    CHECK((*responses)[1]->GetStatus().GetCode() == StatusCode::DeadlineExceeded);
    while (client.RequestCount("/slow") < 2 && std::chrono::steady_clock::now() < deadline)
    {
        client.transport->Poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(client.RequestCount("/slow") == 2); // 同一Host的独立来源各占自己的桶，不增加隐藏Host队列。
    for (const auto identity : identities)
    {
        client.transport->Cancel(identity);
    }
    REQUIRE(WaitFor([&]
                    {
                        client.transport->Poll();
                        return client.transport->IsIdle();
                    }));
}

TEST_CASE("NativeInitializationAdmissionFailureDoesNotPoisonLaterRuntime")
{
    detail::BudgetLedger limited(2ULL * 1024 * 1024);
    const auto rejected = detail::HttpTransport::Create(limited, BudgetLimits());
    CHECK_FALSE(rejected.IsSuccess());
    CHECK(rejected.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(limited.GetUsedBytes() == 0);
    FixtureClient client;
    REQUIRE(client.Run(client.Request("valid", "/ok")).IsSuccess());
}

TEST_CASE("NativeInitializationPreflightBoundaryKeepsLaterRuntimeUsable")
{
    const BudgetLimits limits;
    const auto numLimitBytes = 8ULL * 1024 * 1024 + 32768 + static_cast<std::uint64_t>(limits.numTasks) * 1024;
    detail::BudgetLedger limited(numLimitBytes);
    {
        const auto first = detail::HttpTransport::Create(limited, limits);
        INFO("first native initialization status=" << static_cast<int>(first.GetStatus().GetCode()));
        CHECK((first.IsSuccess() || first.GetStatus().GetCode() == StatusCode::ResourceExhausted));
        CHECK(limited.GetUsedBytes() <= numLimitBytes);
        if (first.IsSuccess())
        {
            (*first.GetValue())->Close();
            REQUIRE(WaitFor([&]
                            {
                                (*first.GetValue())->Poll();
                                return (*first.GetValue())->IsIdle();
                            }));
        }
    }
    // CTest为本例建立独立进程；小预算尝试不能使后续足额域永久失去真实HTTPS能力。
    FixtureClient client;
    const auto response = client.Run(client.Request("valid", "/ok"));
    REQUIRE(response.IsSuccess());
    CHECK(FixtureClient::Body(*response.GetValue()) == "fixture-response");
    CHECK(client.RequestCount("/ok") == 1);
}

TEST_CASE("HttpRecordAdmissionCoversWorstCaseRedirectMetadata")
{
    FixtureClient client;
    auto request = client.Request("http", "/ok");
    const auto retainedTrust = request.trustStore;
    const auto pressure = client.ledger.TryReserve(client.limits.numTotalBytes - client.ledger.GetUsedBytes() - 512 * 1024);
    REQUIRE(pressure.IsSuccess());
    const auto before = client.ledger.GetUsedBytes();
    const auto started = client.transport->Start(std::move(request), [](Result<detail::HttpResponse>)
                                                 {
                                                 });
    CHECK_FALSE(started.IsSuccess());
    CHECK(started.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(client.ledger.GetUsedBytes() == before);
    CHECK(client.RequestCount("/ok") == 0);
}

TEST_CASE("NativeResolverBudgetFailureIsTypedAndReturnsOwnership")
{
    FixtureClient client;
    DnsBarrier barrier;
    barrier.Release();
    auto request = client.Request("http", "/ok");
    request.url.replace(request.url.find("localhost"), 9, "held-dns.example.invalid");
    const auto retainedTrust = request.trustStore;
    const auto pressure = client.ledger.TryReserve(client.limits.numTotalBytes - client.ledger.GetUsedBytes() - 2 * 1024 * 1024 - 512 * 1024);
    REQUIRE(pressure.IsSuccess());
    const auto before = client.ledger.GetUsedBytes();
    const auto response = client.Run(std::move(request));
    REQUIRE_FALSE(response.IsSuccess());
    CHECK(response.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK_FALSE(barrier.HasEntered());
    CHECK(client.RequestCount("/ok") == 0);
    client.transport.reset();
    CHECK(client.ledger.GetUsedBytes() < before);
}

TEST_CASE("VerifiedTrustAndRetainedBodyDoNotBorrowMutableFilesOrTransport")
{
    FixtureClient client;
    auto original = client.Request("valid", "/ok");
    REQUIRE(client.Run(client.Request("http", "/replace-ca")).IsSuccess());
    auto response = client.Run(std::move(original));
    REQUIRE(response.IsSuccess());
    auto body = response.GetValue()->body;
    response = Result<detail::HttpResponse>::Failure(Status::Error(StatusCode::Closed, OperationStage::Shutdown, std::string()));
    ResourceLocations locations;
    locations.resourceDirectory = client.metadata.at("resources").at("trusted").get<std::string>();
    const auto changed = detail::HttpTrustStore::Open(locations, client.ledger);
    CHECK_FALSE(changed.IsSuccess());
    CHECK(changed.GetStatus().GetCode() == StatusCode::ResourceIntegrityMismatch);
    client.transport.reset();
    const auto retainedBytes = client.ledger.GetUsedBytes();
    REQUIRE(body != nullptr);
    CHECK(std::string(reinterpret_cast<const char*>(body->GetData()), body->GetNumBytes()) == "fixture-response");
    body.reset();
    CHECK(retainedBytes - client.ledger.GetUsedBytes() >= 2ULL * 1024 * 1024);
}

TEST_CASE("RuntimeTlsHandshakeCloseReleasesRealSocketAndOwnedState")
{
    FixtureClient client(BudgetLimits(), false);
    RuntimeFixture runtime;
    const auto observation = std::make_shared<HttpStageObservation>();
    auto request = RuntimeRequest(client, runtime, "/ok");
    request.url = client.Url("stalled-tls", "/ok");
    const auto submitted = runtime.Submit(NetworkStage(std::move(request), observation));
    REQUIRE(submitted.IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        return client.RequestCount("/tls-handshake") == 1;
                    }));
    const auto close = runtime.state->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    REQUIRE(WaitFor([&]
                    {
                        return client.RequestCount("/tls-peer-closed") == 1;
                    }));
    CHECK((*submitted.GetValue())->GetOutcome().GetValue()->GetCompletionStatus().GetCode() == StatusCode::Canceled);
    const std::lock_guard<std::mutex> lock(observation->mutex);
    REQUIRE(observation->response != nullptr);
    CHECK(observation->response->GetStatus().GetCode() == StatusCode::Canceled);
}

TEST_CASE("ConcurrentRuntimesKeepIndependentNativeOwners")
{
    FixtureClient client(BudgetLimits(), false);
    RuntimeFixture first;
    RuntimeFixture second;
    const auto firstObservation = std::make_shared<HttpStageObservation>();
    const auto secondObservation = std::make_shared<HttpStageObservation>();
    const auto firstTask = first.Submit(NetworkStage(RuntimeRequest(client, first, "/ok"), firstObservation));
    const auto secondTask = second.Submit(NetworkStage(RuntimeRequest(client, second, "/ok"), secondObservation));
    REQUIRE(firstTask.IsSuccess());
    REQUIRE(secondTask.IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        return (*firstTask.GetValue())->GetOutcome().IsSuccess() && (*secondTask.GetValue())->GetOutcome().IsSuccess();
                    }));
    const auto firstClose = first.state->Close();
    REQUIRE(WaitFor([&]
                    {
                        return firstClose->GetState().IsQuiescent();
                    }));
    const auto laterObservation = std::make_shared<HttpStageObservation>();
    const auto laterTask = second.Submit(NetworkStage(RuntimeRequest(client, second, "/ok"), laterObservation));
    REQUIRE(laterTask.IsSuccess());
    REQUIRE(WaitFor([&]
                    {
                        return (*laterTask.GetValue())->GetOutcome().IsSuccess();
                    }));
    const auto secondClose = second.state->Close();
    REQUIRE(WaitFor([&]
                    {
                        return secondClose->GetState().IsQuiescent();
                    }));
    for (const auto& observation : {firstObservation, secondObservation, laterObservation})
    {
        const std::lock_guard<std::mutex> lock(observation->mutex);
        REQUIRE(observation->response != nullptr);
        REQUIRE(observation->response->IsSuccess());
        CHECK(FixtureClient::Body(*observation->response->GetValue()) == "fixture-response");
    }
    CHECK(client.RequestCount("/ok") == 3);
}
