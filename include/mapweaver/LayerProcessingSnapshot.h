#pragma once

#include <mapweaver/SceneLayer.h>
#include <mapweaver/ViewSpec.h>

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
/** @brief 同一已选操作的可保留描述；未知精度不填0，不含原生指针、地址或本机路径。 */
struct CoordinateOperationDescription
{
    std::shared_ptr<const CrsSnapshot> sourceCrs;
    std::shared_ptr<const CrsSnapshot> targetCrs;
    DisplayAxisMapping sourceDisplayMapping;
    DisplayAxisMapping targetDisplayMapping;
    std::string identity; ///< 原CRS、操作定义和数据库逻辑身份的SHA-256，不是可执行句柄。
    std::string databaseHash;
    bool hasAccuracy = false;
    double accuracyMetres = 0; ///< 仅hasAccuracy时有效，是后端报告精度，不是影像积分误差保证。
};
/** @brief 实际HTTP请求网格；失败也保留状态，编码尺寸不使用拼接虚拟尺寸。 */
struct SourceRequestResult
{
    PixelGrid grid;
    std::uint32_t encodedWidth = 0;
    std::uint32_t encodedHeight = 0;
    Status status = Status::Ok();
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
