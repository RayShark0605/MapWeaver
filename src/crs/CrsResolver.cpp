#include "CrsResolver.h"
#include "CrsCatalogResolver.h"
#include "../resources/DatabaseVfs.h"

#include <proj.h>
#include <proj/internal/vendor/nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace mapweaver
{
namespace detail
{
namespace
{
using Json = nlohmann::json;
using ProjObject = std::unique_ptr<PJ, decltype(&proj_destroy)>;
using ProjContext = std::unique_ptr<PJ_CONTEXT, decltype(&proj_context_destroy)>;

Status CrsFailure(const StatusCode code, const char* diagnostic)
{
    return Status::Error(code, OperationStage::Processing, diagnostic);
}
const char* DenyResource(PJ_CONTEXT*, const char*, void*) noexcept
{
    // finder不再搜索回落；额外fileapi也拒绝文件打开。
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

bool IsValidUtf8(const std::string& text)
{
    for (std::size_t index = 0; index < text.size(); index++)
    {
        const auto first = static_cast<unsigned char>(text[index]);
        if (first < 0x80)
        {
            continue;
        }
        const unsigned numContinuations = first >= 0xc2 && first <= 0xdf ? 1 : (first >= 0xe0 && first <= 0xef ? 2 : (first >= 0xf0 && first <= 0xf4 ? 3 : 0));
        if (numContinuations == 0 || text.size() - index <= numContinuations)
        {
            return false;
        }
        std::uint32_t codePoint = first & (numContinuations == 1 ? 0x1f : (numContinuations == 2 ? 0x0f : 0x07));
        for (unsigned continuation = 0; continuation < numContinuations; continuation++)
        {
            index++;
            const auto next = static_cast<unsigned char>(text[index]);
            if ((next & 0xc0) != 0x80)
            {
                return false;
            }
            codePoint = (codePoint << 6) | (next & 0x3f);
        }
        const std::uint32_t minimum = numContinuations == 1 ? 0x80 : (numContinuations == 2 ? 0x800 : 0x10000);
        if (codePoint < minimum || codePoint > 0x10ffff || (codePoint >= 0xd800 && codePoint <= 0xdfff))
        {
            return false;
        }
    }
    return true;
}

Status ValidateInput(const CrsDefinition& definition, const BudgetLimits& limits)
{
    if (definition.text.empty() || definition.text.size() > 65536 || definition.text.find('\0') != std::string::npos || !IsValidUtf8(definition.text))
    {
        return CrsFailure(StatusCode::InvalidArgument, "CRS definition length or encoding is invalid");
    }
    if (definition.dialect != CrsDialect::Authority && definition.dialect != CrsDialect::Wkt && definition.dialect != CrsDialect::ProjJson && definition.dialect != CrsDialect::Proj)
    {
        return CrsFailure(StatusCode::InvalidArgument, "Unknown CRS dialect");
    }
    int depth = 0;
    std::uint64_t numNodes = 0;
    bool quoted = false;
    bool escaped = false;
    for (const auto character : definition.text)
    {
        if (character == '"' && !escaped)
        {
            quoted = !quoted;
        }
        if (!quoted)
        {
            if (character == '[' || character == '{' || character == '(')
            {
                depth++;
                numNodes++;
                if (depth > 64 || static_cast<std::uint64_t>(depth) > limits.numTraversalDepth || numNodes > limits.numTraversalNodes)
                {
                    return CrsFailure(StatusCode::ResourceExhausted, "CRS syntax nesting limit exceeded");
                }
            }
            else if (character == ']' || character == '}' || character == ')')
            {
                depth--;
                if (depth < 0)
                {
                    return CrsFailure(StatusCode::InvalidCrs, "CRS syntax is not balanced");
                }
            }
        }
        escaped = definition.dialect == CrsDialect::ProjJson && character == '\\' && !escaped;
    }
    if (depth != 0 || quoted)
    {
        return CrsFailure(StatusCode::InvalidCrs, "CRS syntax is not balanced");
    }
    if (definition.dialect == CrsDialect::Proj)
    {
        for (const auto* keyword : {"+init=", "+nadgrids=", "+geoidgrids=", "+file=", "+catalog="})
        {
            if (definition.text.find(keyword) != std::string::npos)
            {
                return CrsFailure(StatusCode::MissingResource, "CRS text cannot authorize external resources");
            }
        }
        if (definition.text.find("+type=crs") == std::string::npos || definition.text.find("+proj=pipeline") != std::string::npos)
        {
            return CrsFailure(StatusCode::InvalidCrs, "A coordinate operation is not a CRS");
        }
    }
    return Status::Ok();
}

ProjObject ParseAuthority(PJ_CONTEXT* context, std::string text)
{
    const std::string urn = "urn:ogc:def:crs:";
    const std::string uri = "http://www.opengis.net/def/crs/";
    const std::string secureUri = "https://www.opengis.net/def/crs/";
    std::string authority;
    std::string code;
    if (text.compare(0, urn.size(), urn) == 0)
    {
        text.erase(0, urn.size());
        const auto first = text.find(':');
        const auto last = text.rfind(':');
        if (first == std::string::npos || first == last || (text.substr(first + 1, last - first - 1) != "" && text.substr(first + 1, last - first - 1) != "0"))
        {
            return ProjObject(nullptr, proj_destroy);
        }
        authority = text.substr(0, first);
        code = text.substr(last + 1);
    }
    else if (text.compare(0, uri.size(), uri) == 0 || text.compare(0, secureUri.size(), secureUri) == 0)
    {
        text.erase(0, text.compare(0, uri.size(), uri) == 0 ? uri.size() : secureUri.size());
        const auto first = text.find('/');
        const auto last = text.rfind('/');
        if (first == std::string::npos || first == last || text.substr(first + 1, last - first - 1) != "0")
        {
            return ProjObject(nullptr, proj_destroy);
        }
        authority = text.substr(0, first);
        code = text.substr(last + 1);
    }
    else
    {
        const auto separator = text.find(':');
        if (separator == std::string::npos || text.find(':', separator + 1) != std::string::npos)
        {
            return ProjObject(nullptr, proj_destroy);
        }
        authority = text.substr(0, separator);
        code = text.substr(separator + 1);
    }
    const auto isIdentifier = [](const std::string& value)
    {
        return !value.empty() && std::all_of(value.begin(), value.end(), [](const char character)
                                             {
                                                 return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '_' || character == '-';
                                             });
    };
    if (!isIdentifier(authority) || !isIdentifier(code))
    {
        return ProjObject(nullptr, proj_destroy);
    }
    return ProjObject(proj_create_from_database(context, authority.c_str(), code.c_str(), PJ_CATEGORY_CRS, 0, nullptr), proj_destroy);
}

Json GetReferenceComponents(const Json& object)
{
    Json reference = Json::object();
    if (object.contains("datum_ensemble"))
    {
        reference["datum_ensemble"] = object.at("datum_ensemble");
    }
    else if (object.contains("datum"))
    {
        reference["datum"] = object.at("datum");
    }
    if (object.contains("prime_meridian"))
    {
        reference["prime_meridian"] = object.at("prime_meridian");
    }
    return reference;
}

bool FitsJsonBudget(const Json& value, const std::uint32_t depth, std::uint64_t& numNodes, const BudgetLimits& limits)
{
    if (depth > 64 || depth > limits.numTraversalDepth || numNodes >= limits.numTraversalNodes)
    {
        return false;
    }
    numNodes++;
    if (value.is_array() || value.is_object())
    {
        for (const auto& child : value)
        {
            if (!FitsJsonBudget(child, depth + 1, numNodes, limits))
            {
                return false;
            }
        }
    }
    return true;
}

Result<std::string> BuildReference(PJ_CONTEXT* context, const PJ* object, const CrsKind kind, const Json& json, const std::uint32_t depth = 0)
{
    if (depth > 64)
    {
        return Result<std::string>::Failure(CrsFailure(StatusCode::ResourceExhausted, "Derived CRS reference depth exceeded"));
    }
    Json reference;
    if (kind == CrsKind::Projected)
    {
        if (!json.contains("base_crs") || !json.at("base_crs").is_object())
        {
            return Result<std::string>::Failure(CrsFailure(StatusCode::UnprovenCrsRelation, "Projection base reference is unavailable"));
        }
        const ProjObject conversion(proj_crs_get_coordoperation(context, object), proj_destroy);
        const char* methodName = nullptr;
        const char* methodAuthority = nullptr;
        const char* methodCode = nullptr;
        if (!conversion || !proj_coordoperation_get_method_info(context, conversion.get(), &methodName, &methodAuthority, &methodCode))
        {
            return Result<std::string>::Failure(CrsFailure(StatusCode::UnprovenCrsRelation, "Projection method cannot be interpreted"));
        }
        if (proj_get_type(object) == PJ_TYPE_DERIVED_PROJECTED_CRS)
        {
            const ProjObject base(proj_get_source_crs(context, conversion.get()), proj_destroy);
            const auto baseType = base ? proj_get_type(base.get()) : PJ_TYPE_UNKNOWN;
            if (baseType != PJ_TYPE_PROJECTED_CRS && baseType != PJ_TYPE_DERIVED_PROJECTED_CRS)
            {
                return Result<std::string>::Failure(CrsFailure(StatusCode::UnprovenCrsRelation, "Derived projected base cannot be interpreted"));
            }
            const auto baseReference = BuildReference(context, base.get(), CrsKind::Projected, json.at("base_crs"), depth + 1);
            if (!baseReference.IsSuccess())
            {
                return baseReference;
            }
            const ProjObject baseSystem(proj_crs_get_coordinate_system(context, base.get()), proj_destroy);
            if (!baseSystem || proj_cs_get_axis_count(context, baseSystem.get()) != 2)
            {
                return Result<std::string>::Failure(CrsFailure(StatusCode::MissingCoordinateComponent, "Derived projected base requires two complete axes"));
            }
            reference = Json::object();
            reference["derived_projected"] = true;
            reference["base_reference"] = Json::parse(*baseReference.GetValue());
            reference["base_axes"] = Json::array();
            for (int index = 0; index < 2; index++)
            {
                const char* direction = nullptr;
                const char* unitName = nullptr;
                double factor = 0;
                if (!proj_cs_get_axis_info(context, baseSystem.get(), index, nullptr, nullptr, &direction, &factor, &unitName, nullptr, nullptr)
                    || direction == nullptr || unitName == nullptr || !std::isfinite(factor) || factor <= 0)
                {
                    return Result<std::string>::Failure(CrsFailure(StatusCode::UnprovenCrsRelation, "Derived projected base axes cannot be interpreted"));
                }
                // 中间轴不等于最终显示轴；保留顺序/方向和单位，不让仿射吞掉底座差异。
                reference["base_axes"].push_back(Json::array({direction, factor, unitName}));
            }
        }
        else
        {
            reference = GetReferenceComponents(json.at("base_crs"));
        }
        reference["method"] = std::string(methodAuthority != nullptr ? methodAuthority : "") + ":" + (methodCode != nullptr ? methodCode : (methodName != nullptr ? methodName : ""));
        Json parameters = Json::object();
        const auto count = proj_coordoperation_get_param_count(context, conversion.get());
        if (count < 0 || count > 128)
        {
            return Result<std::string>::Failure(CrsFailure(StatusCode::UnsupportedInput, "Projection parameter count is unsupported"));
        }
        for (int index = 0; index < count; index++)
        {
            const char* parameterName = nullptr;
            const char* authority = nullptr;
            const char* code = nullptr;
            const char* stringValue = nullptr;
            const char* category = nullptr;
            double value = 0.0;
            double factor = 0.0;
            if (!proj_coordoperation_get_param(context, conversion.get(), index, &parameterName, &authority, &code, &value, &stringValue, &factor, nullptr, nullptr, nullptr, &category) || !std::isfinite(value) || !std::isfinite(factor) || factor <= 0.0 || (stringValue != nullptr && stringValue[0] != '\0'))
            {
                return Result<std::string>::Failure(CrsFailure(StatusCode::UnprovenCrsRelation, "Projection parameter is not a finite scalar"));
            }
            const auto identifier = std::string(authority != nullptr ? authority : "") + ":" + (code != nullptr ? code : (parameterName != nullptr ? parameterName : ""));
            const auto normalizedValue = value * factor;
            if (!std::isfinite(normalizedValue) || parameters.contains(identifier))
            {
                return Result<std::string>::Failure(CrsFailure(StatusCode::InvalidCrs, "Projection parameters are ambiguous or nonfinite"));
            }
            parameters[identifier] = Json::array({category != nullptr ? category : "", normalizedValue == 0.0 ? 0.0 : normalizedValue});
        }
        reference["parameters"] = std::move(parameters);
    }
    else
    {
        reference = GetReferenceComponents(json);
    }
    if (reference.empty())
    {
        return Result<std::string>::Failure(CrsFailure(StatusCode::UnprovenCrsRelation, "CRS reference frame cannot be proven"));
    }
    // 原生轴在独立字段保留；参考键不吞掉轴/单位，也不拿一个宽松等价布尔值作证明。
    reference["kind"] = static_cast<int>(kind);
    return Result<std::string>::Success(reference.dump());
}
} // namespace

struct CrsBatch
{
    CrsBatch(AllocationLease lease, std::shared_ptr<const ResourceBundle> bundle, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& work, const BudgetLimits& limits)
        : lease(std::move(lease)), bundle(std::move(bundle)), ledger(std::move(ledger)), ownerIdentity(std::move(ownerIdentity)), work(work), limits(limits), context(nullptr, proj_context_destroy)
    {
    }
    // 租约先声明、最后析构；上下文先于它使用的私有VFS释放。
    AllocationLease lease;
    std::shared_ptr<const ResourceBundle> bundle;
    BudgetLedger ledger;
    std::shared_ptr<const void> ownerIdentity;
    const WorkContext work;
    const BudgetLimits limits;
    std::unique_ptr<DatabaseVfs> databaseVfs;
    ProjContext context;
    std::size_t numResolved = 0;
};

std::shared_ptr<const CrsRecord> CrsResolver::ShareRecord(const CrsSnapshot& snapshot) noexcept
{
    return snapshot.record;
}

Result<std::shared_ptr<const CrsSnapshot>> CrsResolver::Resolve(const CrsDefinition& definition, const ResourceLocations& locations, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& work, const BudgetLimits& limits)
{
    const auto valid = ValidateInput(definition, limits);
    if (!valid.IsSuccess())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(valid);
    }
    if (work.IsStopRequested())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(work.GetStopStatus());
    }
    const auto opened = ResourceBundle::Open(locations, ledger, &work);
    if (!opened.IsSuccess())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(opened.GetStatus());
    }
    return ResolvePrepared(definition, *opened.GetValue(), std::move(ledger), std::move(ownerIdentity), work, limits);
}

