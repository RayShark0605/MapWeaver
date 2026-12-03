#include "WmsSource.h"
#include "../http/ConnectionAuth.h"
#include "WmsRasterFormat.h"
#include "WmsCrsPool.h"
#include "../crs/CrsResolver.h"
#include "../http/UrlPolicy.h"
#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <locale>
#include <cmath>

namespace mapweaver
{
WmsSourceSnapshot::WmsSourceSnapshot(std::shared_ptr<const detail::WmsSourceRecord> record)
    : record(std::move(record))
{
}
std::uint64_t WmsSourceSnapshot::GetSourceId() const noexcept
{
    return record->sourceId;
}
WmsVersion WmsSourceSnapshot::GetVersion() const noexcept
{
    return record->document->version;
}
const WmsConnectionSpec& WmsSourceSnapshot::GetConnectionSpec() const noexcept
{
    return record->connection;
}
bool WmsSourceSnapshot::HasFeatureInfoGet() const noexcept
{
    return !record->infoUrl.empty();
}
const std::vector<std::string>& WmsSourceSnapshot::GetFeatureInfoFormats() const noexcept
{
    return record->document->infoFormats;
}
const std::string& WmsSourceSnapshot::GetMapUrl() const noexcept
{
    return record->mapUrl;
}
const std::vector<WmsLayerInfo>& WmsSourceSnapshot::GetLayers() const noexcept
{
    return record->document->layers;
}
const std::vector<std::string>& WmsSourceSnapshot::GetFormats() const noexcept
{
    return record->document->formats;
}
const std::vector<WmsCrsCandidate>& WmsSourceSnapshot::GetCrsCandidates() const noexcept
{
    return record->candidates;
}
const std::vector<WmsDiagnostic>& WmsSourceSnapshot::GetDiagnostics() const noexcept
{
    return record->diagnostics;
}
namespace detail
{
namespace
{
Status WmsFailure(const StatusCode code = StatusCode::InvalidArgument)
{
    return Status::Error(code, OperationStage::Validation, "WMS source or request does not satisfy its explicit selection contract");
}
std::string Lower(std::string value)
{
    for (auto& character : value)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character + ('a' - 'A'));
        }
    }
    return value;
}
std::string Decode(const std::string& value)
{
    const auto digit = [](const char character)
    {
        return character >= '0' && character <= '9' ? character - '0' : (character >= 'a' ? character - 'a' : character - 'A') + 10;
    };
    std::string decoded;
    for (std::size_t index = 0; index < value.size(); index++)
    {
        if (value[index] == '%')
        {
            decoded.push_back(static_cast<char>(digit(value[index + 1]) * 16 + digit(value[index + 2])));
            index += 2;
        }
        else
        {
            decoded.push_back(value[index] == '+' ? ' ' : value[index]);
        }
    }
    return decoded;
}
std::string Encode(const std::string& value, const bool commaList = false)
{
    static const char digits[] = "0123456789ABCDEF";
    std::string encoded;
    for (const unsigned char character : value)
    {
        if ((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '-' || character == '_' || character == '.' || character == '~' || (commaList && character == ','))
        {
            encoded.push_back(static_cast<char>(character));
        }
        else
        {
            encoded.push_back('%');
            encoded.push_back(digits[character >> 4]);
            encoded.push_back(digits[character & 15]);
        }
    }
    return encoded;
}
bool IsProtocolKey(const std::string& key)
{
    static constexpr const char* keys[]{"service", "request", "version", "wmtver", "updatesequence", "layers", "styles", "format", "crs", "srs", "bbox", "width", "height", "transparent", "bgcolor", "exceptions", "time", "elevation", "query_layers", "info_format", "feature_count", "i", "j", "x", "y"};
    return key.compare(0, 4, "dim_") == 0 || std::find(std::begin(keys), std::end(keys), key) != std::end(keys);
}
bool IsFatalCrsStatus(const StatusCode code)
{
    return code == StatusCode::ResourceExhausted || code == StatusCode::Canceled || code == StatusCode::DeadlineExceeded || code == StatusCode::MissingResource || code == StatusCode::ResourceIntegrityMismatch || code == StatusCode::InternalError;
}
std::string StandardIdentifier(const std::string& identifier)
{
    // WMS规范附录定义的别名，不构成允许CRS集合的白名单。
    if (identifier == "CRS:84")
    {
        return "OGC:CRS84";
    }
    if (identifier == "CRS:83")
    {
        return "OGC:CRS83";
    }
    if (identifier == "CRS:27")
    {
        return "OGC:CRS27";
    }
    return identifier;
}
} // namespace

