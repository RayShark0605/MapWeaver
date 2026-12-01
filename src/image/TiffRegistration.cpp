#include "TiffRegistration.h"
#include "../crs/DirectGridPlan.h"
#include "../resources/DatabaseVfs.h"
#include <proj.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace mapweaver
{
namespace detail
{
namespace
{
using MatchResult = Result<TiffRegistrationMatch>;
using ProjObject = std::unique_ptr<PJ, decltype(&proj_destroy)>;
using ProjContext = std::unique_ptr<PJ_CONTEXT, decltype(&proj_context_destroy)>;

Status RegistrationError(const StatusCode code, const char* message)
{
    return Status::Error(code, OperationStage::Processing, message);
}

const char* DenyFile(PJ_CONTEXT*, const char*, void*) noexcept
{
    return "mapweaver-unavailable-resource";
}

bool SameUnit(const double first, const double second)
{
    // 只容许 WKT 原单位常数的末位表示差异，不将英尺、米、度或弧度缩放成同一个 CRS。
    return std::isfinite(first) && std::isfinite(second) && first > 0.0 && second > 0.0 && std::abs(first - second) <= 1e-14 * std::max(first, second);
}

bool SameSemanticDefinition(PJ_CONTEXT* context, const PJ* first, const PJ* second)
{
    return proj_is_equivalent_to_with_ctx(context, first, second, PJ_COMP_EQUIVALENT_EXCEPT_AXIS_ORDER_GEOGCRS) != 0;
}

bool ConfirmedWebMercatorAlias(PJ_CONTEXT* context, const PJ* first, const PJ* second)
{
    // 此历史 Esri 别名的后继已在本项目 ArcGIS 解析路径使用。不同数据库里“同名”不是凭据；
    // 先比较这两个独立完整对象与固定库的实际新旧定义，再确认确实是一对，而不是按文本匹配裸码。
    const ProjObject modern(proj_create_from_database(context, "EPSG", "3857", PJ_CATEGORY_CRS, 0, nullptr), proj_destroy);
    const ProjObject historical(proj_create_from_database(context, "ESRI", "102100", PJ_CATEGORY_CRS, 0, nullptr), proj_destroy);
    if (!modern || !historical)
    {
        return false;
    }
    return (SameSemanticDefinition(context, first, modern.get()) && SameSemanticDefinition(context, second, historical.get())) || (SameSemanticDefinition(context, first, historical.get()) && SameSemanticDefinition(context, second, modern.get()));
}

Status CheckSameCrs(const CrsRecord& service, const CrsRecord& image, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger& ledger, const WorkContext& work)
{
    if (service.databaseHash != image.databaseHash || service.databaseHash != resources->GetDatabaseHash())
    {
        return RegistrationError(StatusCode::ResourceIntegrityMismatch, "TIFF 与服务的坐标参考解释使用了不同的数据库身份");
    }
    if (service.kind != image.kind || service.kind == CrsKind::Engineering || (!service.hasRegisteredReference && !image.hasRegisteredReference))
    {
        return RegistrationError(StatusCode::UnprovenCrsRelation, "无法证明 TIFF 与服务采用同一参考；不把独立工程坐标系或不同类型按名称关联");
    }
    if (!service.hasDefaultMapping || !image.hasDefaultMapping || service.axes.size() != 2 || image.axes.size() != 2)
    {
        return RegistrationError(StatusCode::UnprovenCrsRelation, "TIFF 或服务不能提供已解释的二维显示轴");
    }
    const auto& serviceMapping = service.defaultMapping;
    const auto& imageMapping = image.defaultMapping;
    if (!SameUnit(service.axes[serviceMapping.xAxisIndex].unitToSi, image.axes[imageMapping.xAxisIndex].unitToSi) ||
        !SameUnit(service.axes[serviceMapping.yAxisIndex].unitToSi, image.axes[imageMapping.yAxisIndex].unitToSi))
    {
        return RegistrationError(StatusCode::UnprovenCrsRelation, "TIFF 与服务的物理坐标轴单位不同");
    }
    if (service.hasRegisteredReference && image.hasRegisteredReference && service.referenceIdentity == image.referenceIdentity)
    {
        return Status::Ok();
    }
    // PROJ 的权威对象和其 WKT2 往返可能只在 datum ensemble 成员的元数据上不同；
    // 不能把 WKT/自制 identity 字符串不相等当成 CRS 冲突，也不能用可生成坐标操作当作相等。
    const auto nativeLease = ledger.TryReserve(256 * 1024 + 8 * (service.canonicalWkt.size() + image.canonicalWkt.size()));
    if (!nativeLease.IsSuccess())
    {
        return nativeLease.GetStatus();
    }
    DatabaseVfs vfs(resources);
    const ProjContext context(proj_context_create(), proj_context_destroy);
    if (!vfs.IsRegistered() || !context)
    {
        return RegistrationError(StatusCode::ResourceExhausted, "无法建立有界的 TIFF 坐标参考比较上下文");
    }
    proj_log_level(context.get(), PJ_LOG_NONE);
    proj_context_set_enable_network(context.get(), 0);
    proj_context_set_file_finder(context.get(), DenyFile, nullptr);
    // 此上下文只比较内存中的自包含 WKT。数据库由下面已验证的 SQLite VFS 提供，其他资源不允许回退宿主文件。
    const auto denyPath = [](PJ_CONTEXT*, const char*, void*)
    { return 0; };
    const PROJ_FILE_API files{1,
                              [](PJ_CONTEXT*, const char*, PROJ_OPEN_ACCESS, void*) -> PROJ_FILE_HANDLE*
                              { return nullptr; },
                              [](PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*, std::size_t, void*) -> std::size_t
                              { return 0; },
                              [](PJ_CONTEXT*, PROJ_FILE_HANDLE*, const void*, std::size_t, void*) -> std::size_t
                              { return 0; },
                              [](PJ_CONTEXT*, PROJ_FILE_HANDLE*, long long, int, void*)
                              { return 0; },
                              [](PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*) -> unsigned long long
                              { return 0; },
                              [](PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*) {}, denyPath, denyPath, denyPath,
                              [](PJ_CONTEXT*, const char*, const char*, void*)
                              { return 0; }};
    if (!proj_context_set_fileapi(context.get(), &files, nullptr))
    {
        return RegistrationError(StatusCode::MissingResource, "TIFF 坐标参考比较不能禁止外部文件回退");
    }
    proj_context_set_sqlite3_vfs_name(context.get(), vfs.GetName());
    const char* const noAuxiliary[] = {nullptr};
    if (!proj_context_set_database_path(context.get(), "mapweaver-proj.db", noAuxiliary, nullptr))
    {
        return RegistrationError(StatusCode::MissingResource, "TIFF 坐标参考比较无法使用已核验的 PROJ 数据库");
    }
    if (work.IsStopRequested())
    {
        return work.GetStopStatus();
    }
    const char* const options[] = {"STRICT=YES", nullptr};
    const ProjObject serviceDefinition(proj_create_from_wkt(context.get(), service.canonicalWkt.c_str(), options, nullptr, nullptr), proj_destroy);
    const ProjObject imageDefinition(proj_create_from_wkt(context.get(), image.canonicalWkt.c_str(), options, nullptr, nullptr), proj_destroy);
    if (!serviceDefinition || !imageDefinition)
    {
        return RegistrationError(StatusCode::UnprovenCrsRelation, "TIFF 或服务的完整坐标参考无法重建");
    }
    const bool equal = SameSemanticDefinition(context.get(), serviceDefinition.get(), imageDefinition.get()) || (service.kind == CrsKind::Projected && ConfirmedWebMercatorAlias(context.get(), serviceDefinition.get(), imageDefinition.get()));
    if (work.IsStopRequested())
    {
        return work.GetStopStatus();
    }
    return equal ? Status::Ok() : RegistrationError(StatusCode::UnprovenCrsRelation, "TIFF 与服务不是同一可证明的 CRS；不会用可变换或近似的坐标系替代");
}

bool IsAxisPair(const std::array<int, 2>& map)
{
    return (map[0] == 1 || map[0] == -1) ? (map[1] == 2 || map[1] == -2) : (map[0] == 2 || map[0] == -2) && (map[1] == 1 || map[1] == -1);
}

PixelGrid ToDisplayGrid(const TiffEmbeddedRegistration& embedded, const CrsRecord& image, const CrsRecord& service)
{
    const auto& axes = embedded.dataAxisToCrsAxis;
    const auto& display = image.defaultMapping;
    PixelGrid result = embedded.grid;
    const std::array<std::uint32_t, 2> nativeAxes{{display.xAxisIndex, display.yAxisIndex}};
    const std::array<int, 2> displaySigns{{display.xSign, display.ySign}};
    for (std::size_t i = 0; i < 2; i++)
    {
        const std::size_t sourceAxis = std::abs(axes[0]) == static_cast<int>(nativeAxes[i] + 1) ? 0 : 1;
        const auto serviceAxis = i == 0 ? service.defaultMapping.xAxisIndex : service.defaultMapping.yAxisIndex;
        const double factor = (axes[sourceAxis] < 0 ? -1 : 1) * displaySigns[i] * (image.axes[nativeAxes[i]].unitToSi / service.axes[serviceAxis].unitToSi);
        for (std::size_t k = 0; k < 3; k++)
        {
            result.transform[3 * i + k] = factor * embedded.grid.transform[3 * sourceAxis + k];
        }
    }
    return result;
}
} // namespace

Result<TiffRegistrationMatch> CheckTiffRegistration(const TiffEmbeddedRegistration& embedded, const PixelGrid& physicalServiceGrid, const CrsSnapshot& operationCrs, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, const BudgetLimits& limits)
{
    if (context.IsStopRequested())
    {
        return MatchResult::Failure(context.GetStopStatus());
    }
    if (embedded.hasUnknownGeoRegistration || (!embedded.hasDeclaration && (embedded.hasTransform || !embedded.wkt.empty())))
    {
        return MatchResult::Failure(RegistrationError(StatusCode::UnprovenGeometry, "TIFF 有无法解释或自相矛盾的内嵌地理依据"));
    }
    if (!embedded.hasDeclaration)
    {
        return MatchResult::Success({});
    }
    if (!embedded.hasTransform || embedded.wkt.empty() || !IsAxisPair(embedded.dataAxisToCrsAxis))
    {
        return MatchResult::Failure(RegistrationError(StatusCode::UnprovenGeometry, "TIFF 已声明地理信息，但缺少完整外边界仿射、二维数据轴或坐标参考"));
    }
    if (!resources || !IsPixelGridValid(physicalServiceGrid))
    {
        return MatchResult::Failure(RegistrationError(StatusCode::InvalidArgument, "TIFF 对照需要实际服务原图网格和已验证资源"));
    }
    if (embedded.grid.numColumns != physicalServiceGrid.numColumns || embedded.grid.numRows != physicalServiceGrid.numRows || !IsPixelGridValid(embedded.grid))
    {
        return MatchResult::Failure(RegistrationError(StatusCode::InvalidImage, "TIFF 编码尺寸或内嵌物理仿射与原图不相容"));
    }
    if (embedded.wkt.size() > 65536 || embedded.wkt.size() > limits.numMetadataBytes)
    {
        return MatchResult::Failure(RegistrationError(StatusCode::ResourceExhausted, "TIFF 内嵌空间参考长度超过限额"));
    }
    const auto service = CrsResolver::ShareRecord(operationCrs);
    if (!service || !service->ownerIdentity)
    {
        return MatchResult::Failure(RegistrationError(StatusCode::InvalidArgument, "缺少服务原图对应的 CRS 身份"));
    }
    const auto resolved = CrsResolver::ResolvePrepared({CrsDialect::Wkt, embedded.wkt}, resources, ledger, service->ownerIdentity, context, limits);
    if (!resolved.IsSuccess())
    {
        return MatchResult::Failure(resolved.GetStatus());
    }
    const auto image = CrsResolver::ShareRecord(**resolved.GetValue());
    const auto sameCrs = CheckSameCrs(*service, *image, resources, ledger, context);
    if (!sameCrs.IsSuccess())
    {
        return MatchResult::Failure(sameCrs);
    }
    const auto candidate = ToDisplayGrid(embedded, *image, *service);
    // 直接求两个仿射之差，避免把大原点分别加到两点后再相减而丢掉真实的亚像元位移。
    // 单次规范化：GDAL 已把 PixelIsPoint 换成外边界；此处只解服务格网的 2×2 逆矩阵。
    const auto& source = physicalServiceGrid.transform;
    const double scale = std::max({std::abs(source[1]), std::abs(source[2]), std::abs(source[4]), std::abs(source[5])});
    const double a = source[1] / scale, b = source[2] / scale, c = source[4] / scale, d = source[5] / scale;
    const double determinant = std::fma(a, d, -b * c);
    if (!std::isfinite(determinant) || determinant == 0.0)
    {
        return MatchResult::Failure(RegistrationError(StatusCode::UnprovenGeometry, "服务原图的外边界仿射没有可靠逆变换"));
    }
    std::array<double, 6> delta;
    for (std::size_t k = 0; k < delta.size(); k++)
    {
        delta[k] = candidate.transform[k] - source[k];
    }
    double maximum = 0.0;
    for (const double column : {0.0, static_cast<double>(physicalServiceGrid.numColumns)})
    {
        for (const double row : {0.0, static_cast<double>(physicalServiceGrid.numRows)})
        {
            const double dx = std::fma(delta[1], column, std::fma(delta[2], row, delta[0])) / scale;
            const double dy = std::fma(delta[4], column, std::fma(delta[5], row, delta[3])) / scale;
            const double displacement = std::hypot(std::fma(d, dx, -b * dy) / determinant, std::fma(a, dy, -c * dx) / determinant);
            if (!std::isfinite(displacement) || displacement > 0.001)
            {
                return MatchResult::Failure(RegistrationError(StatusCode::UnprovenGeometry, "TIFF 与服务原图外边界角点的偏差超出 0.001 源像元，或无法可靠比较"));
            }
            maximum = std::max(maximum, displacement);
        }
    }
    if (context.IsStopRequested())
    {
        return MatchResult::Failure(context.GetStopStatus());
    }
    return MatchResult::Success({TiffRegistrationKind::Matched, maximum});
}
} // namespace detail
} // namespace mapweaver
