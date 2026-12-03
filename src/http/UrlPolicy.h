#pragma once

#include <mapweaver/Result.h>
#include <initializer_list>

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
/** @brief 已验证地址是否携带列出的保留查询键；键按组件解码并作 ASCII 不区分大小写比较，不解释查询值。 */
bool HasReservedQueryKey(const ValidatedUrl& url, std::initializer_list<const char*> lowerCaseNames);
/** @brief 只识别已知签名或访问令牌的查询键，不推断值、生成签名或授权目标。结构错误的引用返回失败，不回显输入。 */
Result<bool> ClassifySignedImageQuery(const std::string& reference);
/** @brief 非秘密连接/配置不得含已知签名材料；即使同一输入还有不合法字段也不会把秘密认作可持久化。 */
bool HasImageCredentialKey(const std::string& address);
/** @brief 已校验 HTTP(S) 的原点，规范化主机、IPv6 表示和有效端口；不解析 DNS，不改变发送地址。 */
std::string GetCanonicalHttpOrigin(const ValidatedUrl& url);
// 服务操作地址和普通跳转按实际声明解析，允许HTTP/HTTPS互转，不猜测改写协议。
Result<ValidatedUrl> ResolveRedirect(const ValidatedUrl& source, const std::string& location);
bool IsUriComponentText(const std::string& text) noexcept; ///< 单值 UTF-8，不能含 ASCII 控制字符；不解释百分号。
void AppendUriComponent(std::string& output, const std::string& value); ///< 保留不需转义的字符，其余按 UTF-8 字节编码一次。
/** @brief 解码单个已分隔的 URI 组件；仅表单式查询将 + 读为空格。百分号不完整时返回 false，不递归解码。 */
bool DecodeUriComponent(const std::string& encoded, bool plusAsSpace, std::string& decoded);
} // namespace detail
} // namespace mapweaver
