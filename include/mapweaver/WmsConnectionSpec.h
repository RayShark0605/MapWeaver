#pragma once
#include <mapweaver/ConnectionAuthentication.h>

#include <mapweaver/CrsDefinition.h>
#include <vector>

namespace mapweaver
{
/** @brief 本批次支持的WMS版本；实际响应决定快照版本与后续请求轴序。 */
enum class WmsVersion
{
    V111,
    V130
};

/** @brief 服务CRS标识的显式解释；不允许将已知标准标识重新定义成不同参考或轴。 */
struct CrsAliasBinding
{
    std::string identifier;   ///< 保留服务原标识，后续请求仍使用它。
    CrsDefinition definition; ///< 完整定义，不从标识外观猜测未知本地参考。
};

/**
 * @brief WMS 连接地址、可选身份及来源设置；提交时复制，调用期间不得并发修改。
 * @details 采用 KVP GET；地址使用 UTF-8，不内嵌登录信息。身份通过 authentication 传入，代理由 Runtime 独立配置。
 * 单地址/定义最多64KiB，全部输入仍受Runtime元数据预算约束。无能力/图像缓存。
 */
struct WmsConnectionSpec
{
    std::string url;
    WmsVersion preferredVersion = WmsVersion::V130; ///< 无显式URL版本时的协商起点；完整能力链接中的版本自动采用。
    bool allowHttp = false; ///< 是否允许直接提供HTTP入口；服务声明地址及HTTP(S)跳转默认兼容混用。
    std::vector<CrsAliasBinding> crsAliases;
    std::shared_ptr<ConnectionAuthentication> authentication; ///< 为空仍匿名；同一运行时签发，按操作和实际目标独立检查。
    std::int32_t defaultGeoServerDpi = 0; ///< WMS 图层的 GeoServer 制图 DPI 建议值。0 表示不添加厂商参数；仅用于出图及其点查，不随设备缩放。
};
} // namespace mapweaver