Result<std::shared_ptr<const CrsSnapshot>> CrsResolver::ResolvePrepared(const CrsDefinition& definition, const std::shared_ptr<const ResourceBundle>& bundle, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& work, const BudgetLimits& limits)
{
    const auto valid = ValidateInput(definition, limits);
    if (!valid.IsSuccess())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(valid);
    }
    const auto batch = CreateBatch(bundle, std::move(ledger), std::move(ownerIdentity), work, limits);
    return batch.IsSuccess() ? ResolveInBatch(definition, **batch.GetValue()) : Result<std::shared_ptr<const CrsSnapshot>>::Failure(batch.GetStatus());
}

Result<std::shared_ptr<CrsBatch>> CrsResolver::CreateBatch(const std::shared_ptr<const ResourceBundle>& bundle, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& work, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<CrsBatch>>;
    if (work.IsStopRequested())
    {
        return Output::Failure(work.GetStopStatus());
    }
    if (!bundle)
    {
        return Output::Failure(CrsFailure(StatusCode::MissingResource, "Verified CRS database is required"));
    }
    // 上下文全部存活时间持有保守工作预留；不是对任意后端分配的进程RSS保证。
    const auto nativeReservation = ledger.TryReserve(64ULL * 1024 * 1024 + sizeof(CrsBatch) + 4096);
    if (!nativeReservation.IsSuccess())
    {
        return Output::Failure(nativeReservation.GetStatus());
    }
    return Output::Success(std::make_shared<CrsBatch>(*nativeReservation.GetValue(), bundle, std::move(ledger), std::move(ownerIdentity), work, limits));
}

