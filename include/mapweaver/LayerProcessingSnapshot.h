#pragma once

#include <mapweaver/SceneLayer.h>
#include <mapweaver/ViewSpec.h>
#include <mapweaver/CoordinateOperationDescription.h>
#include <array>

namespace mapweaver
{
namespace detail
{
class ProcessingFactory;
}
enum class LayerProcessingPath
{
    Direct,
    Warp
};
/** @brief 几何采样覆盖，不由颜色alpha推断；失败的未证区域不得登记为正常无覆盖。 */
enum class CoverageKind
{
    FullCoverage,
    PartialCoverage,
    NoCoverage
};
/** @brief WMS 服务在本次图像的 HTTP Warning 中报告的实际维度值；不是客户端推算，也不是独立验证的测量值。 */
struct WmsReportedDimension
{
    std::string name; ///< 能力声明的维度标识，不含 DIM_ 前缀。
    std::string value, units;
    bool usedNearest = false; ///< true 为最近值提示，false 为默认值提示。
};
/** @brief 成功解释的 TIFF 主图与服务原图的关系，只读随当前请求快照保留。
 * @details 不根据文件名猜测 GeoTIFF，也不把无参考原图的差异记成已验证的零误差。
 * NoData 为源带元数据，须与真实 alpha/独立有效性掩码区分。 */
struct TiffSourceMetadata
{
    bool hasEmbeddedRegistration = false;
    double maximumRegistrationOffsetPixels = 0.0; ///< 仅匹配了内嵌地理声明时有效；四个边缘角点在实际服务源像元坐标中的最大距离。
    bool rasterPixelIsPoint = false; ///< 提供者是否声明 PixelIsPoint；已转换为外边界格网，不应用第二个半像元平移。
    std::uint32_t bitsPerSample = 0, numBands = 0;
    bool associatedAlpha = false, hasIndependentMask = false;
    std::array<bool, 4> hasNoData{{false, false, false, false}};
    std::array<double, 4> noData{{0, 0, 0, 0}};
};
/** @brief 实际HTTP请求网格；失败也保留状态，编码尺寸不使用拼接虚拟尺寸。 */
struct SourceRequestResult
{
    PixelGrid grid;
    std::uint32_t encodedWidth = 0;
    std::uint32_t encodedHeight = 0;
    Status status = Status::Ok();
    std::uint8_t exifOrientation = 0; ///< 已读取的原编码主图方向提示（1—8）；0 表示未提供。照片方向不旋转协议网格。
    bool hasExportIntent = false; ///< ArcGIS 动态分支：grid 为实际返回网格，exportIntent 为请求时的源网格。
    PixelGrid exportIntent;
    bool hasExplicitResponseCrs = false; ///< 动态图的范围明示了 CRS；否则只可使用已明确请求的 imageSR，不由数值猜测。
    std::shared_ptr<const std::vector<WmsReportedDimension>> wmsReportedDimensions; ///< 仅当前成功原片、明确且无矛盾的服务报告。缺项或空指针均表示未知，不表示等于请求值。
    bool hasXyzAddress = false; ///< true 时以下地址取自实际选中的 XYZ 矩阵；行从上向下，模板可能显式反向。
    std::uint32_t xyzZoom = 0, xyzColumn = 0, xyzRowFromTop = 0;
    bool isStaticPreview = false; ///< 本次原片只显示多帧/多页内容规定的静态画布；不是解码错误，不等于已取得或播放其余帧/页。
    bool usedIccProfile = false; ///< 确实用嵌入的 ICC 配置把此原片设备样本转换为线性 sRGB；无配置、拒绝或未解读时不得置真。
    std::shared_ptr<const TiffSourceMetadata> tiff; ///< 只有解码及服务网格校验成功的 TIFF 原片才保留；该指针不是缓存/后续请求标识。
};
/**
 * @brief 每个实例本代处理的只读快照，按原账本计量，可在会话关闭后保留。
 * @details 由FrameLayerResult提供shared_ptr<const>，算法数量记录实际执行而非策略推测。
 * 自然几何覆盖与透明度、请求完成及帧完整性分别解释；不宣称严格区域数学证书。
 */
class LayerProcessingSnapshot
{
public:
    SamplingPolicy requestedPolicy = SamplingPolicy::Automatic;
    LayerProcessingPath path = LayerProcessingPath::Direct;
    CoverageKind coverageKind = CoverageKind::NoCoverage;
    bool hasCoverage = false; ///< false时覆盖尚未建立，不能把coverageKind默认值解释为正常无覆盖。
    CoordinateOperationDescription operation;
    std::vector<SourceRequestResult> requests;
    std::uint64_t numNearestPixels = 0;
    std::uint64_t numBilinearPixels = 0;
    std::uint64_t numAreaPixels = 0;

private:
    friend class detail::ProcessingFactory;
    std::shared_ptr<const void> owner;
};
}