Result<std::string> MergeWmsQuery(const std::string& url, const bool allowHttp, const std::vector<std::pair<std::string, std::string>>& parameters, const bool endpointOnly)
{
    const auto validated = ValidateUrl(url, allowHttp);
    if (!validated.IsSuccess())
    {
        return Result<std::string>::Failure(validated.GetStatus());
    }
    const auto& actual = validated.GetValue()->value;
    const auto queryStart = actual.find('?');
    std::string result = actual.substr(0, queryStart);
    std::vector<std::string> preserved;
    std::set<std::string> seen;
    if (queryStart != std::string::npos)
    {
        std::size_t offset = queryStart + 1;
        while (offset < actual.size())
        {
            const auto separator = actual.find_first_of("&;", offset);
            const auto part = actual.substr(offset, separator == std::string::npos ? std::string::npos : separator - offset);
            const auto equal = part.find('=');
            const auto key = Lower(Decode(part.substr(0, equal)));
            const auto value = equal == std::string::npos ? std::string() : Decode(part.substr(equal + 1));
            const auto parameter = std::find_if(parameters.begin(), parameters.end(), [&](const std::pair<std::string, std::string>& entry)
                                                {
                                                    return Lower(entry.first) == key;
                                                });
            if (IsProtocolKey(key) || parameter != parameters.end())
            {
                const bool first = seen.insert(key).second;
                const bool explicitGeoServer = key == "format_options" && parameter != parameters.end();
                // 无显式 DPI 时原样保留服务固定参数；显式选择不能覆盖、拼接或猜测已有扩展子键。
                if (explicitGeoServer && (!first || Lower(value) != parameter->second))
                {
                    return Result<std::string>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "所选 GeoServer DPI 与操作地址的固定 FORMAT_OPTIONS 重复或冲突"));
                }
                if (!first || parameter == parameters.end() || (!explicitGeoServer && parameter->second != value))
                {
                    return Result<std::string>::Failure(WmsFailure());
                }
                if (endpointOnly)
                {
                    preserved.push_back(part);
                }
            }
            else
            {
                preserved.push_back(part);
            }
            if (separator == std::string::npos)
            {
                break;
            }
            offset = separator + 1;
        }
    }
    if (!endpointOnly)
    {
        std::set<std::string> unique;
        for (const auto& parameter : parameters)
        {
            if (!unique.insert(Lower(parameter.first)).second)
            {
                return Result<std::string>::Failure(WmsFailure());
            }
            preserved.push_back(Encode(parameter.first) + "=" + Encode(parameter.second, parameter.first == "BBOX"));
        }
    }
    for (std::size_t index = 0; index < preserved.size(); index++)
    {
        result += (index == 0 ? "?" : "&") + preserved[index];
    }
    const auto checked = ValidateUrl(result, allowHttp);
    return checked.IsSuccess() ? Result<std::string>::Success(checked.GetValue()->value) : Result<std::string>::Failure(checked.GetStatus());
}
Result<std::string> BuildCapabilitiesUrl(const WmsConnectionSpec& connection)
{
    if (connection.defaultGeoServerDpi < 0)
    {
        return Result<std::string>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "GeoServer 默认制图 DPI 不能为负数"));
    }
    if (connection.preferredVersion != WmsVersion::V111 && connection.preferredVersion != WmsVersion::V130)
    {
        return Result<std::string>::Failure(WmsFailure());
    }
    const auto validated = ValidateUrl(connection.url, connection.allowHttp, true);
    if (!validated.IsSuccess())
    {
        return Result<std::string>::Failure(validated.GetStatus());
    }
    const auto& original = validated.GetValue()->value;
    const auto queryStart = original.find('?');
    auto endpoint = original.substr(0, queryStart);
    auto version = connection.preferredVersion == WmsVersion::V130 ? std::string("1.3.0") : std::string("1.1.1");
    bool hasQuery = false;
    if (queryStart != std::string::npos)
    {
        std::size_t offset = queryStart + 1;
        while (offset < original.size())
        {
            const auto separator = original.find_first_of("&;", offset);
            const auto part = original.substr(offset, separator == std::string::npos ? std::string::npos : separator - offset);
            const auto equal = part.find('=');
            const auto key = Lower(Decode(part.substr(0, equal)));
            if (key == "version" || key == "wmtver")
            {
                const auto declared = equal == std::string::npos ? std::string() : Decode(part.substr(equal + 1));
                if (declared == "1.1.1" || declared == "1.3.0")
                {
                    version = declared;
                }
            }
            if (!IsProtocolKey(key))
            {
                endpoint += (hasQuery ? "&" : "?") + part;
                hasQuery = true;
            }
            if (separator == std::string::npos)
            {
                break;
            }
            offset = separator + 1;
        }
    }
    return MergeWmsQuery(endpoint, connection.allowHttp, {{"SERVICE", "WMS"}, {"REQUEST", "GetCapabilities"}, {"VERSION", version}});
}
Status ValidateWmsConnection(const WmsConnectionSpec& connection, const BudgetLimits& limits)
{
    if (connection.crsAliases.size() > limits.numPlanUnits)
    {
        return WmsFailure(StatusCode::ResourceExhausted);
    }
    const auto url = BuildCapabilitiesUrl(connection);
    if (!url.IsSuccess())
    {
        return url.GetStatus();
    }
    std::uint64_t bytes = connection.url.size();
    std::set<std::string> aliases;
    for (const auto& alias : connection.crsAliases)
    {
        if (alias.identifier.empty() || alias.identifier.size() > 65536 || alias.definition.text.empty() || alias.definition.text.size() > 65536 || !aliases.insert(alias.identifier).second)
        {
            return WmsFailure();
        }
        bytes += alias.identifier.size() + alias.definition.text.size();
        if (bytes > limits.numMetadataBytes)
        {
            return WmsFailure(StatusCode::ResourceExhausted);
        }
    }
    return bytes <= limits.numMetadataBytes ? Status::Ok() : WmsFailure(StatusCode::ResourceExhausted);
}
std::string GetDimensionParameterName(const std::string& name)
{
    const auto normalized = Lower(name);
    return normalized == "time" ? "TIME" : normalized == "elevation" ? "ELEVATION"
                                                                     : "DIM_" + name;
}

