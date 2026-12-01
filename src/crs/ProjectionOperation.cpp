#include "ProjectionOperation.h"
#include "../resources/Sha256.h"
#include <proj.h>
#include <cmath>
#include <new>
#include <sstream>

#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG == 201402L, "Production projection owner remains no-Qt C++14");
#else
static_assert(__cplusplus == 201402L, "Production projection owner remains no-Qt C++14");
#endif

namespace mapweaver
{
namespace detail
{
namespace
{
using ProjContext = std::unique_ptr<PJ_CONTEXT, decltype(&proj_context_destroy)>;
using ProjObject = std::unique_ptr<PJ, decltype(&proj_destroy)>;

Status Failure(const StatusCode code, const char* message)
{
    return Status::Error(code, OperationStage::Processing, message);
}

Result<std::string> DescribeUsableOperation(PJ_CONTEXT* const context, PJ* const operation)
{
    if (!proj_coordoperation_is_instantiable(context, operation))
    {
        return Result<std::string>::Failure(Failure(StatusCode::MissingResource, "The coordinate operation requires unavailable resources"));
    }
    if (!proj_pj_info(operation).has_inverse)
    {
        return Result<std::string>::Failure(Failure(StatusCode::UnprovenCrsRelation, "The coordinate operation has no inverse"));
    }
    if (proj_coordoperation_requires_per_coordinate_input_time(context, operation))
    {
        return Result<std::string>::Failure(Failure(StatusCode::MissingCoordinateComponent, "The coordinate operation requires an explicit epoch"));
    }
    const char* const definition = proj_as_proj_string(context, operation, PJ_PROJ_5, nullptr);
    if (!definition)
    {
        return Result<std::string>::Failure(Failure(StatusCode::UnprovenCrsRelation, "The coordinate operation cannot be described"));
    }
    const std::string pipeline(definition);
    if (pipeline.find("proj=cart") != std::string::npos || pipeline.find("proj=helmert") != std::string::npos)
    {
        return Result<std::string>::Failure(Failure(StatusCode::MissingCoordinateComponent, "The coordinate operation requires components beyond the two supplied axes"));
    }
    return Result<std::string>::Success(pipeline);
}

const char* DenyResource(PJ_CONTEXT*, const char*, void*) noexcept
{
    return "mapweaver-denied-resource";
}

PROJ_FILE_HANDLE* DenyOpen(PJ_CONTEXT*, const char*, PROJ_OPEN_ACCESS, void*) noexcept
{
    return nullptr;
}
size_t DenyRead(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*, size_t, void*) noexcept
{
    return 0;
}
size_t DenyWrite(PJ_CONTEXT*, PROJ_FILE_HANDLE*, const void*, size_t, void*) noexcept
{
    return 0;
}
int DenySeek(PJ_CONTEXT*, PROJ_FILE_HANDLE*, long long, int, void*) noexcept
{
    return 0;
}
unsigned long long DenyTell(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*) noexcept
{
    return 0;
}
void DenyClose(PJ_CONTEXT*, PROJ_FILE_HANDLE*, void*) noexcept
{
}
int DenyExists(PJ_CONTEXT*, const char*, void*) noexcept
{
    return 0;
}
int DenyMkdir(PJ_CONTEXT*, const char*, void*) noexcept
{
    return 0;
}
int DenyUnlink(PJ_CONTEXT*, const char*, void*) noexcept
{
    return 0;
}
int DenyRename(PJ_CONTEXT*, const char*, const char*, void*) noexcept
{
    return 0;
}

bool HasKnownGeodeticReference(PJ_CONTEXT* context, const PJ* crs)
{
    const ProjObject geodetic(proj_crs_get_geodetic_crs(context, crs), proj_destroy);
    if (!geodetic)
    {
        return false;
    }
    ProjObject reference(proj_crs_get_datum_ensemble(context, geodetic.get()), proj_destroy);
    auto category = PJ_CATEGORY_DATUM_ENSEMBLE;
    if (!reference)
    {
        reference.reset(proj_crs_get_datum(context, geodetic.get()));
        category = PJ_CATEGORY_DATUM;
    }
    if (!reference)
    {
        return false;
    }
    for (int index = 0; index < 128; index++)
    {
        const char* const authority = proj_get_id_auth_name(reference.get(), index);
        const char* const code = proj_get_id_code(reference.get(), index);
        if (authority == nullptr || code == nullptr)
        {
            break;
        }
        const ProjObject registered(proj_create_from_database(context, authority, code, category, 0, nullptr), proj_destroy);
        if (registered && proj_is_equivalent_to_with_ctx(context, reference.get(), registered.get(), PJ_COMP_EQUIVALENT))
        {
            return true;
        }
    }
    return false;
}
}

struct ProjectionOperation::State
{
    State(AllocationLease lease, std::shared_ptr<const ResourceBundle> resources, std::shared_ptr<const CrsRecord> source,
        std::shared_ptr<const CrsRecord> target) : lease(std::move(lease)), resources(std::move(resources)), source(std::move(source)),
        target(std::move(target)), context(nullptr, proj_context_destroy), operation(nullptr, proj_destroy)
    {
    }
    AllocationLease lease;
    std::shared_ptr<const ResourceBundle> resources;
    std::shared_ptr<const CrsRecord> source;
    std::shared_ptr<const CrsRecord> target;
    ProjContext context;
    ProjObject operation;
    bool identity = false;
    std::string operationIdentity;
    std::string pipeline;
    double accuracyMetres = -1;
    bool separableDisplayAxes = false;
    bool isBallpark = false;
    bool usedFallback = false;
};

ProjectionOperation::ProjectionOperation(std::shared_ptr<State> state) noexcept : state(std::move(state))
{
}

Result<std::shared_ptr<ProjectionOperation>> ProjectionOperation::Create(const CrsSnapshot& source, const CrsSnapshot& target,
    const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context, const CoordinateOperationPolicy policy)
{
    using Output = Result<std::shared_ptr<ProjectionOperation>>;
    if (policy != CoordinateOperationPolicy::Strict && policy != CoordinateOperationPolicy::BestAvailable)
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "Coordinate operation policy is not recognized"));
    }
    if (!context.stop)
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "A current projection work context is required"));
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    const auto sourceRecord = CrsResolver::ShareRecord(source);
    const auto targetRecord = CrsResolver::ShareRecord(target);
    if (!sourceRecord || !targetRecord || sourceRecord->ownerIdentity != targetRecord->ownerIdentity)
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "Projection inputs must belong to the same runtime"));
    }
    if (!resources)
    {
        return Output::Failure(Failure(StatusCode::MissingResource, "Verified projection resources are required"));
    }
    if (sourceRecord->databaseHash != resources->GetDatabaseHash() || targetRecord->databaseHash != resources->GetDatabaseHash())
    {
        return Output::Failure(Failure(StatusCode::ResourceIntegrityMismatch, "Projection resource identities do not match"));
    }
    if (sourceRecord != targetRecord && (sourceRecord->kind == CrsKind::Engineering || targetRecord->kind == CrsKind::Engineering))
    {
        return Output::Failure(Failure(StatusCode::UnprovenCrsRelation, "Independent unknown local references cannot be associated"));
    }
    const bool identity = sourceRecord == targetRecord;
    // 普通三方工作预留不是其内部申请的严格上限；不接入研究用私有资源后端。
    const auto reserved = ledger.TryReserve((identity ? 4096ULL : 64ULL * 1024 * 1024) + sourceRecord->canonicalWkt.size() + targetRecord->canonicalWkt.size());
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    try
    {
        const auto state = std::make_shared<State>(*reserved.GetValue(), resources, sourceRecord, targetRecord);
        state->identity = identity;
        if (!identity)
        {
            state->context.reset(proj_context_create());
            if (!state->context)
            {
                return Output::Failure(Failure(StatusCode::ResourceExhausted, "Projection context could not be created"));
            }
            auto* const native = state->context.get();
            proj_log_level(native, PJ_LOG_NONE);
            proj_context_set_enable_network(native, 0);
            proj_context_set_file_finder(native, DenyResource, nullptr);
            const PROJ_FILE_API fileApi{1, DenyOpen, DenyRead, DenyWrite, DenySeek, DenyTell, DenyClose, DenyExists, DenyMkdir, DenyUnlink, DenyRename};
            if (!proj_context_set_fileapi(native, &fileApi, nullptr))
            {
                return Output::Failure(Failure(StatusCode::InternalError, "Projection file policy could not be configured"));
            }
            // 使用已校验安装数据库的显式原路径。普通SQLite负责文件句柄拥有期，避免全局
            // 三方连接缓存借用已经退出的自定义内存VFS；不设置宿主VFS或全局cleanup。
            const char* const auxiliaryDatabases[]{nullptr};
            proj_context_set_autoclose_database(native, 1);
            if (!proj_context_set_database_path(native, resources->GetDatabasePath().c_str(), auxiliaryDatabases, nullptr))
            {
                return Output::Failure(Failure(StatusCode::MissingResource, "Verified projection database could not be opened"));
            }
            const char* const wktOptions[]{"STRICT=YES", nullptr};
            const ProjObject sourceObject(proj_create_from_wkt(native, sourceRecord->canonicalWkt.c_str(), wktOptions, nullptr, nullptr), proj_destroy);
            const ProjObject targetObject(proj_create_from_wkt(native, targetRecord->canonicalWkt.c_str(), wktOptions, nullptr, nullptr), proj_destroy);
            if (!sourceObject || !targetObject)
            {
                return Output::Failure(Failure(StatusCode::InvalidCrs, "Projection inputs could not be reconstructed"));
            }
            // hasRegisteredReference只说明整个CRS有数据库身份；自定义投影无顶层编号
            // 并不等于未知参考。其原datum/ensemble按实际定义与固定数据库核对。
            if ((!sourceRecord->hasRegisteredReference && !HasKnownGeodeticReference(native, sourceObject.get()))
                || (!targetRecord->hasRegisteredReference && !HasKnownGeodeticReference(native, targetObject.get())))
            {
                return Output::Failure(Failure(StatusCode::UnprovenCrsRelation, "A custom coordinate system has no verified geodetic reference"));
            }
            const std::unique_ptr<PJ_OPERATION_FACTORY_CONTEXT, decltype(&proj_operation_factory_context_destroy)> factory(
                proj_create_operation_factory_context(native, nullptr), proj_operation_factory_context_destroy);
            if (!factory)
            {
                return Output::Failure(Failure(StatusCode::ResourceExhausted, "Projection selection could not be created"));
            }
            const bool bestAvailable = policy == CoordinateOperationPolicy::BestAvailable;
            proj_operation_factory_context_set_allow_ballpark_transformations(native, factory.get(), bestAvailable ? 1 : 0);
            proj_operation_factory_context_set_grid_availability_use(native, factory.get(), PROJ_GRID_AVAILABILITY_IGNORED);
            const std::unique_ptr<PJ_OBJ_LIST, decltype(&proj_list_destroy)> candidates(
                proj_create_operations(native, sourceObject.get(), targetObject.get(), factory.get()), proj_list_destroy);
            if (!candidates || proj_list_get_count(candidates.get()) == 0)
            {
                return Output::Failure(Failure(StatusCode::UnprovenCrsRelation, bestAvailable ? "No coordinate operation is available for these references" : "No non-ballpark coordinate operation is available"));
            }
            std::string pipeline;
            Status rejection = Failure(StatusCode::UnprovenCrsRelation, "No executable two-dimensional coordinate operation is available");
            bool hasRejection = false;
            const int numCandidates = bestAvailable ? proj_list_get_count(candidates.get()) : 1;
            for (int pass = 0; pass < (bestAvailable ? 2 : 1) && !state->operation; pass++)
            {
                for (int index = 0; index < numCandidates; index++)
                {
                    if (context.IsStopRequested())
                    {
                        return Output::Failure(context.GetStopStatus());
                    }
                    ProjObject candidate(proj_list_get(native, candidates.get(), index), proj_destroy);
                    if (!candidate)
                    {
                        return Output::Failure(Failure(StatusCode::InternalError, "A coordinate operation candidate could not be read"));
                    }
                    const bool isBallpark = proj_coordoperation_has_ballpark_transformation(native, candidate.get()) != 0;
                    if (isBallpark != (pass == 1))
                    {
                        continue;
                    }
                    const auto described = DescribeUsableOperation(native, candidate.get());
                    if (!described.IsSuccess())
                    {
                        if (!bestAvailable)
                        {
                            return Output::Failure(described.GetStatus());
                        }
                        if (!hasRejection)
                        {
                            rejection = described.GetStatus();
                            hasRejection = true;
                        }
                        continue;
                    }
                    pipeline = *described.GetValue();
                    state->operation = std::move(candidate);
                    state->isBallpark = isBallpark;
                    state->usedFallback = isBallpark || index != 0;
                    break;
                }
            }
            if (!state->operation)
            {
                return Output::Failure(rejection);
            }
            bool separable = true;
            std::istringstream tokens(pipeline);
            std::string token;
            while (tokens >> token)
            {
                if (!token.empty() && token[0] == '+')
                {
                    token.erase(0, 1);
                }
                if (token.compare(0, 5, "proj=") == 0 && token != "proj=pipeline" && token != "proj=noop" && token != "proj=axisswap"
                    && token != "proj=unitconvert" && token != "proj=longlat" && token != "proj=latlong" && token != "proj=merc" && token != "proj=webmerc")
                {
                    separable = false;
                }
                if (token.compare(0, 6, "order=") == 0 && token != "order=1,2" && token != "order=2,1")
                {
                    separable = false;
                }
            }
            state->separableDisplayAxes = separable && sourceRecord->hasDefaultMapping && targetRecord->hasDefaultMapping;
            Sha256 digest;
            const std::array<const std::string*, 4> identityTexts{{&sourceRecord->canonicalWkt, &targetRecord->canonicalWkt, &pipeline, &sourceRecord->databaseHash}};
            for (const auto* text : identityTexts)
            {
                digest.Update(reinterpret_cast<const unsigned char*>(text->data()), text->size());
                digest.Update(reinterpret_cast<const unsigned char*>("\0"), 1);
            }
            state->operationIdentity = digest.Finish();
            state->accuracyMetres = proj_coordoperation_get_accuracy(native, state->operation.get());
            state->pipeline = std::move(pipeline);
        }
        if (identity)
        {
            state->separableDisplayAxes = sourceRecord->hasDefaultMapping;
            Sha256 digest;
            digest.Update(reinterpret_cast<const unsigned char*>(sourceRecord->canonicalWkt.data()), sourceRecord->canonicalWkt.size());
            state->operationIdentity = digest.Finish();
            state->accuracyMetres = 0;
        }
        if (context.IsStopRequested())
        {
            return Output::Failure(context.GetStopStatus());
        }
        return Output::Success(std::shared_ptr<ProjectionOperation>(new ProjectionOperation(state)));
    }
    catch (const std::bad_alloc&)
    {
        return Output::Failure(Failure(StatusCode::ResourceExhausted, "Projection preparation memory could not be allocated"));
    }
}

