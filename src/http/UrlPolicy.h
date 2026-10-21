#pragma once

#include <mapweaver/Result.h>

namespace mapweaver
{
namespace detail
{
// 匿名HTTP(S)入口的有界结构记录；不持有凭据，不根据主机名限制已批准网络范围。
struct ValidatedUrl
{
    std::string value;
    std::string origin;
    std::string pathAndQuery;
    bool isHttps = false;
};

// 只做有界语法/已知秘密/关键参数检查，不解析DNS或发起网络。
// allowHttp只授权显式HTTP入口，不授权HTTPS重定向降级；失败诊断不包含输入。
Result<ValidatedUrl> ValidateUrl(const std::string& url, bool allowHttp);
Result<ValidatedUrl> ResolveRedirect(const ValidatedUrl& source, const std::string& location, bool allowHttp);
} // namespace detail
} // namespace mapweaver
