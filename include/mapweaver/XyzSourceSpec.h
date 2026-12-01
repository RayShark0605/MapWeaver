#pragma once
#include <mapweaver/ConnectionAuthentication.h>

#include <mapweaver/CrsSnapshot.h>
#include <array>
#include <utility>
#include <vector>

namespace mapweaver
{
enum class XyzGridKind
{
    WebMercator,
    Regional
};
/** @brief 一个区域网格层级；zoom 是模板中的真实数字，并非数组下标或矩阵大小的指数。 */
struct XyzGridLevel
{
    std::uint32_t zoom = 0;
    double resolution = 0; ///< 每个逻辑网格像元的来源 CRS 显示轴单位。
    std::uint32_t matrixWidth = 0, matrixHeight = 0; ///< 完整矩阵的瓦片列数、行数。
    bool hasLimits = false;
    std::array<std::uint32_t, 4> limits{}; ///< 从左上计算的 minColumn,minRow,maxColumn,maxRow，包含两端；不改反向行的基准。
};
/** @brief XYZ 的逻辑瓦片网格，不从图像尺寸、URL 或 GUI 设备像素比猜测。 */
struct XyzGridSpec
{
    XyzGridKind kind = XyzGridKind::WebMercator;
    std::array<double, 2> origin{}; ///< Regional 的左上原点，按来源 CRS 默认显示 X/Y 顺序。
    std::uint32_t tileWidth = 256, tileHeight = 256; ///< 每片逻辑像元数，不是高清图的编码宽高。
    std::vector<XyzGridLevel> levels; ///< Regional 的全部可用层级；允许非连续 z 及非二次幂矩阵，不再叠加预设的 minZoom/maxZoom。
    bool hasDisplayBounds = false;
    std::array<double, 4> displayBounds{}; ///< 可选图层定位范围 minX,minY,maxX,maxY；不改变格网、瓦片位置或请求限界。
};
/**
 * @brief 一条显式 XYZ 栅格来源；创建实例不读取服务目录，也不发送瓦片请求。
 * @details 默认是 EPSG:3857 全球网格。Regional 必须提供由同一 Runtime 解析的二维 CRS 及真实网格。
 * {z}/{x}/{y} 或 {-y} 按选定矩阵展开。普通行从上往下，反向行按实际完整矩阵高度换算。创建后拥有配置副本。
 */
struct XyzSourceSpec
{
    std::string name; ///< 用户可读名称，不作为来源身份或请求地址。
    std::string urlTemplate; ///< HTTP(S) 模板，未识别占位符不会被发送。
    std::shared_ptr<const CrsSnapshot> crs;
    std::uint32_t minZoom = 0; ///< 允许请求的最小级别，含边界。
    std::uint32_t maxZoom = 18; ///< 允许请求的最大级别，含边界；本预设的级别范围为 0—30。
    bool allowHttp = false; ///< 是否接纳调用者提供的明文 HTTP 初始模板。
    std::string format = "image/png"; ///< 接受的图像 MIME；旧预设仍为 PNG。空串显式允许按响应在已支持编码中选择，不猜 URL 后缀。
    std::shared_ptr<ConnectionAuthentication> authentication; ///< 在 Tile 角色下逐地址授权；不将密钥保存在 URL 模板。
    XyzGridSpec grid;
    double servicePixelRatio = 1.0; ///< 每逻辑像元对应的编码像元数，可为分数。两边都须精确对应整数像素（如 256×128 的 1.5× 为 384×192）；不取整、不改变地面覆盖。
    std::vector<std::string> subdomains; ///< {s} 只能占主机名中的完整标签位置；显式清单不是跨主机的凭据授权。
    std::vector<std::pair<std::string, std::string>> constants; ///< 非秘密命名常量，用于路径或查询值；进行一次组件编码，不会作为额外查询键。
    std::string attribution; ///< 来源要求显示的文字，作为纯文本交给宿主，不烧写进 RGBA。
    std::string attributionUrl; ///< 可选署名/使用条款 HTTP(S) 链接，仅作元数据，不自动访问。
};
}
