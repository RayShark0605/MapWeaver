#include "OAuthProof.h"
#include "../http/ConnectionAuth.h"
#include "../resources/Sha256.h"
#include <algorithm>
#include <array>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <cerrno>
#include <sys/random.h>
#endif

namespace mapweaver
{
namespace detail
{
namespace
{
std::string Base64Url(const unsigned char* bytes, const std::size_t size)
{
    const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string result;
    result.reserve((size * 8 + 5) / 6);
    std::uint32_t bits = 0;
    unsigned available = 0;
    for (std::size_t index = 0; index < size; index++)
    {
        bits = (bits << 8) | bytes[index];
        available += 8;
        while (available >= 6)
        {
            available -= 6;
            result.push_back(alphabet[(bits >> available) & 63]);
        }
    }
    if (available != 0)
    {
        result.push_back(alphabet[(bits << (6 - available)) & 63]);
    }
    return result;
}
bool SystemEntropy(unsigned char* bytes, const std::size_t size)
{
#ifdef _WIN32
    return BCryptGenRandom(nullptr, bytes, static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    std::size_t offset = 0;
    while (offset < size)
    {
        const auto count = getrandom(bytes + offset, size - offset, 0);
        if (count < 0 && errno == EINTR)
        {
            continue;
        }
        if (count <= 0)
        {
            return false;
        }
        offset += static_cast<std::size_t>(count);
    }
    return true;
#endif
}
}
OAuthProof::~OAuthProof()
{
    ClearSecret(verifier);
    ClearSecret(state);
}
Result<std::string> OAuthS256(const std::string& verifier)
{
    const auto unreserved = [](const char character)
    {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '-' || character == '.' || character == '_' || character == '~';
    };
    if (verifier.size() < 43 || verifier.size() > 128 || !std::all_of(verifier.begin(), verifier.end(), unreserved))
    {
        return Result<std::string>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "无效的 PKCE verifier"));
    }
    Sha256 hash;
    hash.Update(reinterpret_cast<const unsigned char*>(verifier.data()), verifier.size());
    const auto hex = hash.Finish();
    const auto digit = [](const char value)
    {
        return value <= '9' ? value - '0' : value - 'a' + 10;
    };
    std::array<unsigned char, 32> digest{};
    for (std::size_t index = 0; index < digest.size(); index++)
    {
        digest[index] = static_cast<unsigned char>(16 * digit(hex[2 * index]) + digit(hex[2 * index + 1]));
    }
    return Result<std::string>::Success(Base64Url(digest.data(), digest.size()));
}
Result<std::shared_ptr<OAuthProof>> CreateOAuthProof()
{
    using Output = Result<std::shared_ptr<OAuthProof>>;
    struct RandomBytes
    {
        std::array<unsigned char, 64> value{};
        ~RandomBytes()
        {
            volatile unsigned char* bytes = value.data();
            for (std::size_t index = 0; index < value.size(); index++)
            {
                bytes[index] = 0;
            }
        }
    } random;
    if (!SystemEntropy(random.value.data(), random.value.size()))
    {
        return Output::Failure(Status::Error(StatusCode::InternalError, OperationStage::Admission, "系统随机源无法创建浏览器登录事务"));
    }
    const auto proof = std::make_shared<OAuthProof>();
    proof->state = Base64Url(random.value.data(), 32);
    proof->verifier = Base64Url(random.value.data() + 32, 32);
    const auto challenge = OAuthS256(proof->verifier);
    if (!challenge.IsSuccess())
    {
        return Output::Failure(challenge.GetStatus());
    }
    proof->challenge = *challenge.GetValue();
    return Output::Success(proof);
}
}
}