namespace
{
Status PrepareBatchContext(CrsBatch& batch)
{
    if (batch.work.IsStopRequested())
    {
        return batch.work.GetStopStatus();
    }
    const auto& bundle = batch.bundle;
    if (!batch.context || batch.numResolved == 32)
    {
        batch.context.reset();
        batch.databaseVfs.reset(new DatabaseVfs(bundle));
        batch.context.reset(proj_context_create());
        batch.numResolved = 0;
        if (!batch.context || !batch.databaseVfs->IsRegistered())
        {
            batch.context.reset();
            return CrsFailure(StatusCode::ResourceExhausted, "CRS backend context could not be created");
        }
        proj_log_level(batch.context.get(), PJ_LOG_NONE);
        proj_context_set_enable_network(batch.context.get(), 0);
        proj_context_set_file_finder(batch.context.get(), DenyResource, nullptr);
        const PROJ_FILE_API fileApi{1, DenyOpen, DenyRead, DenyWrite, DenySeek, DenyTell, DenyClose, DenyExists, DenyMkdir, DenyUnlink, DenyRename};
        if (!proj_context_set_fileapi(batch.context.get(), &fileApi, nullptr))
        {
            batch.context.reset();
            return CrsFailure(StatusCode::InternalError, "Restricted CRS file API setup failed");
        }
        proj_context_set_sqlite3_vfs_name(batch.context.get(), batch.databaseVfs->GetName());
        if (!proj_context_set_database_path(batch.context.get(), "mapweaver-proj.db", nullptr, nullptr))
        {
            batch.context.reset();
            return CrsFailure(StatusCode::MissingResource, "Verified CRS database could not be opened");
        }
    }
    return Status::Ok();
}
std::string MetadataText(const char* value)
{
    return value ? value : "";
}
CrsCatalogKind CatalogKind(const PJ_TYPE type)
{
    return type == PJ_TYPE_GEOGRAPHIC_2D_CRS ? CrsCatalogKind::Geographic2D : type == PJ_TYPE_PROJECTED_CRS || type == PJ_TYPE_DERIVED_PROJECTED_CRS ? CrsCatalogKind::Projected
                                                                          : type == PJ_TYPE_ENGINEERING_CRS                                          ? CrsCatalogKind::Engineering
                                                                                                                                                     : CrsCatalogKind::Other;
}
std::string CatalogTypeName(const PJ_TYPE type)
{
    return type == PJ_TYPE_GEOGRAPHIC_2D_CRS ? "Geographic 2D" : type == PJ_TYPE_GEOGRAPHIC_3D_CRS                                    ? "Geographic 3D"
                                                             : type == PJ_TYPE_PROJECTED_CRS || type == PJ_TYPE_DERIVED_PROJECTED_CRS ? "Projected"
                                                             : type == PJ_TYPE_ENGINEERING_CRS                                        ? "Engineering"
                                                                                                                                      : "Other";
}
}

