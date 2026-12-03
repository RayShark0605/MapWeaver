#pragma once
#include <mapweaver/ConnectionAuthentication.h>

#include <mapweaver/CrsSnapshot.h>
#include <array>
#include <utility>

namespace mapweaver
{
namespace detail
{
struct WmtsCatalogRecord;
class WmtsProvider;
}
/** @brief KVP 服务入口或现成的能力文档地址；后者按原 URL 读取，不拼接查询参数。 */
enum class WmtsCapabilitiesBinding
{
    Kvp,
    Document
};
struct WmtsConnectionSpec
{
    std::string url;
    WmtsCapabilitiesBinding binding = WmtsCapabilitiesBinding::Kvp;
    bool allowHttp = false; ///< 只控制调用者直接给出的 HTTP 入口。
    std::shared_ptr<ConnectionAuthentication> authentication; ///< 本连接身份；目录、瓦片与片内点选分别授权。
};
/** @brief WMTS 原始矩阵定义。原点为 SupportedCRS 的原轴序/单位；尺寸分别是像元数和瓦片数。 */
struct WmtsMatrixInfo
{
    std::string identifier;
    double scaleDenominator = 0;
    std::array<double, 2> topLeftCorner{};
    std::uint32_t tileWidth = 0;
    std::uint32_t tileHeight = 0;
    std::uint32_t matrixWidth = 0;
    std::uint32_t matrixHeight = 0;
};
struct WmtsMatrixSetInfo
{
    std::string identifier;
    std::string supportedCrs; ///< 保留服务原文，不用它替换矩阵标识。
    std::shared_ptr<const CrsSnapshot> crs;
    std::vector<WmtsMatrixInfo> matrices;
    Status status = Status::Ok(); ///< CRS/矩阵不可用只影响此集合及使用它的选择。
};
/** @brief 图层链接对某一真实矩阵的有效行列限制，两端均包含。 */
struct WmtsMatrixLimit
{
    std::string matrix;
    std::uint32_t minRow = 0, maxRow = 0, minColumn = 0, maxColumn = 0;
};
struct WmtsMatrixLink
{
    std::string matrixSet;
    std::vector<WmtsMatrixLimit> limits;
    bool hasLimits = false; ///< 存在限制列表时，未列出的矩阵不能请求。
    bool hasLayerBounds = false; ///< 已能将图层声明的范围解释到本矩阵集；它不替代行列限制。
    std::array<double, 4> layerBounds{}; ///< 矩阵集默认显示轴的 minX,minY,maxX,maxY。
    Status status = Status::Ok();
};
struct WmtsStyleInfo
{
    std::string identifier;
    std::string title;
    bool isDefault = false;
};
/** @brief 能力中声明的包络，四值为 lower[0]、lower[1]、upper[0]、upper[1]，保留原 CRS 轴序。 */
struct WmtsDeclaredBounds
{
    std::string crsIdentifier;
    std::array<double, 4> bounds{};
};
struct WmtsDimensionInfo
{
    std::string identifier;
    bool hasDefault = false;
    std::string defaultValue;
    std::vector<std::string> values;
};
enum class WmtsResourceKind
{
    Tile,
    FeatureInfo
};
/** @brief 由一次 WMTS 能力发现返回的 REST 候选。id 仅标识该快照的此条声明，不能跨重新发现保存。
 * displayLabel 只用于人类区分候选，不含原始主机、路径字面量或查询值，不作为网络地址或选择键。 */
struct WmtsResourceTemplateInfo
{
    std::uint64_t id = 0;
    WmtsResourceKind kind = WmtsResourceKind::Tile;
    std::string format, displayLabel;
    std::vector<std::string> dimensionPlaceholders; ///< 仅列出能够与该图层维度声明对应的占位符原名。
};
/** @brief 一个服务图层的真实可选组合；不以第一个矩阵或第一个维度值作为默认。 */
struct WmtsLayerInfo
{
    std::string identifier;
    std::string title;
    std::vector<WmtsStyleInfo> styles;
    std::vector<std::string> formats;
    std::vector<std::string> infoFormats;
    std::vector<WmtsDimensionInfo> dimensions;
    std::vector<WmtsMatrixLink> links;
    std::vector<WmtsDeclaredBounds> declaredBounds;
    Status status = Status::Ok();
    std::vector<WmtsResourceTemplateInfo> resourceTemplates;
    bool hasTileKvp = false, hasFeatureInfoKvp = false;
};
struct WmtsLayerSelection;
/** @brief 发现完成的不可变能力，持有快照即可跨线程读取，关闭后不授予联网资格。 */
class WmtsSourceSnapshot
{
public:
    const std::vector<WmtsLayerInfo>& GetLayers() const noexcept;
    const WmtsConnectionSpec& GetConnectionSpec() const noexcept; ///< 发现时的连接设置，包含当时指定的可选身份句柄；不返回跳转后的地址或凭据明文。
    const std::vector<WmtsMatrixSetInfo>& GetMatrixSets() const noexcept;
    std::uint64_t GetSourceId() const noexcept;
    /** @brief 列出能表达此图层、样式、矩阵集、维度和指定操作格式的模板 ID；不取图、不因选了 KVP 隐去 REST 候选。
     * 参数须绑定本快照，缺少必要维度或选择无效时返回空列表。返回顺序与该图层的能力声明顺序相同。 */
    std::vector<std::uint64_t> GetEligibleResourceTemplates(const WmtsLayerSelection& selection, WmtsResourceKind kind, const std::string& format) const;
private:
    friend class detail::WmtsProvider;
    explicit WmtsSourceSnapshot(std::shared_ptr<const detail::WmtsCatalogRecord> record);
    std::shared_ptr<const detail::WmtsCatalogRecord> record;
};
/** @brief 自动仅在已声明的绑定中确定一种，不因请求失败再盲目改协议。 */
enum class WmtsTileBinding
{
    Automatic,
    Kvp,
    Rest
};
struct WmtsLayerSelection
{
    std::shared_ptr<const WmtsSourceSnapshot> source;
    std::string layer, style, format, matrixSet; ///< 每个字段都是服务的真实标识或 MIME。
    std::vector<std::pair<std::string, std::string>> dimensions; ///< 明确单值；未填写的维度只采用服务声明的默认值。
    WmtsTileBinding binding = WmtsTileBinding::Automatic;
    std::uint64_t tileTemplateId = 0; ///< 0 表示未指定。Automatic 优先使用 KVP；给定本图层候选 ID 时仅该地图操作改用此 REST 模板。
    std::vector<std::pair<std::string, std::uint64_t>> featureInfoTemplateIds; ///< 每种点查 MIME 可单独选择一个非零 REST 模板；不替地图或其他信息格式选绑定。
};
}
