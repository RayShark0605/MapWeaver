#pragma once

#include <mapweaver/Result.h>
#include <string>

namespace mapweaver
{
namespace detail
{
/** @brief 一次授权的 S256 证明材料。verifier 不进入授权 URL、回调网页、诊断或公开结果。 */
struct OAuthProof
{
    OAuthProof() = default;
    OAuthProof(const OAuthProof&) = delete;
    OAuthProof& operator=(const OAuthProof&) = delete;
    ~OAuthProof();
    std::string state, verifier, challenge;
};
/** @brief 从系统密码学随机源独立产生本事务的 state 和 verifier；随机源失败不降级。 */
Result<std::shared_ptr<OAuthProof>> CreateOAuthProof();
/** @brief RFC 7636 S256，输入为 43—128 个未保留的 ASCII 字符，结果为无填充的 base64url。 */
Result<std::string> OAuthS256(const std::string& verifier);
}
}
