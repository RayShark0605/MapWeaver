#ifdef _WIN32
#define NOMINMAX
#endif
#include "HttpTransport.h"
#include "ConnectionAuth.h"
#include "HttpDeadline.h"
#include "NativeMemory.h"
#include "UrlPolicy.h"
#include "SignedImageReference.h"
#include "ProxyState.h"
#include "SystemProxy.h"
#include "../runtime/RuntimeState.h"

#include <curl/curl.h>
#include <openssl/ssl.h>
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

namespace mapweaver
{
namespace detail
{
namespace
{
Status HttpFailure(const StatusCode code, const long httpStatus = 0)
{
    if (code == StatusCode::CredentialExpired)
    {
        return Status::Error(code, OperationStage::Processing, "资源令牌已到期，请重新登录");
    }
    if (code == StatusCode::OriginAuthenticationFailed || code == StatusCode::CredentialTargetRejected || code == StatusCode::CredentialRevoked)
    {
        return Status::Error(code, OperationStage::Processing, code == StatusCode::OriginAuthenticationFailed ? "源站未接受此连接的身份或操作权限" : code == StatusCode::CredentialTargetRejected ? "此连接未授权向当前操作地址发送凭据" : "此连接身份已撤销");
    }
    if (code == StatusCode::ProxyAuthenticationFailed)
    {
        return Status::Error(code, OperationStage::Processing, "Proxy authentication was rejected; check the proxy username and password");
    }
    if (code == StatusCode::ProxyResolutionFailed || code == StatusCode::ProxyConnectionFailed)
    {
        return Status::Error(code, OperationStage::Processing, code == StatusCode::ProxyResolutionFailed ? "System proxy configuration could not be resolved" : "The configured proxy could not be reached; direct fallback was not attempted");
    }
    if (code == StatusCode::HttpError && httpStatus >= 100 && httpStatus <= 599)
    {
        return Status::Error(code, OperationStage::Processing, "HTTP response status " + std::to_string(httpStatus));
    }
    return Status::Error(code, OperationStage::Processing, "Bounded HTTP operation did not complete successfully");
}
std::string Trim(std::string text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}
std::string Lower(std::string text)
{
    for (auto& character : text)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character + 'a' - 'A');
        }
    }
    return text;
}
voidpf InflateAllocate(voidpf, const uInt count, const uInt size) noexcept
{
    return size != 0 && count > std::numeric_limits<std::size_t>::max() / size ? nullptr : AllocateNativeBytes(static_cast<std::size_t>(count) * size);
}
void InflateFree(voidpf, voidpf memory) noexcept
{
    FreeNativeBytes(memory);
}
} // namespace

