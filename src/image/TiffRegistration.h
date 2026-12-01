#pragma once

#include "../crs/CrsResolver.h"
#include <mapweaver/PixelGrid.h>
#include <array>

namespace mapweaver
{
namespace detail
{
/** @brief 从只读 GTiff 读取得到的整幅栅格地理声明。元数据有债时不能伪造成无声明。 */
struct TiffEmbeddedRegistration
{
    bool hasDeclaration = false;                  ///< 实际读到 GeoKeys、空间参考、地理变换或其他地理依据。
    bool hasUnknownGeoRegistration = false;       ///< 已声明但无法可靠解释的 GCP、其他模型或损坏的地理资料。
    bool hasTransform = false;                    ///< GDAL 已能提供完整栅格边界仿射，不等于四个未初始化的坐标数字。
    PixelGrid grid;                               ///< 真实编码宽高及 GDAL 六项仿射；包括 PixelIsPoint 的规范化结果，不再偏移半像元。
    std::string wkt;                              ///< 后端读得的 WKT，不读旁车，不从服务地址、名称或文件后缀推断。
    std::array<int, 2> dataAxisToCrsAxis{{0, 0}}; ///< GDAL 的两项数据轴到原 CRS 轴索引，一基、正负有意义。
};
enum class TiffRegistrationKind
{
    NotDeclared, ///< 普通已渲染 TIFF 没有内嵌地理声明，仍使用服务的物理原图网格。
    Matched      ///< 按同一 CRS、轴顺序与两幅边界仿射实际核验通过。
};
struct TiffRegistrationMatch
{
    TiffRegistrationKind kind = TiffRegistrationKind::NotDeclared;
    double maximumSourcePixelError = 0.0; ///< 仅 Matched 有意义，为四个外边界角点在源像元空间的最大欧氏距离。
};
/** @brief 比较当次服务物理原图与已渲染 TIFF 的空间声明；绝不调用重投影来弥补 CRS 不同。
 * @param physicalServiceGrid 实际原图外边界格网，坐标属于 operationCrs 的默认显示轴、原单位；不是屏幕网格或原请求猜测范围。
 * @param operationCrs 与原图对应的只读 CRS，ArcGIS 动态导出须采用已确认的返回 CRS。
 * @details 不修改任一地理变换，无声明与无法判同是不同结果。四个角点均须在 0.001 源像元以内（含边界）。
 * 工作线程同步使用已验证的固定资源，取消、到期、资源不足、无法证明 CRS 与仿射冲突分别报告。 */
Result<TiffRegistrationMatch> CheckTiffRegistration(const TiffEmbeddedRegistration& embedded, const PixelGrid& physicalServiceGrid, const CrsSnapshot& operationCrs, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits);
} // namespace detail
} // namespace mapweaver