Result<std::shared_ptr<const WmsSourceSnapshot>> WmsSourceFactory::Build(const WmsConnectionSpec& connection, std::shared_ptr<const WmsDocument> document, const std::string& effectiveUrl, const std::uint64_t sourceId, const ResourceLocations& locations, std::shared_ptr<const HttpTrustStore> trust, BudgetLedger ledger, std::shared_ptr<const void> identity, const WorkContext& context, const BudgetLimits& limits)
{
    using Output = Result<std::shared_ptr<const WmsSourceSnapshot>>;
    // 最终响应可能经过HTTP(S)混合跳转；入口许可不能再次否决已经取得的实际基址。
    const auto base = ValidateUrl(effectiveUrl, true);
    if (!base.IsSuccess())
    {
        return Output::Failure(base.GetStatus());
    }
    if (!document || !identity || sourceId == 0)
    {
        return Output::Failure(WmsFailure());
    }
    std::uint64_t allowance = 262144 + 4 * connection.url.size() + (document->diagnostics.size() + 1) * sizeof(WmsDiagnostic) * 2;
    for (const auto& alias : connection.crsAliases)
    {
        allowance += 4096 + 4 * (alias.identifier.size() + alias.definition.text.size());
    }
    for (const auto& list : document->crsLists)
    {
        for (const auto& crs : list->identifiers)
        {
            allowance += 4096 + crs.size() * 4;
        }
    }
    const auto reserved = ledger.TryReserve(allowance);
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto record = std::make_shared<WmsSourceRecord>(ledger);
    record->lease = *reserved.GetValue();
    record->connection = connection;
    record->document = std::move(document);
    record->diagnostics.reserve(record->document->diagnostics.size() + 1);
    record->diagnostics.assign(record->document->diagnostics.begin(), record->document->diagnostics.end());
    record->sourceId = sourceId;
    record->ownerIdentity = std::move(identity);
    record->trust = std::move(trust);
    record->limits = limits;
    for (const auto& address : record->document->mapAddresses)
    {
        const auto resolved = ResolveRedirect(*base.GetValue(), address);
        if (!resolved.IsSuccess())
        {
            return Output::Failure(resolved.GetStatus());
        }
        const auto checked = MergeWmsQuery(resolved.GetValue()->value, true, {{"SERVICE", "WMS"}, {"REQUEST", "GetMap"}, {"VERSION", record->document->version == WmsVersion::V130 ? "1.3.0" : "1.1.1"}}, true);
        if (!checked.IsSuccess())
        {
            return Output::Failure(checked.GetStatus());
        }
        if (!record->mapUrl.empty() && record->mapUrl != *checked.GetValue())
        {
            return Output::Failure(WmsFailure(StatusCode::InvalidCapabilities));
        }
        if (ConnectionAuthAccess::HasInlineKey(connection.authentication, *checked.GetValue()))
        {
            return Output::Failure(WmsFailure(StatusCode::CredentialTargetRejected));
        }
        record->mapUrl = *checked.GetValue();
    }
    for (const auto& address : record->document->infoAddresses)
    {
        const auto resolved = ResolveRedirect(*base.GetValue(), address);
        if (!resolved.IsSuccess())
        {
            record->infoUrl.clear();
            break;
        }
        const auto checked = MergeWmsQuery(resolved.GetValue()->value, true, {{"SERVICE", "WMS"}, {"REQUEST", "GetFeatureInfo"}, {"VERSION", record->document->version == WmsVersion::V130 ? "1.3.0" : "1.1.1"}}, true);
        if (!checked.IsSuccess() || (!record->infoUrl.empty() && record->infoUrl != *checked.GetValue()))
        {
            record->infoUrl.clear();
            break;
        }
        if (ConnectionAuthAccess::HasInlineKey(connection.authentication, *checked.GetValue()))
        {
            record->infoUrl.clear();
            break;
        }
        record->infoUrl = *checked.GetValue();
    }
    if (record->mapUrl.empty())
    {
        return Output::Failure(WmsFailure(StatusCode::InvalidCapabilities));
    }
    std::set<std::string> seen;
    std::uint64_t numEsriAliases = 0;
    std::shared_ptr<CrsBatch> batch;
    for (const auto& list : record->document->crsLists)
    {
        for (const auto& identifier : list->identifiers)
        {
            if (context.IsStopRequested())
            {
                return Output::Failure(context.GetStopStatus());
            }
            if (!seen.insert(identifier).second)
            {
                continue;
            }
            if (!batch)
            {
                const auto opened = ResourceBundle::Open(locations, ledger, &context);
                if (!opened.IsSuccess())
                {
                    return Output::Failure(opened.GetStatus());
                }
                const auto created = CrsResolver::CreateBatch(*opened.GetValue(), ledger, record->ownerIdentity, context, limits);
                if (!created.IsSuccess())
                {
                    return Output::Failure(created.GetStatus());
                }
                batch = *created.GetValue();
            }
            const auto standard = CrsResolver::ResolveInBatch({CrsDialect::Authority, StandardIdentifier(identifier)}, *batch);
            if (!standard.IsSuccess() && IsFatalCrsStatus(standard.GetStatus().GetCode()))
            {
                return Output::Failure(standard.GetStatus());
            }
            const auto alias = std::find_if(connection.crsAliases.begin(), connection.crsAliases.end(), [&](const CrsAliasBinding& value)
                                            {
                                                return value.identifier == identifier;
                                            });
            auto resolved = standard;
            if (alias != connection.crsAliases.end())
            {
                // 已识别但缺分量/历元或当前不支持的标准CRS，不等于可任意解释的未知标识。
                if (!standard.IsSuccess() && standard.GetStatus().GetCode() != StatusCode::InvalidCrs)
                {
                    return Output::Failure(standard.GetStatus());
                }
                resolved = CrsResolver::ResolveInBatch(alias->definition, *batch);
                if (!resolved.IsSuccess())
                {
                    return Output::Failure(resolved.GetStatus());
                }
                if (standard.IsSuccess() && (*resolved.GetValue())->GetCanonicalWkt() != (*standard.GetValue())->GetCanonicalWkt())
                {
                    return Output::Failure(WmsFailure(StatusCode::InvalidCrs));
                }
                if (standard.IsSuccess())
                {
                    resolved = standard;
                }
            }
            else if (!standard.IsSuccess() && standard.GetStatus().GetCode() == StatusCode::InvalidCrs && Lower(identifier).compare(0, 5, "epsg:") == 0)
            {
                // 仅接受固定登记表中确实存在的ESRI同编号；不修改通用EPSG解析或协议请求值。
                const auto compatible = CrsResolver::ResolveInBatch({CrsDialect::Authority, "ESRI:" + identifier.substr(5)}, *batch);
                if (!compatible.IsSuccess() && IsFatalCrsStatus(compatible.GetStatus().GetCode()))
                {
                    return Output::Failure(compatible.GetStatus());
                }
                if (compatible.IsSuccess())
                {
                    resolved = compatible;
                    numEsriAliases++;
                }
            }
            WmsCrsCandidate candidate;
            candidate.identifier = identifier;
            candidate.status = resolved.GetStatus();
            if (resolved.IsSuccess())
            {
                candidate.crs = *resolved.GetValue();
            }
            record->candidates.push_back(std::move(candidate));
        }
    }
    if (numEsriAliases != 0)
    {
        if (record->diagnostics.size() >= limits.numPlanUnits)
        {
            return Output::Failure(WmsFailure(StatusCode::ResourceExhausted));
        }
        WmsDiagnostic diagnostic;
        diagnostic.code = WmsDiagnosticCode::RegisteredEsriCrsAlias;
        diagnostic.action = WmsDiagnosticAction::PreservedWithWarning;
        diagnostic.field = WmsDiagnosticField::Crs;
        diagnostic.numOccurrences = numEsriAliases;
        record->diagnostics.push_back(diagnostic);
    }
    return Output::Success(std::shared_ptr<const WmsSourceSnapshot>(new WmsSourceSnapshot(std::move(record))));
}