struct HttpTransport::Impl
{
    struct Transfer
    {
        Transfer(BudgetLedger ledger, AllocationLease lease, HttpRequest request, HttpCompletion completion, ValidatedUrl url, const TransferId id)
            : lease(std::move(lease)), request(std::move(request)), completion(std::move(completion)), url(std::move(url)), id(id), body(std::make_shared<HttpBody>(ledger, this->lease, this->request.form || this->request.sensitiveResponseBody)), nativeTag{this, std::make_shared<NativeDnsCounter>(this->lease)}
        {
            visited.push_back(this->url.value);
        }
        ~Transfer()
        {
            if (inflaterInitialized)
            {
                inflateEnd(&inflater);
            }
            if (easy != nullptr)
            {
                curl_easy_cleanup(easy);
            }
        }
        AllocationLease lease;
        HttpRequest request;
        HttpCompletion completion;
        ValidatedUrl url;
        const TransferId id;
        std::vector<std::string> visited;
        std::shared_ptr<HttpBody> body;
        NativeTransferTag nativeTag;
        CURL* easy = nullptr;
        std::string resourceHeader;
        curl_slist resourceHeaderNode{};
        BasicOffer basicOffer;
        bool basicAnswered = false, needsBasic = false;
        bool resourceIdentitySent = false;
        std::vector<std::string> challenges;
        bool challengeOverflow = false;
        std::uint64_t numEncodedBytes = 0;
        std::uint64_t numEncodedLimit = 0;
        std::uint64_t numHeaderBytes = 0;
        std::uint64_t numBodyLimit = 0;
        bool exceededBodyLimit = false;
        std::uint32_t numAttempts = 1;
        std::uint32_t numRedirects = 0;
        long statusCode = 0;
        std::string location;
        std::string encoding;
        std::string contentType;
        std::vector<std::string> wmsDimensionWarnings;
        bool incompleteDimensionWarnings = false;
        std::string retryAfter;
        std::shared_ptr<const ProxyConfiguration> proxyConfiguration;
        SystemProxyConfig systemConfig;
        std::shared_ptr<SystemProxyResolution> proxyResolution;
        ProxyOptions activeProxy;
        std::string proxyResolvedUrl;
        bool systemConfigCaptured = false;
        bool retryAfterSeen = false;
        bool invalidRetryAfter = false;
        bool noStore = false;
        bool retiring = false;
        StatusCode failure = StatusCode::Ok;
        std::chrono::steady_clock::time_point readyAt{};
        std::chrono::steady_clock::time_point queueDeadline{};
        z_stream inflater{};
        bool inflaterInitialized = false;
        bool streamEnded = false;
        int windowBits = 0;
    };
    Impl(BudgetLedger ledger, BudgetLimits limits, AllocationLease lease, std::shared_ptr<ProxyState> proxyState)
        : ledger(std::move(ledger)), limits(std::move(limits)), lease(std::move(lease)), domain(std::make_shared<NativeMemoryDomain>(this->ledger)), ownerThread(std::this_thread::get_id()), proxyState(std::move(proxyState))
    {
    }
    ~Impl()
    {
        const NativeMemoryScope scope(domain);
        for (auto& transfer : transfers)
        {
            RemoveEasy(*transfer);
        }
        transfers.clear();
        if (multi != nullptr)
        {
            curl_multi_cleanup(multi); // 独立收尾域执行QUICK_EXIT=0的真实DNS join。
        }
        StopNativeThreadState(domain);
    }
    void RemoveEasy(Transfer& transfer)
    {
        if (transfer.easy != nullptr)
        {
            curl_multi_remove_handle(multi, transfer.easy);
            curl_easy_cleanup(transfer.easy);
            transfer.easy = nullptr;
        }
        transfer.resourceHeaderNode = {};
        ClearSecret(transfer.resourceHeader);
        if (transfer.inflaterInitialized)
        {
            inflateEnd(&transfer.inflater);
            transfer.inflaterInitialized = false;
        }
    }
    static int Progress(void* pointer, curl_off_t, curl_off_t, curl_off_t, curl_off_t) noexcept
    {
        auto& transfer = *static_cast<Transfer*>(pointer);
        if (transfer.request.issueParent && (transfer.request.issueParent->IsRevoked() || (!transfer.request.usesOAuthRefreshGrant && transfer.request.issueParent->IsExpired())))
        {
            transfer.failure = transfer.request.issueParent->IsRevoked() ? StatusCode::CredentialRevoked : StatusCode::CredentialExpired;
        }
        if (transfer.request.authentication && transfer.request.authentication->IsRevoked())
        {
            transfer.failure = StatusCode::CredentialRevoked;
        }
        if (transfer.request.stop && transfer.request.stop->reason.load() != StatusCode::Ok)
        {
            transfer.failure = transfer.request.stop->reason.load();
        }
        if (transfer.failure == StatusCode::Ok && std::chrono::steady_clock::now() >= transfer.request.deadline)
        {
            transfer.failure = StatusCode::DeadlineExceeded;
        }
        return transfer.failure == StatusCode::Ok ? 0 : 1;
    }
    static void ClearHeaderFields(Transfer& transfer) noexcept
    {
        transfer.location.clear();
        transfer.encoding.clear();
        transfer.contentType.clear();
        transfer.challenges.clear();
        transfer.challengeOverflow = false;
        transfer.wmsDimensionWarnings.clear();
        transfer.incompleteDimensionWarnings = false;
        transfer.retryAfter.clear();
        transfer.retryAfterSeen = false;
        transfer.invalidRetryAfter = false;
        transfer.noStore = false;
    }
    static std::size_t Header(char* bytes, const std::size_t size, const std::size_t count, void* pointer) noexcept
    {
        auto& transfer = *static_cast<Transfer*>(pointer);
        if (size != 0 && count > std::numeric_limits<std::size_t>::max() / size)
        {
            transfer.failure = StatusCode::ResourceExhausted;
            return 0;
        }
        const auto numBytes = size * count;
        if (numBytes > 65536 - transfer.numHeaderBytes)
        {
            transfer.failure = StatusCode::ResourceExhausted;
            return 0;
        }
        transfer.numHeaderBytes += numBytes;
        try
        {
            const std::string line(bytes, numBytes);
            if (line.compare(0, 5, "HTTP/") == 0)
            {
                const auto position = line.find(' ');
                if (position == std::string::npos || position + 3 >= line.size())
                {
                    transfer.failure = StatusCode::TransportError;
                    return 0;
                }
                transfer.statusCode = 0;
                for (std::size_t index = position + 1; index < position + 4; index++)
                {
                    if (line[index] < '0' || line[index] > '9')
                    {
                        transfer.failure = StatusCode::TransportError;
                        return 0;
                    }
                    transfer.statusCode = transfer.statusCode * 10 + line[index] - '0';
                }
                ClearHeaderFields(transfer); // 信息响应不定义最终响应元数据；累计头部字节不重置。
                return numBytes;
            }
            const auto colon = line.find(':');
            if (colon == std::string::npos)
            {
                return numBytes;
            }
            const auto name = Lower(line.substr(0, colon));
            const auto value = Trim(line.substr(colon + 1));
            if (name == "location" && !transfer.request.signedImage)
            {
                if (!transfer.location.empty())
                {
                    transfer.failure = StatusCode::RedirectRejected;
                    return 0;
                }
                transfer.location = value;
            }
            else if (name == "content-encoding")
            {
                if (!transfer.encoding.empty() || value.size() > 64)
                {
                    transfer.failure = StatusCode::UnsupportedInput;
                    return 0;
                }
                transfer.encoding = Lower(value);
            }
            else if (name == "content-type")
            {
                if (value.size() > 1024)
                {
                    transfer.failure = StatusCode::ResourceExhausted;
                    return 0;
                }
                transfer.contentType = value;
            }
            else if (name == "www-authenticate" && transfer.needsBasic && transfer.statusCode == 401)
            {
                if (transfer.challenges.size() >= 16 || value.size() > 4096)
                {
                    transfer.challengeOverflow = true;
                }
                else
                {
                    transfer.challenges.push_back(value);
                }
            }
            else if (name == "warning" && transfer.request.collectWmsDimensionWarnings && !transfer.incompleteDimensionWarnings)
            {
                if (value.compare(0, 22, "99 Default value used:") == 0 || value.compare(0, 22, "99 Nearest value used:") == 0)
                {
                    if (transfer.wmsDimensionWarnings.size() >= 64 || value.size() > 4096)
                    {
                        // 不能丢了后续矛盾提示却仍宣称前面的一条是可确定的结果。
                        transfer.wmsDimensionWarnings.clear();
                        transfer.incompleteDimensionWarnings = true;
                    }
                    else
                    {
                        transfer.wmsDimensionWarnings.push_back(value);
                    }
                }
            }
            else if (name == "retry-after")
            {
                transfer.invalidRetryAfter = transfer.retryAfterSeen || value.size() > 128;
                transfer.retryAfterSeen = true;
                if (!transfer.invalidRetryAfter)
                {
                    transfer.retryAfter = value;
                }
            }
            else if (name == "cache-control")
            {
                const auto lowered = Lower(value);
                std::size_t start = 0;
                while (start < lowered.size())
                {
                    const auto delimiter = lowered.find(',', start);
                    const auto end = delimiter == std::string::npos ? lowered.size() : delimiter;
                    transfer.noStore = transfer.noStore || Trim(lowered.substr(start, end - start)) == "no-store";
                    start = end + 1;
                }
            }
            return numBytes;
        }
        catch (...)
        {
            transfer.failure = StatusCode::ResourceExhausted;
            return 0;
        }
    }
    static std::size_t Write(char* bytes, const std::size_t size, const std::size_t count, void* pointer) noexcept
    {
        auto& transfer = *static_cast<Transfer*>(pointer);
        try
        {
            if (size != 0 && count > std::numeric_limits<std::size_t>::max() / size)
            {
                transfer.failure = StatusCode::ResourceExhausted;
                return 0;
            }
            const auto numBytes = size * count;
            if (numBytes > transfer.numEncodedLimit - transfer.numEncodedBytes)
            {
                transfer.failure = StatusCode::ResourceExhausted;
                transfer.exceededBodyLimit = true;
                return 0;
            }
            transfer.numEncodedBytes += numBytes;
            if (transfer.encoding.empty() || transfer.encoding == "identity")
            {
                const auto appended = transfer.body->Append(reinterpret_cast<const unsigned char*>(bytes), numBytes, transfer.numBodyLimit, &transfer.exceededBodyLimit);
                if (!appended.IsSuccess())
                {
                    transfer.failure = appended.GetCode();
                    return 0;
                }
                return numBytes;
            }
            if (transfer.encoding != "gzip" && transfer.encoding != "deflate")
            {
                transfer.failure = StatusCode::UnsupportedInput;
                return 0;
            }
            if (!transfer.inflaterInitialized)
            {
                transfer.windowBits = transfer.encoding == "gzip" ? MAX_WBITS + 16 : MAX_WBITS;
                transfer.inflater.zalloc = InflateAllocate;
                transfer.inflater.zfree = InflateFree;
                if (inflateInit2(&transfer.inflater, transfer.windowBits) != Z_OK)
                {
                    transfer.failure = StatusCode::ResourceExhausted;
                    return 0;
                }
                transfer.inflaterInitialized = true;
            }
            if (numBytes > std::numeric_limits<uInt>::max())
            {
                transfer.failure = StatusCode::ResourceExhausted;
                return 0;
            }
            auto& inflater = transfer.inflater;
            inflater.next_in = reinterpret_cast<Bytef*>(bytes);
            inflater.avail_in = static_cast<uInt>(numBytes);
            std::array<unsigned char, 4096> output{};
            do
            {
                if (Progress(&transfer, 0, 0, 0, 0) != 0)
                {
                    return 0;
                }
                if (transfer.streamEnded)
                {
                    if (transfer.encoding != "gzip" || inflateReset2(&inflater, transfer.windowBits) != Z_OK)
                    {
                        transfer.failure = StatusCode::UnsupportedInput;
                        return 0;
                    }
                    transfer.streamEnded = false;
                }
                inflater.next_out = output.data();
                inflater.avail_out = static_cast<uInt>(output.size());
                const auto before = inflater.avail_in;
                const auto result = inflate(&inflater, Z_NO_FLUSH);
                const auto produced = output.size() - inflater.avail_out;
                const auto appended = transfer.body->Append(output.data(), produced, transfer.numBodyLimit, &transfer.exceededBodyLimit);
                if (!appended.IsSuccess())
                {
                    transfer.failure = appended.GetCode();
                    return 0;
                }
                if (result == Z_STREAM_END)
                {
                    transfer.streamEnded = true;
                }
                else if ((result != Z_OK && result != Z_BUF_ERROR) || (before == inflater.avail_in && produced == 0 && inflater.avail_in != 0))
                {
                    transfer.failure = result == Z_MEM_ERROR ? StatusCode::ResourceExhausted : StatusCode::UnsupportedInput;
                    return 0;
                }
            } while (inflater.avail_in != 0 || (inflater.avail_out == 0 && !transfer.streamEnded));
            return numBytes;
        }
        catch (...)
        {
            transfer.failure = StatusCode::ResourceExhausted;
            return 0;
        }
    }
    static CURLcode ConfigureTls(CURL*, void* context, void*) noexcept
    {
        auto* const sslContext = static_cast<SSL_CTX*>(context);
        SSL_CTX_set_keylog_callback(sslContext, nullptr);
        SSL_CTX_set_session_cache_mode(sslContext, SSL_SESS_CACHE_OFF);
        SSL_CTX_set_options(sslContext, SSL_OP_NO_RENEGOTIATION);
        return CURLE_OK;
    }
    Result<bool> PrepareProxy(Transfer& transfer)
    {
        if (transfer.proxyResolvedUrl == transfer.url.value)
        {
            return Result<bool>::Success(true);
        }
        const auto configuration = transfer.proxyConfiguration;
        const auto mode = configuration ? configuration->options.mode : ProxyMode::Direct;
        if (mode == ProxyMode::Direct)
        {
            transfer.activeProxy = ProxyOptions();
        }
        else if (mode == ProxyMode::Custom)
        {
            transfer.activeProxy = IsProxyBypassed(transfer.url.value, configuration->options.bypassHosts) ? ProxyOptions() : configuration->options;
        }
        else
        {
            if (!transfer.systemConfigCaptured)
            {
                const auto system = ReadSystemProxyConfig();
                if (!system.IsSuccess())
                {
                    return Result<bool>::Failure(HttpFailure(system.GetStatus().GetCode() == StatusCode::ResourceExhausted ? StatusCode::ResourceExhausted : StatusCode::ProxyResolutionFailed));
                }
                transfer.systemConfig = *system.GetValue();
                transfer.systemConfigCaptured = true;
            }
            if (!transfer.proxyResolution)
            {
                const auto resolved = SystemProxyResolution::Create(transfer.url.value, transfer.systemConfig, ledger, std::min(transfer.request.deadline, std::chrono::steady_clock::now() + limits.connectTimeout));
                if (!resolved.IsSuccess())
                {
                    return Result<bool>::Failure(resolved.GetStatus());
                }
                transfer.proxyResolution = *resolved.GetValue();
            }
            transfer.proxyResolution->Poll();
            if (!transfer.proxyResolution->IsReady() || !transfer.proxyResolution->IsIdle())
            {
                return Result<bool>::Success(false);
            }
            const auto resolved = transfer.proxyResolution->GetResult();
            transfer.proxyResolution.reset();
            if (!resolved.IsSuccess())
            {
                const auto code = resolved.GetStatus().GetCode();
                return Result<bool>::Failure(HttpFailure(code == StatusCode::Canceled || code == StatusCode::DeadlineExceeded || code == StatusCode::ResourceExhausted ? code : StatusCode::ProxyResolutionFailed));
            }
            transfer.activeProxy = *resolved.GetValue();
        }
        transfer.proxyResolvedUrl = transfer.url.value;
        return Result<bool>::Success(true);
    }
    Status Launch(Transfer& transfer)
    {
        if (transfer.url.isHttps && !transfer.request.trustStore)
        {
            return HttpFailure(StatusCode::MissingResource);
        }
        transfer.easy = curl_easy_init();
        if (transfer.easy == nullptr)
        {
            return HttpFailure(StatusCode::ResourceExhausted);
        }
        const auto remaining = GetHttpTimeoutMilliseconds(transfer.request.deadline - std::chrono::steady_clock::now());
        if (remaining <= 0)
        {
            return HttpFailure(StatusCode::DeadlineExceeded);
        }
        const auto set = [&](const CURLoption option, const auto value)
        {
            return curl_easy_setopt(transfer.easy, option, value) == CURLE_OK;
        };
        std::string wireUrl;
        transfer.resourceIdentitySent = false;
        if (transfer.request.authentication)
        {
            std::string userPass, referer;
            const auto authorized = ConnectionAuthAccess::Prepare(*transfer.request.authentication, transfer.url, transfer.request.role, transfer.basicAnswered ? &transfer.basicOffer : nullptr, transfer.resourceHeader, userPass, transfer.needsBasic, wireUrl, referer);
            if (!authorized.IsSuccess())
            {
                return authorized;
            }
            transfer.resourceIdentitySent = !userPass.empty() || !wireUrl.empty() || !transfer.resourceHeader.empty();
            if (!referer.empty() && !set(CURLOPT_REFERER, referer.c_str()))
            {
                ClearSecret(wireUrl);
                return HttpFailure(StatusCode::UnsupportedInput);
            }
            if (!userPass.empty())
            {
                // libcurl 复制 CURLOPT_USERPWD；此临时副本不进入 URL、代理配置或下一跳。
                const bool configured = set(CURLOPT_HTTPAUTH, static_cast<long>(CURLAUTH_BASIC)) && set(CURLOPT_USERPWD, userPass.c_str());
                ClearSecret(userPass);
                if (!configured)
                {
                    return HttpFailure(StatusCode::UnsupportedInput);
                }
            }
            if (!transfer.resourceHeader.empty())
            {
                // CURLOPT_HTTPHEADER 借用公开 curl_slist，不接管。单个资源头与节点均在同一 Transfer 内，
                // 不放栈上的临时地址；只在 easy_cleanup 之后清除，代理 CONNECT 不复用该节点。
                transfer.resourceHeaderNode = {&transfer.resourceHeader[0], nullptr};
                if (!set(CURLOPT_HEADEROPT, CURLHEADER_SEPARATE) || !set(CURLOPT_HTTPHEADER, &transfer.resourceHeaderNode))
                {
                    return HttpFailure(StatusCode::ResourceExhausted);
                }
            }
        }
        // 实际 URL 只交给本次 easy，随后清除。代理/PAC、重定向基址和公开元数据都使用无密钥地址。
        const bool configuredUrl = transfer.request.signedImage ? set(CURLOPT_PATH_AS_IS, 1L) && set(CURLOPT_URL, transfer.request.signedImage->GetWireUrl().c_str()) : set(CURLOPT_URL, wireUrl.empty() ? transfer.url.value.c_str() : wireUrl.c_str());
        ClearSecret(wireUrl);
        if (!configuredUrl || !set(CURLOPT_PROTOCOLS_STR, "http,https") || !set(CURLOPT_FOLLOWLOCATION, 0L) || (!transfer.request.form && !set(CURLOPT_HTTPGET, 1L)) || !set(CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1) || !set(CURLOPT_NOSIGNAL, 1L) || !set(CURLOPT_FRESH_CONNECT, 1L) || !set(CURLOPT_FORBID_REUSE, 1L) || !set(CURLOPT_DNS_CACHE_TIMEOUT, 0L) || !set(CURLOPT_CA_CACHE_TIMEOUT, 0L) || !set(CURLOPT_SSL_SESSIONID_CACHE, 0L) || !set(CURLOPT_HTTP_CONTENT_DECODING, 0L) || !set(CURLOPT_ACCEPT_ENCODING, "gzip, deflate") || !set(CURLOPT_WRITEFUNCTION, Write) || !set(CURLOPT_WRITEDATA, &transfer) || !set(CURLOPT_HEADERFUNCTION, Header) || !set(CURLOPT_HEADERDATA, &transfer) || !set(CURLOPT_XFERINFOFUNCTION, Progress) || !set(CURLOPT_XFERINFODATA, &transfer) || !set(CURLOPT_NOPROGRESS, 0L) || !set(CURLOPT_PRIVATE, &transfer.nativeTag) || !set(CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(std::min<std::int64_t>(remaining, limits.connectTimeout.count()))) || !set(CURLOPT_TIMEOUT_MS, static_cast<long>(std::min<std::int64_t>(remaining, limits.transferTimeout.count()))) || !set(CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(limits.numEncodedBodyBytes)) || !set(CURLOPT_SSL_VERIFYPEER, 1L) || !set(CURLOPT_SSL_VERIFYHOST, 2L) || !set(CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2) || !set(CURLOPT_CAINFO, static_cast<const char*>(nullptr)) || !set(CURLOPT_CAPATH, static_cast<const char*>(nullptr)) || !set(CURLOPT_SSL_CTX_FUNCTION, ConfigureTls) || !set(CURLOPT_SSL_CTX_DATA, &transfer))
        {
            return HttpFailure(StatusCode::UnsupportedInput);
        }
        if (transfer.request.form && (!set(CURLOPT_POST, 1L) || !set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(transfer.request.form->encoded.size())) || !set(CURLOPT_POSTFIELDS, transfer.request.form->encoded.c_str())))
        {
            return HttpFailure(StatusCode::UnsupportedInput);
        }
        if (transfer.request.trustStore)
        {
            const auto& pem = transfer.request.trustStore->GetPem();
            curl_blob blob{const_cast<char*>(pem.data()), pem.size(), CURL_BLOB_NOCOPY};
            if (!set(CURLOPT_CAINFO_BLOB, &blob))
            {
                return HttpFailure(StatusCode::ResourceExhausted);
            }
        }
        std::string proxyAddress;
        const auto& proxy = transfer.activeProxy;
        if (proxy.mode == ProxyMode::Custom)
        {
            const auto host = proxy.host.find(':') != std::string::npos && proxy.host.front() != '[' ? "[" + proxy.host + "]" : proxy.host;
            proxyAddress = std::string(proxy.type == ProxyType::Http ? "http://" : "socks5h://") + host + ":" + std::to_string(proxy.port);
        }
        // 显式覆盖环境；空字符串是Direct，不是让curl自行从宿主环境再选择代理。
        if (!set(CURLOPT_PROXY, proxyAddress.c_str()) || !set(CURLOPT_NOPROXY, "") || !set(CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L)
            || !set(CURLOPT_PROXYUSERNAME, proxy.mode == ProxyMode::Custom && !proxy.username.empty() ? proxy.username.c_str() : static_cast<const char*>(nullptr))
            || !set(CURLOPT_PROXYPASSWORD, proxy.mode == ProxyMode::Custom && !proxy.password.empty() ? proxy.password.c_str() : static_cast<const char*>(nullptr))
            || !set(CURLOPT_PROXYAUTH, static_cast<long>(CURLAUTH_BASIC)))
        {
            return HttpFailure(StatusCode::UnsupportedInput);
        }
        return curl_multi_add_handle(multi, transfer.easy) == CURLM_OK ? Status::Ok() : HttpFailure(StatusCode::ResourceExhausted);
    }
    bool CanRetry(Transfer& transfer, const CURLcode code)
    {
        if (transfer.request.form || !transfer.request.allowTransportRetry || transfer.failure != StatusCode::Ok || transfer.numAttempts > limits.numAutomaticRetries || transfer.invalidRetryAfter)
        {
            return false;
        }
        const bool transientHttp = code == CURLE_OK && (transfer.statusCode == 429 || transfer.statusCode == 502 || transfer.statusCode == 503 || transfer.statusCode == 504);
        const bool transientNetwork = code == CURLE_COULDNT_CONNECT || code == CURLE_RECV_ERROR || code == CURLE_SEND_ERROR || code == CURLE_GOT_NOTHING || code == CURLE_PARTIAL_FILE || code == CURLE_OPERATION_TIMEDOUT;
        if (!transientHttp && !transientNetwork)
        {
            return false;
        }
        randomState = randomState * 6364136223846793005ULL + 1;
        auto wait = std::chrono::milliseconds(randomState % (static_cast<std::uint64_t>(limits.retryJitter.count()) + 1));
        if (transfer.retryAfterSeen)
        {
            if (transfer.retryAfter.empty())
            {
                return false;
            }
            std::uint64_t seconds = 0;
            if (transfer.retryAfter.find_first_not_of("0123456789") == std::string::npos)
            {
                for (const auto digit : transfer.retryAfter)
                {
                    if (seconds > static_cast<std::uint64_t>(limits.retryWait.count()) / 1000 + 1)
                    {
                        return false;
                    }
                    seconds = seconds * 10 + digit - '0';
                }
            }
            else
            {
                const auto timestamp = curl_getdate(transfer.retryAfter.c_str(), nullptr);
                if (timestamp < 0)
                {
                    return false;
                }
                const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                seconds = timestamp > now ? static_cast<std::uint64_t>(timestamp - now) : 0;
            }
            if (seconds > static_cast<std::uint64_t>(limits.retryWait.count()) / 1000)
            {
                return false;
            }
            wait = std::max(wait, std::chrono::milliseconds(seconds * 1000));
        }
        const auto ready = std::chrono::steady_clock::now() + wait;
        if (wait > limits.retryWait || ready >= transfer.request.deadline)
        {
            return false;
        }
        transfer.readyAt = ready;
        transfer.queueDeadline = std::min(transfer.request.deadline, ready + limits.queueTimeout);
        transfer.numAttempts++;
        return true;
    }
    void ResetResponse(Transfer& transfer)
    {
        transfer.body = std::make_shared<HttpBody>(ledger, transfer.lease, transfer.request.form || transfer.request.sensitiveResponseBody);
        transfer.numEncodedBytes = 0;
        transfer.exceededBodyLimit = false;
        transfer.numHeaderBytes = 0;
        transfer.statusCode = 0;
        ClearHeaderFields(transfer);
        transfer.streamEnded = false;
    }
    void CompleteNative(Transfer& transfer, const CURLcode code)
    {
        long connectStatus = 0;
        CURLproxycode proxyError = CURLPX_OK;
        if (transfer.easy && transfer.activeProxy.mode == ProxyMode::Custom)
        {
            curl_easy_getinfo(transfer.easy, CURLINFO_HTTP_CONNECTCODE, &connectStatus);
            curl_easy_getinfo(transfer.easy, CURLINFO_PROXY_ERROR, &proxyError);
        }
        RemoveEasy(transfer);
        if (transfer.failure == StatusCode::Ok && std::chrono::steady_clock::now() >= transfer.request.deadline)
        {
            transfer.failure = StatusCode::DeadlineExceeded;
        }
        if (transfer.failure == StatusCode::Ok && (transfer.statusCode == 407 || connectStatus == 407 || (transfer.activeProxy.mode == ProxyMode::Custom && (code == CURLE_LOGIN_DENIED || proxyError == CURLPX_USER_REJECTED || proxyError == CURLPX_NO_AUTH))))
        {
            transfer.failure = StatusCode::ProxyAuthenticationFailed;
        }
        if (transfer.failure == StatusCode::Ok && code == CURLE_OK && transfer.statusCode == 401 && transfer.needsBasic && !transfer.basicAnswered && !transfer.challengeOverflow && ConnectionAuthAccess::ChooseOffer(*transfer.request.authentication, transfer.challenges, transfer.basicOffer))
        {
            transfer.basicAnswered = true;
            transfer.readyAt = std::chrono::steady_clock::now();
            transfer.queueDeadline = std::min(transfer.request.deadline, transfer.readyAt + limits.queueTimeout);
            ResetResponse(transfer);
            return;
        }
        if (CanRetry(transfer, code))
        {
            ResetResponse(transfer);
            return;
        }
        if (transfer.failure == StatusCode::Ok && code == CURLE_OK && transfer.request.signedImage && transfer.statusCode >= 300 && transfer.statusCode < 400)
        {
            // 这一份权限只对应当次精确 GET；重定向不能承袭签名或转入普通匿名/附父凭据流程。
            transfer.failure = StatusCode::RedirectRejected;
        }
        if (transfer.failure == StatusCode::Ok && code == CURLE_OK && (transfer.statusCode == 301 || transfer.statusCode == 302 || transfer.statusCode == 303 || transfer.statusCode == 307 || transfer.statusCode == 308))
        {
            const auto redirected = ResolveRedirect(transfer.url, transfer.location);
            if (transfer.request.form || !redirected.IsSuccess() || transfer.numRedirects == 5 || std::find(transfer.visited.begin(), transfer.visited.end(), redirected.IsSuccess() ? redirected.GetValue()->value : std::string()) != transfer.visited.end())
            {
                transfer.failure = StatusCode::RedirectRejected;
            }
            else
            {
                transfer.url = *redirected.GetValue();
                transfer.basicAnswered = false;
                transfer.basicOffer = {};
                transfer.visited.push_back(transfer.url.value);
                transfer.numRedirects++;
                transfer.readyAt = std::chrono::steady_clock::now();
                transfer.queueDeadline = std::min(transfer.request.deadline, transfer.readyAt + limits.queueTimeout);
                ResetResponse(transfer);
                return;
            }
        }
        if (transfer.failure == StatusCode::Ok)
        {
            if (code != CURLE_OK)
            {
                transfer.exceededBodyLimit = code == CURLE_FILESIZE_EXCEEDED;
                transfer.failure = code == CURLE_OPERATION_TIMEDOUT ? StatusCode::DeadlineExceeded : code == CURLE_OUT_OF_MEMORY || code == CURLE_FILESIZE_EXCEEDED ? StatusCode::ResourceExhausted : code == CURLE_SSL_CONNECT_ERROR || code == CURLE_PEER_FAILED_VERIFICATION || code == CURLE_SSL_CACERT_BADFILE ? StatusCode::TlsValidationFailed : transfer.activeProxy.mode == ProxyMode::Custom ? StatusCode::ProxyConnectionFailed : StatusCode::TransportError;
            }
            else if (transfer.statusCode < 200 || transfer.statusCode >= 300)
            {
                transfer.failure = transfer.request.authentication && (transfer.statusCode == 401 || transfer.statusCode == 403) ? StatusCode::OriginAuthenticationFailed : StatusCode::HttpError;
            }
            else if (!transfer.encoding.empty() && transfer.encoding != "identity" && !transfer.streamEnded)
            {
                transfer.failure = StatusCode::UnsupportedInput;
            }
        }
        transfer.retiring = true;
    }
    std::uint32_t CountPhysical(const std::uint64_t source = 0) const
    {
        std::uint32_t count = 0;
        for (const auto& transfer : transfers)
        {
            if ((transfer->easy != nullptr || transfer->nativeTag.dns->pending.load() != 0 || (transfer->proxyResolution && !transfer->proxyResolution->IsIdle())) && (source == 0 || transfer->request.sourceId == source))
            {
                count++;
            }
        }
        return count;
    }
    void Poll()
    {
        if (std::this_thread::get_id() != ownerThread)
        {
            return;
        }
        const NativeMemoryScope scope(domain);
        const auto now = std::chrono::steady_clock::now();
        for (const auto& transfer : transfers)
        {
            Progress(transfer.get(), 0, 0, 0, 0);
            if (transfer->failure == StatusCode::Ok && !transfer->retiring && transfer->easy == nullptr && !transfer->proxyResolution && now >= transfer->queueDeadline)
            {
                transfer->failure = StatusCode::DeadlineExceeded;
            }
            if (transfer->failure != StatusCode::Ok)
            {
                RemoveEasy(*transfer);
                transfer->retiring = true;
            }
            if (transfer->retiring && transfer->proxyResolution)
            {
                transfer->proxyResolution->Cancel();
                transfer->proxyResolution->Poll();
            }
            const bool proxyOwnsSlot = transfer->proxyResolution && !transfer->proxyResolution->IsIdle();
            if (!transfer->retiring && transfer->easy == nullptr && transfer->nativeTag.dns->pending.load() == 0 && now >= transfer->readyAt && (proxyOwnsSlot || (CountPhysical() < limits.numTransfers && CountPhysical(transfer->request.sourceId) < limits.numSourceTransfers)))
            {
                const auto proxy = PrepareProxy(*transfer);
                if (!proxy.IsSuccess())
                {
                    transfer->failure = proxy.GetStatus().GetCode();
                    transfer->retiring = true;
                    continue;
                }
                if (!*proxy.GetValue())
                {
                    continue;
                }
                const auto launched = Launch(*transfer);
                if (!launched.IsSuccess())
                {
                    transfer->failure = launched.GetCode();
                    RemoveEasy(*transfer);
                    transfer->retiring = true;
                }
            }
        }
        int running = 0;
        if (curl_multi_perform(multi, &running) != CURLM_OK)
        {
            for (const auto& transfer : transfers)
            {
                transfer->failure = StatusCode::TransportError;
                RemoveEasy(*transfer);
                transfer->retiring = true;
            }
        }
        const bool resourcePressure = domain->exhausted.exchange(false);
        int remaining = 0;
        while (const auto* message = curl_multi_info_read(multi, &remaining))
        {
            if (message->msg == CURLMSG_DONE)
            {
                NativeTransferTag* tag = nullptr;
                curl_easy_getinfo(message->easy_handle, CURLINFO_PRIVATE, &tag);
                if (tag != nullptr)
                {
                    auto& transfer = *static_cast<Transfer*>(tag->operation);
                    if (resourcePressure && transfer.failure == StatusCode::Ok && message->data.result != CURLE_OK)
                    {
                        transfer.failure = StatusCode::ResourceExhausted;
                    }
                    CompleteNative(transfer, message->data.result);
                }
            }
        }
        if (resourcePressure)
        {
            // 原生共享分配域已拒绝分配：终止仍在途工作，不让线程池静默等到DNS期限。
            // 已成功退休的响应及外部正文不受影响，不通过驱逐旧结果掩盖预算失败。
            for (const auto& transfer : transfers)
            {
                if (!transfer->retiring && transfer->easy != nullptr && transfer->failure == StatusCode::Ok)
                {
                    transfer->failure = StatusCode::ResourceExhausted;
                    RemoveEasy(*transfer);
                    transfer->retiring = true;
                }
            }
        }
        std::vector<TransferId> ready;
        for (const auto& transfer : transfers)
        {
            if (transfer->retiring && transfer->nativeTag.dns->pending.load() == 0 && (!transfer->proxyResolution || transfer->proxyResolution->IsIdle()))
            {
                ready.push_back(transfer->id);
            }
        }
        for (const auto id : ready)
        {
            const auto found = std::find_if(transfers.begin(), transfers.end(), [id](const std::shared_ptr<Transfer>& transfer)
                                            {
                                                return transfer->id == id;
                                            });
            if (found == transfers.end())
            {
                continue;
            }
            const auto transfer = std::move(*found);
            transfers.erase(found);
            const auto completion = std::move(transfer->completion);
            if (transfer->failure != StatusCode::Ok)
            {
                completion({Result<HttpResponse>::Failure(HttpFailure(transfer->failure, transfer->statusCode)), transfer->failure == StatusCode::ResourceExhausted && transfer->exceededBodyLimit});
            }
            else
            {
                HttpResponse response;
                response.metadataLease = transfer->lease;
                response.statusCode = transfer->statusCode;
                response.resourceIdentitySent = transfer->resourceIdentitySent;
                response.body = transfer->body;
                response.contentType = transfer->contentType;
                response.wmsDimensionWarnings = std::move(transfer->wmsDimensionWarnings);
                response.effectiveUrl = transfer->url.value;
                response.noStore = transfer->noStore || transfer->request.sensitiveResponseBody || static_cast<bool>(transfer->request.signedImage);
                response.numAttempts = transfer->numAttempts;
                response.numRedirects = transfer->numRedirects;
                completion({Result<HttpResponse>::Success(std::move(response)), false});
            }
        }
    }
    BudgetLedger ledger;
    const BudgetLimits limits;
    AllocationLease lease;
    std::shared_ptr<NativeMemoryDomain> domain;
    const std::thread::id ownerThread;
    std::shared_ptr<ProxyState> proxyState;
    CURLM* multi = nullptr;
    std::vector<std::shared_ptr<Transfer>> transfers;
    TransferId lastId = 0;
    std::uint64_t randomState = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    bool closing = false;
};