const std::string& ProjectionOperation::GetPipeline() const noexcept
{
    return state->pipeline;
}
Result<std::shared_ptr<ProjectionOperation>> ProjectionOperation::Restore(const std::string& pipeline, const std::shared_ptr<const ResourceBundle>& resources, BudgetLedger ledger, const WorkContext& context)
{
    using Output = Result<std::shared_ptr<ProjectionOperation>>;
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    const auto reserved = ledger.TryReserve(pipeline.empty() ? 4096 : 64ULL * 1024 * 1024);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto restored = std::make_shared<State>(*reserved.GetValue(), resources, nullptr, nullptr);
    restored->identity = pipeline.empty();
    if (!restored->identity)
    {
        restored->context.reset(proj_context_create());
        auto* const native = restored->context.get();
        if (!native || !resources)
        {
            return Output::Failure(Failure(StatusCode::MissingResource, "点选坐标资源不可用"));
        }
        proj_log_level(native, PJ_LOG_NONE);
        proj_context_set_enable_network(native, 0);
        proj_context_set_file_finder(native, DenyResource, nullptr);
        const PROJ_FILE_API files{1, DenyOpen, DenyRead, DenyWrite, DenySeek, DenyTell, DenyClose, DenyExists, DenyMkdir, DenyUnlink, DenyRename};
        const char* const auxiliary[]{nullptr};
        proj_context_set_autoclose_database(native, 1);
        if (!proj_context_set_fileapi(native, &files, nullptr) || !proj_context_set_database_path(native, resources->GetDatabasePath().c_str(), auxiliary, nullptr))
        {
            return Output::Failure(Failure(StatusCode::MissingResource, "无法打开已核验的原图坐标资源"));
        }
        restored->operation.reset(proj_create(native, pipeline.c_str()));
        if (!restored->operation)
        {
            return Output::Failure(Failure(StatusCode::NoCoordinateOperation, "无法恢复生成该图时的坐标操作"));
        }
    }
    return Output::Success(std::shared_ptr<ProjectionOperation>(new ProjectionOperation(restored)));
}

