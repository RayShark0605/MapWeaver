#pragma once

#include <mapweaver/FrameSnapshot.h>

namespace mapweaver
{
/** @brief 一次点击的图层策略。后两种全查策略返回同一有序候选，“选择”由宿主展示，不重复请求。 */
enum class IdentifyMode
{
    CurrentLayer,
    FirstHit,
    AllLayers,
    LayerSelection
};
/** @brief 请求列/行是原帧左上为零的物理像素；不是逻辑控件坐标或源 CRS 坐标。 */
struct IdentifySpec
{
    std::shared_ptr<const FrameSnapshot> frame; ///< 必须是本会话当前已交付的终态帧，入场后持有至收束。
    std::uint64_t instanceId = 0;               ///< 当前层模式下的可见实例；其他模式从帧顶向底遍历可查询层。
    std::uint32_t column = 0;
    std::uint32_t row = 0;
    IdentifyMode mode = IdentifyMode::CurrentLayer;
    std::string infoFormat; ///< 空为自动；显式值须为服务声明的完整受支持 MIME。
    std::uint32_t tolerancePixels = 0; ///< ArcGIS MapServer 点选搜索半径，单位为目标帧物理像素；0 表示点本身，不用于 ImageServer/WMS/WMTS。
};
/** @brief 属性的类型与不失真的 UTF-8 表示；空串和空值不同，不存在的属性不造字段。 */
enum class IdentifyValueKind
{
    Null,
    Text,
    Number,
    Boolean,
    NestedJson
};
struct IdentifyField
{
    std::string name; ///< JSON 名或带命名空间的 XML 名，不用展示名覆盖重复属性。
    IdentifyValueKind kind = IdentifyValueKind::Text;
    std::string value; ///< 字符串为解码文本；数值不强制转 double；嵌套值为 JSON 文本。
};
struct IdentifyRecord
{
    std::string id;              ///< 服务提供的要素标识；未提供时为空，不用数组序号冒充 ID。
    bool propertiesNull = false; ///< GeoJSON properties:null；与空对象不同。
    std::vector<IdentifyField> fields;
};
enum class IdentifyContent
{
    Features,
    Empty,
    Text,
    Failed
};
/** @brief 单实例的真实返回；仅 hasRequest 时原片、片内行列及请求格式有意义。 */
struct IdentifyLayerResult
{
    std::shared_ptr<const LayerSource> source;
    bool hasRequest = false;
    PixelGrid sourceGrid;
    std::uint32_t sourceColumn = 0;
    std::uint32_t sourceRow = 0;
    std::string infoFormat;
    Status status = Status::Ok();
    IdentifyContent content = IdentifyContent::Failed;
    std::vector<IdentifyRecord> records;
    std::string text; ///< 仅 Text 有效；可能是 HTML 源码，宿主必须按不活跃文本展示。
};
namespace detail
{
struct IdentifyJob;
}
/** @brief 一次点击的不可变观察结果。可跨线程只读并在关闭后保留，不代表服务器数据未改变。 */
class IdentifySnapshot
{
  public:
    std::uint64_t sessionId = 0;
    std::uint64_t generation = 0;
    std::uint64_t frameTaskId = 0;
    std::uint64_t revision = 0;
    ViewSpec view; ///< 目标帧的原 CRS、显示轴与物理像素网格。
    std::uint32_t column = 0;
    std::uint32_t row = 0;
    std::vector<IdentifyLayerResult> layers; ///< 自顶向底；正常空、文本与失败不合并。单层出错的终态亦有可读分层诊断。
  private:
    friend struct detail::IdentifyJob;
    std::vector<std::shared_ptr<const void>> retained; ///< 结果和字段存活期间持续归属原 Runtime 账本。
};
} // namespace mapweaver