Result<std::shared_ptr<const LayerSource>> WmsSourceFactory::CreateLayer(const WmsLayerSelection& selection, const std::shared_ptr<const void>& identity, const std::uint64_t instanceId, BudgetLedger ledger)
{
    using Output = Result<std::shared_ptr<const LayerSource>>;
    if (selection.geoServerDpi < -1 || selection.styleName.size() > 65536 || selection.format.size() > 65536 || selection.crsIdentifier.size() > 65536)
    {
        return Output::Failure(WmsFailure());
    }
    if (!selection.source || selection.source->record->ownerIdentity != identity || !identity || instanceId == 0 || selection.layerId == 0 || selection.layerId > selection.source->GetLayers().size())
    {
        return Output::Failure(WmsFailure());
    }
    const auto& layer = selection.source->GetLayers()[static_cast<std::size_t>(selection.layerId - 1)];
    if (selection.source->GetConnectionSpec().authentication && selection.source->GetConnectionSpec().authentication->IsRevoked())
    {
        return Output::Failure(WmsFailure(StatusCode::CredentialRevoked));
    }
    if (!layer.metadataStatus.IsSuccess())
    {
        return Output::Failure(layer.metadataStatus);
    }
    if (layer.name.empty() || layer.name.find(',') != std::string::npos || selection.styleName.find(',') != std::string::npos || (selection.styleKind != WmsStyleKind::ServiceDefault && selection.styleKind != WmsStyleKind::Named) || (selection.styleKind == WmsStyleKind::ServiceDefault && !selection.styleName.empty()) || (selection.styleKind == WmsStyleKind::Named && selection.styleName.empty()))
    {
        return Output::Failure(WmsFailure());
    }
    if (selection.styleKind == WmsStyleKind::Named)
    {
        const auto style = std::find_if(layer.styles.begin(), layer.styles.end(), [&](const WmsStyle& candidate)
                                        {
                                            return candidate.name == selection.styleName;
                                        });
        if (style == layer.styles.end())
        {
            return Output::Failure(WmsFailure());
        }
        if (!style->metadataStatus.IsSuccess())
        {
            return Output::Failure(style->metadataStatus);
        }
    }
    const auto& formats = selection.source->GetFormats();
    if (std::find(formats.begin(), formats.end(), selection.format) == formats.end() || std::find(layer.GetCrsIdentifiers().begin(), layer.GetCrsIdentifiers().end(), selection.crsIdentifier) == layer.GetCrsIdentifiers().end())
    {
        return Output::Failure(WmsFailure());
    }
    if (!IsSupportedWmsRasterFormat(selection.format))
    {
        return Output::Failure(WmsFailure(StatusCode::UnsupportedInput));
    }
    if (layer.noSubsets && std::none_of(layer.boundingBoxes.begin(), layer.boundingBoxes.end(), [&](const WmsBoundingBox& box)
                                       {
                                           return box.crsIdentifier == selection.crsIdentifier;
                                       }))
    {
        return Output::Failure(WmsFailure(StatusCode::UnsupportedInput));
    }
    if (selection.dimensions.size() > layer.dimensions.size())
    {
        return Output::Failure(WmsFailure());
    }
    std::uint64_t explicitBytes = 0;
    for (const auto& choice : selection.dimensions)
    {
        if (choice.first.empty() || choice.first.size() > 65536 || choice.second.size() > 65536 || (explicitBytes += choice.first.size() + choice.second.size() + 8) > 65536)
        {
            return Output::Failure(WmsFailure());
        }
    }
    const auto temporary = ledger.TryReserve(256 + 3 * explicitBytes + 256 * selection.dimensions.size());
    if (!temporary.IsSuccess())
    {
        return Output::Failure(temporary.GetStatus());
    }
    std::map<std::string, const std::string*> choices;
    for (const auto& choice : selection.dimensions)
    {
        if (!choices.emplace(Lower(choice.first), &choice.second).second)
        {
            return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "WMS dimension was supplied more than once"));
        }
    }
    std::uint64_t parameterBytes = 0;
    std::size_t numExplicit = 0;
    for (const auto& dimension : layer.dimensions)
    {
        const auto entry = choices.find(Lower(dimension.name));
        const bool supplied = entry != choices.end();
        const auto& value = supplied ? *entry->second : dimension.defaultValue;
        if ((!supplied && !dimension.hasDefault) || !dimension.AcceptsSingleValue(value, supplied))
        {
            return Output::Failure(Status::Error(supplied ? StatusCode::InvalidArgument : StatusCode::UnsupportedInput, OperationStage::Validation, supplied ? "WMS dimension value is not a supported member of its advertised domain" : "WMS dimension requires an explicit single value"));
        }
        if ((parameterBytes += dimension.name.size() + value.size() + 8) > 65536)
        {
            return Output::Failure(WmsFailure(StatusCode::ResourceExhausted));
        }
        numExplicit += supplied ? 1 : 0;
    }
    if (numExplicit != selection.dimensions.size())
    {
        return Output::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "WMS dimension was not advertised by the selected layer"));
    }
    const auto& candidates = selection.source->GetCrsCandidates();
    const auto found = std::find_if(candidates.begin(), candidates.end(), [&](const WmsCrsCandidate& candidate)
                                    {
                                        return candidate.identifier == selection.crsIdentifier;
                                    });
    if (found == candidates.end())
    {
        return Output::Failure(WmsFailure());
    }
    if (!found->status.IsSuccess())
    {
        return Output::Failure(found->status);
    }
    const auto reserved = ledger.TryReserve(4096 + 4 * (selection.styleName.size() + selection.format.size() + selection.crsIdentifier.size() + explicitBytes + parameterBytes) + 128 * (selection.dimensions.size() + layer.dimensions.size()));
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto record = std::make_shared<LayerSourceRecord>();
    record->lease = *reserved.GetValue();
    record->selection = selection;
    record->selection.geoServerDpi = selection.geoServerDpi < 0 ? selection.source->GetConnectionSpec().defaultGeoServerDpi : selection.geoServerDpi;
    record->authentication = selection.source->GetConnectionSpec().authentication;
    record->wmsDimensionParameters.reserve(layer.dimensions.size());
    for (const auto& dimension : layer.dimensions)
    {
        const auto entry = choices.find(Lower(dimension.name));
        record->wmsDimensionParameters.emplace_back(GetDimensionParameterName(dimension.name), entry == choices.end() ? dimension.defaultValue : *entry->second);
    }
    record->ownerIdentity = identity;
    record->sourceId = selection.source->GetSourceId();
    record->crs = found->crs;
    record->instanceId = instanceId;
    return Output::Success(std::shared_ptr<const LayerSource>(new LayerSource(std::move(record))));
}
Result<std::shared_ptr<const std::vector<WmsReportedDimension>>> ReadWmsReportedDimensions(const std::vector<WmsDimension>& dimensions, const std::vector<std::string>& warnings, BudgetLedger ledger)
{
    using Reports = std::vector<WmsReportedDimension>;
    using Output = Result<std::shared_ptr<const Reports>>;
    if (warnings.empty() || dimensions.empty())
    {
        return Output::Success({});
    }
    std::uint64_t bytes = 0;
    for (const auto& warning : warnings)
    {
        bytes += warning.size();
    }
    const auto reserved = ledger.TryReserve(1024 + 6 * bytes + 512 * warnings.size());
    if (!reserved.IsSuccess())
    {
        return Output::Failure(reserved.GetStatus());
    }
    const auto owner = std::make_shared<std::pair<AllocationLease, Reports>>(*reserved.GetValue(), Reports{});
    for (const auto& dimension : dimensions)
    {
        const auto key = Lower(GetDimensionParameterName(dimension.name));
        bool found = false, ambiguous = false;
        WmsReportedDimension report;
        for (const auto& warning : warnings)
        {
            const bool nearest = warning.compare(0, 22, "99 Nearest value used:") == 0;
            if (!nearest && warning.compare(0, 22, "99 Default value used:") != 0)
            {
                continue;
            }
            const auto start = warning.find_first_not_of(" \t", 22);
            const auto equals = start == std::string::npos ? std::string::npos : warning.find('=', start);
            if (equals == std::string::npos || equals - start != key.size() || Lower(warning.substr(start, key.size())) != key)
            {
                continue;
            }
            if (warning.size() <= equals + 2 + dimension.units.size() || warning.compare(warning.size() - dimension.units.size(), dimension.units.size(), dimension.units) != 0)
            {
                ambiguous = true;
                break;
            }
            const auto end = warning.size() - dimension.units.size() - 1;
            const auto value = warning.substr(equals + 1, end - equals - 1);
            if (warning[end] != ' ' || value.empty() || value.front() == ' ' || value.back() == ' ' || value.find_first_of(",/") != std::string::npos || std::any_of(value.begin(), value.end(), [](const unsigned char character) { return character < 32 || character == 127; }) || (found && (nearest != report.usedNearest || value != report.value)))
            {
                ambiguous = true;
                break;
            }
            report = {dimension.name, value, dimension.units, nearest};
            found = true;
        }
        if (found && !ambiguous)
        {
            owner->second.push_back(std::move(report));
        }
    }
    return Output::Success(owner->second.empty() ? std::shared_ptr<const Reports>() : std::shared_ptr<const Reports>(owner, &owner->second));
}
const WmsSourceRecord& WmsSourceFactory::Read(const WmsSourceSnapshot& source)
{
    return *source.record;
}
} // namespace detail
} // namespace mapweaver