HttpTransport::HttpTransport(std::unique_ptr<Impl> implementation)
    : implementation(std::move(implementation))
{
}
HttpTransport::~HttpTransport() = default;
Result<std::shared_ptr<HttpTransport>> HttpTransport::Create(BudgetLedger ledger, const BudgetLimits& limits, std::shared_ptr<ProxyState> proxyState)
{
    const auto valid = ValidateBudgetLimits(limits);
    if (!valid.IsSuccess())
    {
        return Result<std::shared_ptr<HttpTransport>>::Failure(valid);
    }
    if (limits.connectTimeout.count() > std::numeric_limits<long>::max() || limits.transferTimeout.count() > std::numeric_limits<long>::max() || limits.numTransfers > static_cast<std::uint64_t>(std::numeric_limits<long>::max()) || limits.numSourceTransfers > static_cast<std::uint64_t>(std::numeric_limits<long>::max()) || limits.numEncodedBodyBytes > static_cast<std::uint64_t>(std::numeric_limits<curl_off_t>::max()))
    {
        return Result<std::shared_ptr<HttpTransport>>::Failure(HttpFailure(StatusCode::InvalidArgument));
    }
    const auto reservation = ledger.TryReserve(32768 + static_cast<std::uint64_t>(limits.numTasks) * 1024);
    if (!reservation.IsSuccess())
    {
        return Result<std::shared_ptr<HttpTransport>>::Failure(reservation.GetStatus());
    }
    std::unique_ptr<Impl> implementation(new Impl(ledger, limits, *reservation.GetValue(), std::move(proxyState)));
    const auto initialized = InitializeNativeBackend(implementation->domain);
    if (!initialized.IsSuccess())
    {
        return Result<std::shared_ptr<HttpTransport>>::Failure(initialized);
    }
    const NativeMemoryScope scope(implementation->domain);
    implementation->multi = curl_multi_init();
    implementation->transfers.reserve(limits.numTasks);
    // 来源桶不等于Host；由外层准入限额，不能再制造同Host跨来源的隐藏排队。
    if (implementation->multi == nullptr || curl_multi_setopt(implementation->multi, CURLMOPT_MAX_TOTAL_CONNECTIONS, static_cast<long>(limits.numTransfers)) != CURLM_OK || curl_multi_setopt(implementation->multi, CURLMOPT_MAX_HOST_CONNECTIONS, 0L) != CURLM_OK || curl_multi_setopt(implementation->multi, CURLMOPT_RESOLVE_THREADS_MAX, static_cast<long>(limits.numTransfers)) != CURLM_OK || curl_multi_setopt(implementation->multi, CURLMOPT_QUICK_EXIT, 0L) != CURLM_OK)
    {
        return Result<std::shared_ptr<HttpTransport>>::Failure(HttpFailure(StatusCode::ResourceExhausted));
    }
    return Result<std::shared_ptr<HttpTransport>>::Success(std::shared_ptr<HttpTransport>(new HttpTransport(std::move(implementation))));
}
Result<TransferId> HttpTransport::Start(HttpRequest request, HttpCompletion completion)
{
    auto& state = *implementation;
    if (std::this_thread::get_id() != state.ownerThread || state.closing)
    {
        return Result<TransferId>::Failure(HttpFailure(StatusCode::Closed));
    }
    if (!completion || request.sourceId == 0 || request.numBodyBytes == 0 || request.numBodyBytes > state.limits.numTotalBytes || request.deadline <= std::chrono::steady_clock::now() || (request.signedImage && (request.role != ServiceRequestRole::ImageReference || request.authentication || request.form || request.issueParent || request.allowTransportRetry)))
    {
        return Result<TransferId>::Failure(HttpFailure(StatusCode::InvalidArgument));
    }
    if (state.transfers.size() >= state.limits.numTasks)
    {
        return Result<TransferId>::Failure(HttpFailure(StatusCode::QueueFull));
    }
    if (state.lastId == std::numeric_limits<TransferId>::max())
    {
        return Result<TransferId>::Failure(HttpFailure(StatusCode::IdentityExhausted));
    }
    // 包括六个64KiB已访地址、当前/候选URL及头部解析临时副本，不能只按初始短URL计量。
    const auto reserved = state.ledger.TryReserve(2ULL * 1024 * 1024);
    if (!reserved.IsSuccess())
    {
        return Result<TransferId>::Failure(reserved.GetStatus());
    }
    const auto url = ValidateUrl(request.url, request.allowHttp);
    if (!url.IsSuccess())
    {
        return Result<TransferId>::Failure(url.GetStatus());
    }
    const auto id = state.lastId + 1;
    auto transfer = std::make_shared<Impl::Transfer>(state.ledger, *reserved.GetValue(), std::move(request), std::move(completion), *url.GetValue(), id);
    transfer->proxyConfiguration = state.proxyState ? state.proxyState->Read() : nullptr;
    transfer->numBodyLimit = std::min(transfer->request.numBodyBytes, state.limits.numDecodedBodyBytes);
    transfer->numEncodedLimit = state.limits.numEncodedBodyBytes;
    transfer->queueDeadline = std::min(transfer->request.deadline, std::chrono::steady_clock::now() + state.limits.queueTimeout);
    state.transfers.push_back(std::move(transfer));
    state.lastId = id;
    return Result<TransferId>::Success(id);
}
void HttpTransport::Cancel(const TransferId id)
{
    if (std::this_thread::get_id() != implementation->ownerThread)
    {
        return;
    }
    for (const auto& transfer : implementation->transfers)
    {
        if (transfer->id == id)
        {
            transfer->failure = StatusCode::Canceled;
        }
    }
}
void HttpTransport::Close()
{
    implementation->closing = true;
    for (const auto& transfer : implementation->transfers)
    {
        transfer->failure = StatusCode::Canceled;
    }
}
void HttpTransport::Poll()
{
    implementation->Poll();
}
bool HttpTransport::IsIdle() const noexcept
{
    return implementation->transfers.empty();
}
void HttpTransport::EndControlThread() noexcept
{
    StopNativeThreadState(implementation->domain);
}
} // namespace detail
} // namespace mapweaver