Result<std::shared_ptr<const CrsSnapshot>> CrsResolver::ResolveInBatch(const CrsDefinition& definition, CrsBatch& batch)
{
    const auto& work = batch.work;
    const auto& limits = batch.limits;
    auto& ledger = batch.ledger;
    const auto& bundle = batch.bundle;
    const auto valid = ValidateInput(definition, limits);
    if (!valid.IsSuccess())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(valid);
    }
    if (work.IsStopRequested())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(work.GetStopStatus());
    }
    const auto inputReservation = ledger.TryReserve(static_cast<std::uint64_t>(definition.text.size()) * 32);
    if (!inputReservation.IsSuccess())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(inputReservation.GetStatus());
    }
    const auto prepared = PrepareBatchContext(batch);
    if (!prepared.IsSuccess())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(prepared);
    }
    batch.numResolved++;
    const auto& context = batch.context;
    ProjObject object(nullptr, proj_destroy);
    if (definition.dialect == CrsDialect::Authority)
    {
        object = ParseAuthority(context.get(), definition.text);
    }
    else if (definition.dialect == CrsDialect::Wkt)
    {
        const char* options[]{"STRICT=YES", nullptr};
        object.reset(proj_create_from_wkt(context.get(), definition.text.c_str(), options, nullptr, nullptr));
    }
    else
    {
        if (definition.dialect == CrsDialect::ProjJson)
        {
            const auto input = Json::parse(definition.text, nullptr, false);
            if (!input.is_object())
            {
                return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::InvalidCrs, "PROJJSON is invalid"));
            }
            std::uint64_t numInputNodes = 0;
            if (!FitsJsonBudget(input, 1, numInputNodes, limits))
            {
                return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::ResourceExhausted, "Input PROJJSON traversal budget exceeded"));
            }
        }
        object.reset(proj_create(context.get(), definition.text.c_str()));
    }
    if (!object || !proj_is_crs(object.get()))
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::InvalidCrs, "Definition could not be interpreted as a supported CRS"));
    }
    const auto type = proj_get_type(object.get());
    CrsKind kind;
    if (type == PJ_TYPE_GEOGRAPHIC_2D_CRS)
    {
        kind = CrsKind::Geographic;
    }
    else if (type == PJ_TYPE_PROJECTED_CRS || type == PJ_TYPE_DERIVED_PROJECTED_CRS)
    {
        kind = CrsKind::Projected;
    }
    else if (type == PJ_TYPE_ENGINEERING_CRS)
    {
        kind = CrsKind::Engineering;
    }
    else
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::MissingCoordinateComponent, "A requires a complete two-dimensional CRS without implicit height or epoch"));
    }
    if (proj_crs_is_dynamic(context.get(), object.get()) || proj_crs_has_point_motion_operation(context.get(), object.get()))
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::MissingCoordinateComponent, "CRS requires an explicit coordinate epoch"));
    }
    bool hasRegisteredReference = false;
    for (int index = 0;; index++)
    {
        const char* authority = proj_get_id_auth_name(object.get(), index);
        const char* code = proj_get_id_code(object.get(), index);
        if (authority == nullptr || code == nullptr)
        {
            break;
        }
        if (index >= 128)
        {
            return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::ResourceExhausted, "Too many CRS identifiers"));
        }
        const ProjObject registered(proj_create_from_database(context.get(), authority, code, PJ_CATEGORY_CRS, 0, nullptr), proj_destroy);
        if (registered && !proj_is_equivalent_to_with_ctx(context.get(), object.get(), registered.get(), PJ_COMP_EQUIVALENT))
        {
            return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::InvalidCrs, "Authority identifier conflicts with its supplied definition"));
        }
        hasRegisteredReference = hasRegisteredReference || static_cast<bool>(registered);
    }
    const ProjObject coordinateSystem(proj_crs_get_coordinate_system(context.get(), object.get()), proj_destroy);
    if (!coordinateSystem || proj_cs_get_axis_count(context.get(), coordinateSystem.get()) != 2)
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::MissingCoordinateComponent, "CRS does not have two complete axes"));
    }
    std::vector<CrsAxis> axes;
    axes.reserve(2);
    DisplayAxisMapping defaultMapping;
    std::uint32_t numHorizontal = 0;
    std::uint32_t numVertical = 0;
    for (int index = 0; index < 2; index++)
    {
        const char* name = nullptr;
        const char* direction = nullptr;
        const char* unit = nullptr;
        double factor = 0.0;
        if (!proj_cs_get_axis_info(context.get(), coordinateSystem.get(), index, &name, nullptr, &direction, &factor, &unit, nullptr, nullptr) || name == nullptr || direction == nullptr || unit == nullptr || !std::isfinite(factor) || factor <= 0.0)
        {
            return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::UnsupportedInput, "CRS axis or unit cannot be interpreted"));
        }
        axes.push_back(CrsAxis{name, direction, unit, factor});
        if (axes.back().direction == "east" || axes.back().direction == "west")
        {
            numHorizontal++;
            defaultMapping.xAxisIndex = static_cast<std::uint32_t>(index);
            defaultMapping.xSign = axes.back().direction == "east" ? 1 : -1;
        }
        else if (axes.back().direction == "north" || axes.back().direction == "south")
        {
            numVertical++;
            defaultMapping.yAxisIndex = static_cast<std::uint32_t>(index);
            defaultMapping.ySign = axes.back().direction == "north" ? 1 : -1;
        }
    }
    const char* wkt = proj_as_wkt(context.get(), object.get(), PJ_WKT2_2019, nullptr);
    if (wkt == nullptr || std::strlen(wkt) > 1024 * 1024)
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::ResourceExhausted, "Canonical CRS record is unavailable or too large"));
    }
    std::string canonicalWkt(wkt);
    const char* jsonText = proj_as_projjson(context.get(), object.get(), nullptr);
    if (jsonText == nullptr || std::strlen(jsonText) > 1024 * 1024)
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::ResourceExhausted, "Canonical CRS record is unavailable or too large"));
    }
    const auto json = Json::parse(jsonText, nullptr, false);
    if (!json.is_object())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::InvalidCrs, "Canonical CRS components are invalid"));
    }
    std::uint64_t numCanonicalNodes = 0;
    if (!FitsJsonBudget(json, 1, numCanonicalNodes, limits))
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(CrsFailure(StatusCode::ResourceExhausted, "Canonical CRS traversal budget exceeded"));
    }
    const auto reference = BuildReference(context.get(), object.get(), kind, json);
    if (!reference.IsSuccess())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(reference.GetStatus());
    }
    if (work.IsStopRequested())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(work.GetStopStatus());
    }
    const auto numSnapshotBytes = sizeof(CrsRecord) + sizeof(CrsSnapshot) + 4096 + (static_cast<std::uint64_t>(definition.text.size()) + canonicalWkt.size() + reference.GetValue()->size()) * 2;
    const auto reservation = ledger.TryReserve(numSnapshotBytes);
    if (!reservation.IsSuccess())
    {
        return Result<std::shared_ptr<const CrsSnapshot>>::Failure(reservation.GetStatus());
    }
    auto record = std::make_shared<CrsRecord>();
    record->lease = *reservation.GetValue();
    record->ownerIdentity = batch.ownerIdentity;
    record->definition = definition;
    record->kind = kind;
    record->axes = std::move(axes);
    record->canonicalWkt = std::move(canonicalWkt);
    record->referenceIdentity = *reference.GetValue();
    record->databaseHash = bundle->GetDatabaseHash();
    record->defaultMapping = defaultMapping;
    record->hasDefaultMapping = numHorizontal == 1 && numVertical == 1;
    record->hasRegisteredReference = hasRegisteredReference;
    return Result<std::shared_ptr<const CrsSnapshot>>::Success(std::shared_ptr<const CrsSnapshot>(new CrsSnapshot(std::move(record))));
}
Result<std::shared_ptr<const CrsCatalogSnapshot>> CrsResolver::List(const CrsCatalogQuery& query, const ResourceLocations& locations, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& work, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<const CrsCatalogSnapshot>>;
    const auto resources = ResourceBundle::Open(locations, ledger, &work);
    if (!resources.IsSuccess())
    {
        return Output::Failure(resources.GetStatus());
    }
    const auto created = CreateBatch(*resources.GetValue(), ledger, std::move(ownerIdentity), work, limits);
    if (!created.IsSuccess())
    {
        return Output::Failure(created.GetStatus());
    }
    auto& batch = **created.GetValue();
    const auto prepared = PrepareBatchContext(batch);
    if (!prepared.IsSuccess())
    {
        return Output::Failure(prepared);
    }
    const std::unique_ptr<PROJ_CRS_LIST_PARAMETERS, decltype(&proj_get_crs_list_parameters_destroy)> parameters(proj_get_crs_list_parameters_create(), proj_get_crs_list_parameters_destroy);
    if (!parameters)
    {
        return Output::Failure(CrsFailure(StatusCode::ResourceExhausted, "CRS catalog parameters unavailable"));
    }
    const PJ_TYPE types[]{PJ_TYPE_GEOGRAPHIC_2D_CRS, PJ_TYPE_PROJECTED_CRS, PJ_TYPE_DERIVED_PROJECTED_CRS, PJ_TYPE_ENGINEERING_CRS};
    parameters->types = types;
    parameters->typesCount = 4;
    parameters->allow_deprecated = query.includeDeprecated ? 1 : 0;
    int numEntries = 0;
    const std::unique_ptr<PROJ_CRS_INFO*, decltype(&proj_crs_info_list_destroy)> entries(proj_get_crs_info_list_from_database(batch.context.get(), query.authority.empty() ? nullptr : query.authority.c_str(), parameters.get(), &numEntries), proj_crs_info_list_destroy);
    if ((!entries && proj_context_errno(batch.context.get())) || numEntries < 0)
    {
        return Output::Failure(CrsFailure(StatusCode::MissingResource, "CRS catalog could not be read"));
    }
    if (static_cast<std::uint64_t>(numEntries) > limits.numTraversalNodes)
    {
        return Output::Failure(CrsFailure(StatusCode::ResourceExhausted, "CRS catalog exceeds traversal budget"));
    }
    std::uint64_t numBytes = sizeof(CrsCatalogRecord) + sizeof(CrsCatalogSnapshot) + 4096;
    for (int index = 0; index < numEntries; index++)
    {
        const auto entry = entries.get()[index];
        if (!entry)
        {
            return Output::Failure(CrsFailure(StatusCode::InternalError, "Invalid CRS catalog entry"));
        }
        numBytes += sizeof(CrsCatalogEntry) + 128;
        for (const auto field : {entry->auth_name, entry->code, entry->name, entry->area_name, entry->celestial_body_name})
        {
            numBytes += field ? std::strlen(field) * 2 : 0;
        }
    }
    if (numBytes > limits.numMetadataBytes)
    {
        return Output::Failure(CrsFailure(StatusCode::ResourceExhausted, "CRS catalog exceeds metadata budget"));
    }
    const auto reserved = ledger.TryReserve(numBytes);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    auto record = std::make_shared<CrsCatalogRecord>();
    record->lease = *reserved.GetValue();
    record->databaseHash = batch.bundle->GetDatabaseHash();
    record->entries.reserve(static_cast<std::size_t>(numEntries));
    for (int index = 0; index < numEntries; index++)
    {
        if (work.IsStopRequested())
        {
            return Output::Failure(work.GetStopStatus());
        }
        const auto input = entries.get()[index];
        CrsCatalogEntry entry;
        entry.authority = MetadataText(input->auth_name);
        entry.code = MetadataText(input->code);
        entry.identifier = entry.authority + ":" + entry.code;
        entry.name = MetadataText(input->name);
        entry.kind = CatalogKind(input->type);
        entry.typeName = CatalogTypeName(input->type);
        entry.celestialBodyName = MetadataText(input->celestial_body_name);
        entry.deprecated = input->deprecated != 0;
        entry.areaOfUse.hasBounds = input->bbox_valid != 0;
        entry.areaOfUse.name = MetadataText(input->area_name);
        entry.areaOfUse.westLongitudeDegrees = input->west_lon_degree;
        entry.areaOfUse.southLatitudeDegrees = input->south_lat_degree;
        entry.areaOfUse.eastLongitudeDegrees = input->east_lon_degree;
        entry.areaOfUse.northLatitudeDegrees = input->north_lat_degree;
        record->entries.push_back(std::move(entry));
    }
    if (work.IsStopRequested())
    {
        return Output::Failure(work.GetStopStatus());
    }
    return Output::Success(std::shared_ptr<const CrsCatalogSnapshot>(new CrsCatalogSnapshot(std::move(record))));
}

