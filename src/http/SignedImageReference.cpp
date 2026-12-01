#include "SignedImageReference.h"
#include "ConnectionAuth.h"

namespace mapweaver
{
namespace detail
{
namespace
{
std::string ScopeAddress(const ValidatedUrl& address)
{
    return GetCanonicalHttpOrigin(address) + address.pathAndQuery;
}
Status TargetError()
{
    return Status::Error(StatusCode::CredentialTargetRejected, OperationStage::Validation, "此连接未允许向该导出图像目标发送签名；未发送图像请求");
}
std::string ResolveRelativePath(const std::string& path)
{
    if (path.find("/.") == std::string::npos)
    {
        return path;
    }
    // RFC 3986 §5.2：只解析相对引用的字面点段；对象名里的百分号编码和空路径段不是点段。
    std::string result;
    std::vector<std::size_t> offsets;
    for (std::size_t start = 1; start <= path.size();)
    {
        const auto slash = path.find('/', start);
        const auto end = slash == std::string::npos ? path.size() : slash;
        const auto length = end - start;
        const bool dot = length == 1 && path[start] == '.';
        const bool parent = length == 2 && path.compare(start, 2, "..") == 0;
        if (parent && !offsets.empty())
        {
            result.resize(offsets.back());
            offsets.pop_back();
        }
        if ((!dot && !parent) || end == path.size())
        {
            offsets.push_back(result.size());
            result += '/';
            if (!dot && !parent)
            {
                result.append(path, start, length);
            }
        }
        if (end == path.size())
        {
            break;
        }
        start = end + 1;
    }
    return result;
}
}
Status ValidateSignedImageTargets(const std::vector<std::string>& roots)
{
    const auto invalid = []
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "签名图像目标须为有限的 HTTP(S) 原点或无查询路径，不能含身份、签名或歧义路径");
    };
    if (roots.size() > 32)
    {
        return invalid();
    }
    std::size_t numBytes = 0;
    for (const auto& root : roots)
    {
        if (root.empty() || root.size() > 4096 || root.find('?') != std::string::npos || numBytes + root.size() > 32768)
        {
            return invalid();
        }
        const auto address = ValidateUrl(root, true);
        if (!address.IsSuccess() || !ConnectionAuthAccess::AudienceContains(root, root))
        {
            return invalid();
        }
        numBytes += root.size();
    }
    return Status::Ok();
}
Status ValidateSignedImageConnectionOrigin(const std::string& origin)
{
    if (origin.empty())
    {
        return Status::Ok();
    }
    const auto scheme = origin.find("://");
    if (origin.size() > 4096 || scheme == std::string::npos || origin.find_first_of("/?", scheme + 3) != std::string::npos || !ValidateUrl(origin, true).IsSuccess())
    {
        return Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "签名图像的原始连接原点不能含用户信息、路径、查询或签名");
    }
    return Status::Ok();
}
std::uint64_t GetSignedImageTargetBytes(const std::vector<std::string>& roots) noexcept
{
    std::uint64_t result = 128 * roots.size();
    for (const auto& root : roots)
    {
        result += root.size();
    }
    return result;
}
SignedImageReference::SignedImageReference(AllocationLease inputLease, std::string inputUrl)
    : lease(std::move(inputLease)), wireUrl(std::move(inputUrl))
{
}
SignedImageReference::~SignedImageReference()
{
    ClearSecret(wireUrl);
}
const std::string& SignedImageReference::GetWireUrl() const noexcept
{
    return wireUrl;
}
Result<ExportImageAddress> SignedImageReference::Resolve(const std::string& connectionUrl, const ValidatedUrl& responseUrl, const std::string& href, const std::vector<std::string>& roots, BudgetLedger ledger)
{
    using Output = Result<ExportImageAddress>;
    const auto marked = ClassifySignedImageQuery(href);
    if (!marked.IsSuccess())
    {
        return Output::Failure(marked.GetStatus());
    }
    if (!*marked.GetValue())
    {
        const auto ordinary = ResolveRedirect(responseUrl, href);
        return ordinary.IsSuccess() ? Output::Success({ordinary.GetValue()->value, {}}) : Output::Failure(ordinary.GetStatus());
    }
    const auto reserved = ledger.TryReserve(4096 + 8ULL * (href.size() + responseUrl.value.size()));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto question = href.find('?');
    // 只把不含查询的路径交给普通 URL 解析。相对或只有查询的引用仍相对实际导出请求解析。
    const auto address = ResolveRedirect(responseUrl, question == 0 ? "?" : href.substr(0, question));
    const auto connection = ValidateUrl(connectionUrl, true);
    if (!address.IsSuccess() || !connection.IsSuccess())
    {
        return Output::Failure(TargetError());
    }
    const auto& target = *address.GetValue();
    const auto origin = GetCanonicalHttpOrigin(target);
    const auto delimiter = href.find_first_of("/?");
    const auto colon = href.find(':');
    const bool absolute = colon != std::string::npos && colon < delimiter;
    const auto rawPath = target.pathAndQuery.substr(0, target.pathAndQuery.find('?'));
    const auto path = !absolute && href.front() != '/' && href.front() != '?' ? ResolveRelativePath(rawPath) : rawPath;
    bool permitted = target.isHttps && origin == GetCanonicalHttpOrigin(*connection.GetValue());
    for (const auto& root : roots)
    {
        if (permitted)
        {
            break;
        }
        const auto scope = ValidateUrl(root, true);
        if (!scope.IsSuccess() || GetCanonicalHttpOrigin(*scope.GetValue()) != origin)
        {
            continue;
        }
        // 授权整个指定原点不需要解释对象键中的编码斜杠；仅限某段路径时则不能把歧义路径误认作后代。
        permitted = scope.GetValue()->pathAndQuery == "/" || ConnectionAuthAccess::AudienceContains(ScopeAddress(*scope.GetValue()), origin + path);
    }
    if (!permitted)
    {
        return Output::Failure(TargetError());
    }
    if (target.origin.size() + path.size() + href.size() - question > 65536)
    {
        return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "导出图像引用过长"));
    }
    std::string wire;
    if (absolute)
    {
        wire = href; // 原始绝对引用连 authority 的合法拼写也不改写。
    }
    else if (href.compare(0, 2, "//") == 0)
    {
        wire = (responseUrl.isHttps ? "https:" : "http:") + href;
    }
    else
    {
        wire = target.origin + path;
        wire.append(href, question, std::string::npos); // 不解码再编码，不重排，不补参，重复项及 +/% 大小写原样保留。
    }
    auto signature = std::shared_ptr<const SignedImageReference>(new SignedImageReference(*reserved.GetValue(), std::move(wire)));
    return Output::Success({target.origin + "/", std::move(signature)});
}
} // namespace detail
} // namespace mapweaver
