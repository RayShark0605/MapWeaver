#pragma once

#include <mapweaver/WmsConnectionSpec.h>
#include <mapweaver/CrsSnapshot.h>
#include <mapweaver/WmsDiagnostic.h>
#include <array>

namespace mapweaver
{
namespace detail
{
struct WmsSourceRecord;
class WmsSourceFactory;
struct WmsCrsListRecord;
class WmsLayerAccess;
} // namespace detail

/** @brief 命名样式；Name才是请求标识，服务缺省样式另由WmsStyleKind表达。 */
struct WmsStyle
{
    std::string name;
    std::string title;
    Status metadataStatus = Status::Ok(); ///< 失败表示该命名样式不可选择，不影响其他样式。
};
/** @brief 能力原始BBOX，bounds为min第一轴/min第二轴/max第一轴/max第二轴。 */
struct WmsBoundingBox
{
    std::string crsIdentifier;
    std::array<double, 4> bounds{}; ///< 遵循实际WMS版本的轴序；不是统一显示X/Y。
};
/** @brief 继承后的维度声明。保留原始单位和值域，不以第一项替代缺失的默认值。 */
struct WmsDimension
{
    std::string name;
    std::string units;
    std::string unitSymbol;
    std::string domain;
    std::string defaultValue;
    bool hasDefault = false;
    bool current = false;
    bool nearestValue = false; ///< 服务可选择最近值；客户端既不舍入请求，也不推算实际选中了哪一项。
    bool multipleValues = false; ///< 不据此启用本批次未提供的多值/区间选择。
    /** @brief 判断单值是否适合发给本维度。allowServerNearest 只允许已声明最近值行为的服务处理数值/时刻，不在本地舍入。
     * @details 校验服务自己的精确默认值时传 false。枚举、支持的区间成员或已声明的 current 仍按原文处理。 */
    bool AcceptsSingleValue(const std::string& value, bool allowServerNearest = true) const;
};
/**
 * @brief 快照中一个真实图层节点的有效继承值；Name/Title不继承。
 * @details layerId只在所属来源快照内有效；parentLayerId为0表示根。
 * name为空是纯分组；非空父层仍可独立请求。重复Name节点有不同身份。
 */
struct WmsLayerInfo
{
    std::uint64_t layerId = 0;
    std::uint64_t parentLayerId = 0;
    std::string name;
    std::string title;
    std::vector<WmsStyle> styles;
    std::vector<WmsBoundingBox> boundingBoxes;
    std::vector<WmsDimension> dimensions;
    std::array<double, 4> geographicBounds{}; ///< 经度西/纬度南/经度东/纬度北，单位度。
    bool hasGeographicBounds = false;
    bool queryable = false; ///< 有效继承值；还需可用 GET 操作、格式和原图请求上下文。
    bool noSubsets = false;
    std::uint32_t fixedWidth = 0; ///< 0表示能力未限定固定像素宽度。
    std::uint32_t fixedHeight = 0;
    Status metadataStatus = Status::Ok(); ///< 失败表示层元数据不足以安全请求；分组不因此丢失。

    /**
     * @brief 取得真实声明顺序的有效CRS标识，只读且不修改请求身份。
     * @details 返回引用依附本层值的寿命；复制层值共享拥有列表和原预算租约。
     * 最后拥有者可在任意合法线程释放，关闭来源/Runtime不使列表悬空。
     */
    const std::vector<std::string>& GetCrsIdentifiers() const noexcept;

private:
    friend class detail::WmsLayerAccess;
    std::shared_ptr<const detail::WmsCrsListRecord> crsList;
};
/** @brief 一个服务CRS候选及后台解释结果；不可解释项保留原标识与明确原因。 */
struct WmsCrsCandidate
{
    std::string identifier;
    std::shared_ptr<const CrsSnapshot> crs;
    Status status = Status::Error(StatusCode::NotReady, OperationStage::Processing, std::string());
};

/**
 * @brief 由本Runtime成功发现创建的不可变能力快照，无Qt或解析器借用。
 * @details 引用访问依附仍持有的快照；任意合法线程可读/释放。会话或Runtime关闭后
 * 数据仍可读且归属原账本，但不授予新工作资格。新发现不改写此对象。
 * 地址与能力标签是未信任业务数据，不应直接写诊断或作为HTML执行。
 */
class WmsSourceSnapshot
{
public:
    std::uint64_t GetSourceId() const noexcept;
    WmsVersion GetVersion() const noexcept;
    const WmsConnectionSpec& GetConnectionSpec() const noexcept;
    bool HasFeatureInfoGet() const noexcept; ///< 有无可用 GetFeatureInfo GET 操作，不代表每层可查询。
    const std::vector<std::string>& GetFeatureInfoFormats() const noexcept; ///< 服务声明的原始格式候选。
    const std::string& GetMapUrl() const noexcept; ///< 已解析并验证的操作地址，不是服务主页。
    const std::vector<WmsLayerInfo>& GetLayers() const noexcept;
    const std::vector<std::string>& GetFormats() const noexcept; ///< GetMap真实候选，未支持格式也保留。
    const std::vector<WmsCrsCandidate>& GetCrsCandidates() const noexcept;
    const std::vector<WmsDiagnostic>& GetDiagnostics() const noexcept; ///< 随快照拥有的有界处理记录。

private:
    friend class detail::WmsSourceFactory;
    explicit WmsSourceSnapshot(std::shared_ptr<const detail::WmsSourceRecord> record);
    std::shared_ptr<const detail::WmsSourceRecord> record;
};
} // namespace mapweaver
