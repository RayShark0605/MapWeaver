#pragma once
#include <mapweaver/ConnectionAuthentication.h>

#include <mapweaver/CrsSnapshot.h>
#include <array>

namespace mapweaver
{
namespace detail
{
struct ArcGisCatalogRecord;
class ArcGisProvider;
}
/** @brief 已知资源种类；Other 保留真实目录项但不宣称可以栅格出图。 */
enum class ArcGisResourceKind
{
    Directory,
    MapServer,
    ImageServer,
    Other
};
/** @brief 只用于 ImageServer 的动态 TIFF 编码，不是通用压缩算法或 HTTP 内容编码。 */
enum class ArcGisTiffCompression
{
    ServiceDefault, ///< 不发送 compression，不能假设压缩方式一定是 JPEG。
    None, ///< 请求未压缩的 TIFF。
    Jpeg, ///< TIFF 采用 JPEG 压缩，可另选 0—100 的质量。
    Lz77 ///< 请求 ArcGIS 的 LZ77 TIFF 压缩选项。
};
/** @brief 一次读取目录、文件夹或直接服务地址；不会递归预取整台服务器。 */
struct ArcGisConnectionSpec
{
    std::string url;
    bool allowHttp = false; ///< 是否允许初始 HTTP 入口；这不授予明文发送凭据的权限。后续操作和普通跳转单独处理。
    std::shared_ptr<ConnectionAuthentication> authentication; ///< 当次图像引用不继承目录/导出的授权；需单独配置对应角色。
    std::uint32_t defaultMapDpi = 96; ///< MapServer 动态制图的缺省 DPI，必须为正；不改变缓存瓦片或 ImageServer 栅格的物理尺寸。
    std::vector<std::string> signedImageTargetRoots; ///< 当次导出签名图像的附加目标，不是凭据。缺省只允许本连接原点的 HTTPS；跨源或 HTTP 须列出具体 HTTP(S) 原点/路径，按路径段覆盖后代。不得含查询、用户信息或签名。
    std::string signedImageConnectionOrigin; ///< 从目录继续发现子服务时填原始保存连接的 HTTP(S) 原点，不含路径、查询、用户信息；为空则取本次 url 的原点。匿名元数据跳转不会自动扩大许可。
};
struct ArcGisDirectoryEntry
{
    std::string name; ///< 服务声明的文件夹/服务名，不当作图层号。
    std::string serviceType; ///< 保留 MapServer/ImageServer 以及当前不渲染的其他真实类型。
    ArcGisResourceKind kind = ArcGisResourceKind::Other;
    std::string url; ///< 子资源地址，可按需传给 DiscoverArcGis；访问身份须由调用者另外提供，不内嵌于地址。
};
struct ArcGisMapLayerInfo
{
    std::int32_t id = -1;
    std::int32_t parentId = -1;
    std::string name;
    bool defaultVisible = false;
};
struct ArcGisLod
{
    std::uint32_t level = 0; ///< 实际请求标识，不是 lods 的数组位置。
    double resolution = 0; ///< 本级一个像元的地面大小，单位取缓存空间参考。
};
struct ArcGisTileInfo
{
    std::shared_ptr<const CrsSnapshot> crs;
    std::array<double, 2> origin{}; ///< Esri 的 X/Y 原点，非 EPSG 轴序元组。
    std::uint32_t rows = 0, columns = 0;
    std::string format; ///< 服务缓存编码，如 PNG32、JPEG 或 MIXED。
    std::vector<ArcGisLod> lods;
    bool rendered = false; ///< 有可解释网格且是可显示的渲染瓦片；数据/高程瓦片不在此冒充渲染地图。
};
/** @brief 服务根资源发布的时间信息。范围是目录提示，不代表每个时刻有数据，也不是服务本次实际采用的时间。 */
struct ArcGisTimeInfo
{
    bool supportsTime = false; ///< 发现了可解释的时间声明；仅动态出图及该服务提供的识别操作使用 time。
    bool hasExtent = false; ///< timeExtent 两端均为有序的 UTC epoch 毫秒时为 true。
    std::int64_t startUtcMilliseconds = 0, endUtcMilliseconds = 0;
    bool hasLiveData = false; ///< 仅当服务明确报告实时数据。不能据此用本机时钟代替服务默认值。
};
/** @brief 一次 ArcGIS REST 资源响应的不可变快照。所有借用值在持有本对象期间有效；关闭后仍可读取。 */
class ArcGisSourceSnapshot
{
public:
    ArcGisResourceKind GetKind() const noexcept;
    const ArcGisConnectionSpec& GetConnectionSpec() const noexcept;
    const std::string& GetTitle() const noexcept;
    const std::vector<ArcGisDirectoryEntry>& GetEntries() const noexcept;
    const std::vector<ArcGisMapLayerInfo>& GetLayers() const noexcept;
    const std::vector<std::string>& GetExportFormats() const noexcept;
    bool CanUseExportFormat(const std::string& format) const; ///< 服务允许且当前核心可解码的动态格式；不包含只适用于缓存的 MIXED。
    /** @brief 此服务的 exportImage 能否对所选格式请求 JPEG 压缩质量。按声明或有据的操作配置判断；
     * JPGPNG 仍可能返回 PNG，不能据此声称实际输出一定有损或应用了指定质量。 */
    bool CanUseCompressionQuality(const std::string& format) const;
    bool CanUseCompressionQuality(const std::string& format, ArcGisTiffCompression tiffCompression) const; ///< TIFF 只有显式 JPEG 压缩才支持单独的质量。
    const std::string& GetSpatialReferenceJson() const noexcept; ///< 保留服务空间参考的原始字段和值（含历史 WKID）；不保证原空白或键顺序。
    const ArcGisTileInfo& GetTileInfo() const noexcept;
    const ArcGisTimeInfo& GetTimeInfo() const noexcept; ///< 返回借用的能力元数据；寿命与此不可变快照相同。
    bool CanExport() const noexcept;
    bool CanIdentify() const noexcept;
    std::uint64_t GetSourceId() const noexcept;
private:
    friend class detail::ArcGisProvider;
    explicit ArcGisSourceSnapshot(std::shared_ptr<const detail::ArcGisCatalogRecord> record);
    std::shared_ptr<const detail::ArcGisCatalogRecord> record;
};
enum class ArcGisRenderMode
{
    Automatic, ///< 整图优先缓存，否则动态；指定子图层时只允许动态。
    CachedTiles,
    DynamicExport
};
/** @brief 从服务快照创建可复用图层；目录不能加入地图。失败不改场景，不在创建时联网。 */
struct ArcGisLayerSelection
{
    std::shared_ptr<const ArcGisSourceSnapshot> source;
    ArcGisRenderMode mode = ArcGisRenderMode::Automatic;
    std::vector<std::int32_t> layerIds; ///< 仅 MapServer 可用。空=服务整图；非空按实际声明选层，不按树行号。
    std::string format; ///< 动态时为服务协议选项如 png32、jpg；空为从已支持配置中选择。缓存编码不可改写。
    std::uint32_t mapDpi = 0; ///< 0 继承连接（缺省 96），正数覆盖此层。已绑定 MapServer 来源保留实际值，动态出图与识别一致；不发送给瓦片。
    bool hasTimeInstant = false; ///< false 表示采用服务默认且不发送 time；true 必须为支持时间的动态来源，不能将缓存自动换为动态。
    std::int64_t timeUtcMilliseconds = 0; ///< Unix epoch UTC 毫秒，0 是合法时刻；明确选择随该实例的出图、刷新和识别保持不变。
    int compressionQuality = -1; ///< -1 不请求质量；0—100 用于支持的 ImageServer 动态 JPEG/JPGPNG 或明确采用 JPEG 压缩的 TIFF。不是显示透明度，不传入点查或缓存。
    ArcGisTiffCompression tiffCompression = ArcGisTiffCompression::ServiceDefault;
};
}
