#pragma once

#include <mapweaver/Result.h>
#include <memory>
#include <string>
#include <vector>

namespace mapweaver
{
struct ArcGisTokenInfo;
namespace detail
{
struct ConnectionAuthRecord;
class ConnectionAuthAccess;
}
/** @brief 资源操作独立授权；元数据的许可不隐含发送给瓦片、点查或导出的图像引用。 */
enum class ServiceRequestRole
{
    Catalog, Map, Tile, Identify, ImageReference
};
enum class ResourceAuthMethod
{
    Bearer, ApiKeyHeader, Basic, ApiKeyQuery, ArcGisToken
};
enum class BasicDefaultCharset
{
    Utf8, Latin1
};
/** @brief 一项显式目标与操作授权；URL 不含秘密。原点精确匹配，路径按段匹配。
 * @details 包含的非秘密查询键值是必须同时成立的条件；不指定则不以查询区分服务。
 * 只有 includeDescendants=true 才覆盖该路径的后代；HTTP 还需本条单独允许。 */
struct ResourceAccessScope
{
    std::string url;
    ServiceRequestRole role = ServiceRequestRole::Catalog;
    bool includeDescendants = false;
    bool allowHttpCredentials = false;
};
/** @brief 一条连接自己的资源认证配置，不是全局账号、代理配置、登录发行端点或密码库。 */
struct ConnectionAuthSpec
{
    ResourceAuthMethod method = ResourceAuthMethod::Bearer;
    std::string headerName; ///< Bearer 必须为空，API Key 则为明确支持的密钥头名称；不会覆盖 Host 等协议头。
    std::vector<ResourceAccessScope> scopes; ///< 角色有授权而目标不匹配时拒绝；未配置的独立角色匿名请求。
    std::string basicRealm; ///< 只用于 Basic，非空时须与 challenge 精确匹配；为空则绑定首次唯一的 Basic realm。
    BasicDefaultCharset basicDefaultCharset = BasicDefaultCharset::Utf8; ///< 只在服务未声明 charset 时使用，不轮试。
    std::string queryName; ///< ApiKeyQuery 的明确参数名；不能重复出现在原 URL，不与图层/操作等协议字段复用。
};
/** @brief 此 Runtime 内一条连接的不透明身份；不提供取回秘密的 API，不持久化。
 * @details 重复使用同一连接的发现、图层和刷新可以引用同一句柄。不同连接应分别创建；
 * 即使输入同一密钥，两句柄也互不受对方撤销影响。新身份需显式创建，不静默复活旧引用。 */
class ConnectionAuthentication final
{
public:
    ConnectionAuthentication(const ConnectionAuthentication&) = delete;
    ConnectionAuthentication& operator=(const ConnectionAuthentication&) = delete;
    void Revoke() noexcept; ///< 停用该连接身份；清除持有的秘密。已经发到网络的数据不能撤回。
    bool IsRevoked() const noexcept;
    bool IsExpired() const noexcept;
    bool HasOAuthRefreshGrant() const noexcept; ///< 是否有可供后续 OAuth 续期的材料；在途单次使用不等于可再次提交，不返回原始令牌。
    std::shared_ptr<const ArcGisTokenInfo> GetArcGisTokenInfo() const noexcept; ///< 仅适用身份返回非秘密属性；绝不返回 token。
private:
    friend class detail::ConnectionAuthAccess;
    explicit ConnectionAuthentication(std::shared_ptr<detail::ConnectionAuthRecord> record);
    std::shared_ptr<detail::ConnectionAuthRecord> record;
};
}