Result<std::shared_ptr<const CrsMetadataSnapshot>> CrsResolver::Inspect(const CrsDefinition& definition, const ResourceLocations& locations, BudgetLedger ledger, std::shared_ptr<const void> ownerIdentity, const WorkContext& work, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<const CrsMetadataSnapshot>>;
    const auto valid = ValidateInput(definition, limits);
    if (!valid.IsSuccess())
    {
        return Output::Failure(valid);
    }
    const auto resources = ResourceBundle::Open(locations, ledger, &work);
    if (!resources.IsSuccess())
    {
        return Output::Failure(resources.GetStatus());
    }
    const auto created = CreateBatch(*resources.GetValue(), ledger, std::move(ownerIdentity), work, limits);
    if (!created.IsSuccess())
    {
        return Output::Failure(created.GetStatus());
    }
    auto& batch = **created.GetValue();
    const auto resolved = ResolveInBatch(definition, batch);
    if (!resolved.IsSuccess())
    {
        const auto code = resolved.GetStatus().GetCode();
        if (!batch.context || (code != StatusCode::InvalidCrs && code != StatusCode::MissingCoordinateComponent && code != StatusCode::UnsupportedInput && code != StatusCode::UnprovenGeometry))
        {
            return Output::Failure(resolved.GetStatus());
        }
    }
    const auto context = batch.context.get();
    ProjObject object(nullptr, proj_destroy);
    if (definition.dialect == CrsDialect::Authority)
    {
        object = ParseAuthority(context, definition.text);
    }
    else if (definition.dialect == CrsDialect::Wkt)
    {
        const char* options[]{"STRICT=YES", nullptr};
        object.reset(proj_create_from_wkt(context, definition.text.c_str(), options, nullptr, nullptr));
    }
    else
    {
        object.reset(proj_create(context, definition.text.c_str()));
    }
    if (!object || !proj_is_crs(object.get()))
    {
        return Output::Failure(resolved.IsSuccess() ? CrsFailure(StatusCode::InvalidCrs, "CRS metadata unavailable") : resolved.GetStatus());
    }
    const char* wkt = proj_as_wkt(context, object.get(), PJ_WKT2_2019, nullptr);
    if (!wkt || std::strlen(wkt) > 1024 * 1024)
    {
        return Output::Failure(CrsFailure(StatusCode::ResourceExhausted, "CRS metadata WKT unavailable or too large"));
    }
    auto record = std::make_shared<CrsMetadataRecord>();
    record->definition = definition;
    record->resolved = resolved;
    record->canonicalWkt = resolved.IsSuccess() ? (*resolved.GetValue())->GetCanonicalWkt() : std::string(wkt);
    record->name = MetadataText(proj_get_name(object.get()));
    record->typeName = CatalogTypeName(proj_get_type(object.get()));
    record->celestialBodyName = MetadataText(proj_get_celestial_body_name(context, object.get()));
    record->databaseHash = batch.bundle->GetDatabaseHash();
    const auto authority = proj_get_id_auth_name(object.get(), 0);
    const auto code = proj_get_id_code(object.get(), 0);
    if (authority && code)
    {
        record->authorityIdentifier = std::string(authority) + ":" + code;
    }
    const ProjObject ellipsoid(proj_get_ellipsoid(context, object.get()), proj_destroy);
    if (ellipsoid)
    {
        record->ellipsoidName = MetadataText(proj_get_name(ellipsoid.get()));
    }
    ProjObject datum(proj_crs_get_datum_forced(context, object.get()), proj_destroy);
    if (!datum)
    {
        datum.reset(proj_crs_get_datum_ensemble(context, object.get()));
    }
    if (datum)
    {
        record->datumName = MetadataText(proj_get_name(datum.get()));
    }
    const ProjObject operation(proj_crs_get_coordoperation(context, object.get()), proj_destroy);
    if (operation)
    {
        const char* methodName = nullptr;
        if (proj_coordoperation_get_method_info(context, operation.get(), &methodName, nullptr, nullptr))
        {
            record->projectionMethodName = MetadataText(methodName);
        }
    }
    const char* areaName = nullptr;
    auto& area = record->areaOfUse;
    area.hasBounds = proj_get_area_of_use(context, object.get(), &area.westLongitudeDegrees, &area.southLatitudeDegrees, &area.eastLongitudeDegrees, &area.northLatitudeDegrees, &areaName) != 0;
    area.name = MetadataText(areaName);
    const ProjObject coordinateSystem(proj_crs_get_coordinate_system(context, object.get()), proj_destroy);
    const int numAxes = coordinateSystem ? proj_cs_get_axis_count(context, coordinateSystem.get()) : 0;
    if (numAxes < 0 || static_cast<std::uint64_t>(numAxes) > limits.numTraversalNodes)
    {
        return Output::Failure(CrsFailure(StatusCode::ResourceExhausted, "CRS metadata axis budget exceeded"));
    }
    for (int index = 0; index < numAxes; index++)
    {
        const char* axisName = nullptr;
        const char* direction = nullptr;
        const char* unitName = nullptr;
        double factor = 0.0;
        if (!proj_cs_get_axis_info(context, coordinateSystem.get(), index, &axisName, nullptr, &direction, &factor, &unitName, nullptr, nullptr) || !std::isfinite(factor) || factor <= 0.0)
        {
            return Output::Failure(CrsFailure(StatusCode::UnsupportedInput, "CRS metadata axis unit cannot be interpreted"));
        }
        record->axes.push_back({MetadataText(axisName), MetadataText(direction), MetadataText(unitName), factor});
    }
    std::uint64_t numBytes = sizeof(CrsMetadataRecord) + sizeof(CrsMetadataSnapshot) + 4096;
    for (const auto value : {&record->definition.text, &record->canonicalWkt, &record->name, &record->authorityIdentifier, &record->typeName, &record->celestialBodyName, &record->datumName, &record->ellipsoidName, &record->projectionMethodName, &area.name})
    {
        numBytes += value->size() * 2;
    }
    for (const auto& axis : record->axes)
    {
        numBytes += sizeof(CrsAxis) + (axis.name.size() + axis.direction.size() + axis.unitName.size()) * 2;
    }
    if (numBytes > limits.numMetadataBytes)
    {
        return Output::Failure(CrsFailure(StatusCode::ResourceExhausted, "CRS metadata result exceeds byte budget"));
    }
    const auto reserved = ledger.TryReserve(numBytes);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    if (work.IsStopRequested())
    {
        return Output::Failure(work.GetStopStatus());
    }
    record->lease = *reserved.GetValue();
    return Output::Success(std::shared_ptr<const CrsMetadataSnapshot>(new CrsMetadataSnapshot(std::move(record))));
}
} // namespace detail

CrsSnapshot::CrsSnapshot(std::shared_ptr<const detail::CrsRecord> record)
    : record(std::move(record))
{
}
CrsKind CrsSnapshot::GetKind() const noexcept
{
    return record->kind;
}
const CrsDefinition& CrsSnapshot::GetDefinition() const noexcept
{
    return record->definition;
}
const std::vector<CrsAxis>& CrsSnapshot::GetAxes() const noexcept
{
    return record->axes;
}
const std::string& CrsSnapshot::GetCanonicalWkt() const noexcept
{
    return record->canonicalWkt;
}
const std::string& CrsSnapshot::GetDatabaseHash() const noexcept
{
    return record->databaseHash;
}
Result<DisplayAxisMapping> CrsSnapshot::GetDefaultDisplayMapping() const
{
    return record->hasDefaultMapping ? Result<DisplayAxisMapping>::Success(record->defaultMapping) : Result<DisplayAxisMapping>::Failure(Status::Error(StatusCode::UnprovenCrsRelation, OperationStage::Validation, "Display axes require an explicit interpretation"));
}
} // namespace mapweaver