Result<std::array<double, 2>> ProjectionOperation::Transform(const ProjectionDirection direction, const std::array<double, 2>& point, const WorkContext& context) const
{
    using Output = Result<std::array<double, 2>>;
    if (!context.stop)
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "A current projection work context is required"));
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (!state || (direction != ProjectionDirection::Forward && direction != ProjectionDirection::Inverse) || !std::isfinite(point[0]) || !std::isfinite(point[1]))
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "Projection direction or input point is invalid"));
    }
    std::array<double, 2> output = point;
    int nativeError = 0;
    if (!state->identity)
    {
        proj_errno_reset(state->operation.get());
        const auto transformed = proj_trans(state->operation.get(), direction == ProjectionDirection::Forward ? PJ_FWD : PJ_INV, proj_coord(point[0], point[1], 0, HUGE_VAL));
        nativeError = proj_errno(state->operation.get());
        output = {{transformed.xy.x, transformed.xy.y}};
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (nativeError != 0 || !std::isfinite(output[0]) || !std::isfinite(output[1]))
    {
        const auto code = nativeError == PROJ_ERR_COORD_TRANSFM_MISSING_TIME ? StatusCode::MissingCoordinateComponent
            : nativeError >= PROJ_ERR_OTHER ? StatusCode::InternalError : StatusCode::OutsideDomain;
        return Output::Failure(Failure(code, "The selected coordinate operation could not transform this point"));
    }
    return Output::Success(output);
}
Result<std::array<double, 4>> ProjectionOperation::TransformBounds(const std::array<double, 4>& nativeBounds, const WorkContext& context) const
{
    using Output = Result<std::array<double, 4>>;
    if (!context.stop || !state || !std::isfinite(nativeBounds[0]) || !std::isfinite(nativeBounds[1]) || !std::isfinite(nativeBounds[2]) || !std::isfinite(nativeBounds[3])
        || nativeBounds[0] >= nativeBounds[2] || nativeBounds[1] >= nativeBounds[3])
    {
        return Output::Failure(Failure(StatusCode::InvalidArgument, "Projection bounds are invalid"));
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    auto output = nativeBounds;
    int success = 1;
    if (!state->identity)
    {
        proj_errno_reset(state->operation.get());
        success = proj_trans_bounds(state->context.get(), state->operation.get(), PJ_FWD, nativeBounds[0], nativeBounds[1], nativeBounds[2], nativeBounds[3],
            &output[0], &output[1], &output[2], &output[3], 64);
    }
    if (context.IsStopRequested())
    {
        return Output::Failure(context.GetStopStatus());
    }
    if (!success || !std::isfinite(output[0]) || !std::isfinite(output[1]) || !std::isfinite(output[2]) || !std::isfinite(output[3]))
    {
        return Output::Failure(Failure(StatusCode::UnprovenGeometry, "The complete transformed boundary could not be interpreted"));
    }
    return Output::Success(output);
}
const std::string& ProjectionOperation::GetIdentity() const noexcept
{
    return state->operationIdentity;
}
double ProjectionOperation::GetAccuracyMetres() const noexcept
{
    return state->accuracyMetres;
}
void ProjectionOperation::FillDescription(CoordinateOperationDescription& description) const
{
    description.identity = state->operationIdentity;
    description.databaseHash = state->resources->GetDatabaseHash();
    description.hasAccuracy = std::isfinite(state->accuracyMetres) && state->accuracyMetres >= 0;
    description.accuracyMetres = description.hasAccuracy ? state->accuracyMetres : 0;
    description.isBallpark = state->isBallpark;
    description.usedFallback = state->usedFallback;
}
bool ProjectionOperation::HasSeparableDisplayAxes() const noexcept
{
    return state->separableDisplayAxes;
}
}
}
