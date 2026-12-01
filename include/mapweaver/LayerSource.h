#pragma once

#include <mapweaver/WmsLayerSelection.h>
#include <mapweaver/XyzSourceSpec.h>
#include <mapweaver/WmtsSourceSnapshot.h>
#include <mapweaver/ArcGisSourceSnapshot.h>
#include <array>

namespace mapweaver
{
namespace detail
{
struct LayerSourceRecord;
class LayerSourceAccess;
}
/** @brief 来源实际使用的协议，与画布 CRS 和客户端是否需要重采样无关。 */
enum class LayerSourceKind
{
    Wms,
    Xyz,
    Wmts,
    ArcGisRest
};
/**
 * @brief 验证完整选择后形成的不可变来源实例；同一组合可有不同实例身份。
 * @details 所有引用借用本对象，原快照/CRS由实例共同持有。任意合法线程可读/释放；
 * 关闭后保留不授权联网。地图目标变化或能力重新发现不改变原请求CRS/样式/地址。
 */
class LayerSource
{
public:
    std::uint64_t GetInstanceId() const noexcept;
    LayerSourceKind GetKind() const noexcept; ///< 该不可变实例的协议类型。
    const WmsLayerSelection* GetWmsSelection() const noexcept; ///< 仅 WMS 返回原选择；非 WMS 返回空，不制造虚假能力。
    const XyzSourceSpec* GetXyzSpec() const noexcept; ///< 仅 XYZ 返回创建时的只读模板与网格说明。
    const WmtsLayerSelection* GetWmtsSelection() const noexcept; ///< 仅 WMTS 有值；服务声明默认维度已绑定到此实例。
    const ArcGisLayerSelection* GetArcGisSelection() const noexcept; ///< 仅 ArcGIS 有值；包含实际选定方式，不在后续失败时隐式改换。
    const std::string& GetDisplayName() const noexcept; ///< GUI 和非 GUI 宿主可共同使用的图层名称。
    const std::string& GetFormat() const noexcept; ///< 来源选择的图像格式，不是实际响应通过解码的证明。
    Result<std::array<double, 4>> GetDisplayBounds() const; ///< 来源默认显示轴/原单位的 minX,minY,maxX,maxY；未声明可靠范围则失败。
    const std::shared_ptr<const CrsSnapshot>& GetCrs() const noexcept;
    bool HasRevokedAuthentication() const noexcept; ///< 已撤销的旧来源不能继续刷新；宿主可据此主动移除自己的旧图显示。
    std::shared_ptr<ConnectionAuthentication> GetConnectionAuthentication() const noexcept; ///< 来源所属的不可读密钥句柄，匿名时为空；不因发布或复制来源创建新账号。

private:
    friend class detail::WmsSourceFactory;
    friend class detail::LayerSourceAccess;
    explicit LayerSource(std::shared_ptr<const detail::LayerSourceRecord> record);
    std::shared_ptr<const detail::LayerSourceRecord> record;
};
} // namespace mapweaver
