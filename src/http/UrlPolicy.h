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
// allowHttp只控制调用者直接提供的入口；失败诊断不包含输入。
// normalizeWmsParameters仅供能力入口规范化：重复的WMS参数须在发送前统一重建。
Result<ValidatedUrl> ValidateUrl(const std::string& url, bool allowHttp, bool normalizeWmsParameters = false);
// 服务操作地址和普通跳转按实际声明解析，允许HTTP/HTTPS互转，不猜测改写协议。
Result<ValidatedUrl> ResolveRedirect(const ValidatedUrl& source, const std::string& location);
} // namespace detail
} // namespace mapweaver
