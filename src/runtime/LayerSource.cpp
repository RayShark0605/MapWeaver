#include "LayerSourceRecord.h"
#include "../wms/WmsSourceBounds.h"

namespace mapweaver
{
LayerSource::LayerSource(std::shared_ptr<const detail::LayerSourceRecord> record) : record(std::move(record))
{
}
std::uint64_t LayerSource::GetInstanceId() const noexcept
{
    return record->instanceId;
}
LayerSourceKind LayerSource::GetKind() const noexcept
{
    return record->arcGis ? LayerSourceKind::ArcGisRest : record->wmts ? LayerSourceKind::Wmts : record->xyz ? LayerSourceKind::Xyz : LayerSourceKind::Wms;
}
bool LayerSource::HasRevokedAuthentication() const noexcept
{
    return record->authentication && record->authentication->IsRevoked();
}
std::shared_ptr<ConnectionAuthentication> LayerSource::GetConnectionAuthentication() const noexcept
{
    return record->authentication;
}
const WmsLayerSelection* LayerSource::GetWmsSelection() const noexcept
{
    return record->selection.source ? &record->selection : nullptr;
}
const XyzSourceSpec* LayerSource::GetXyzSpec() const noexcept
{
    return record->xyz.get();
}
const WmtsLayerSelection* LayerSource::GetWmtsSelection() const noexcept
{
    return record->wmts.get();
}
const ArcGisLayerSelection* LayerSource::GetArcGisSelection() const noexcept
{
    return record->arcGis.get();
}
const std::shared_ptr<const CrsSnapshot>& LayerSource::GetCrs() const noexcept
{
    return record->crs;
}
const std::string& LayerSource::GetDisplayName() const noexcept
{
    if (record->arcGis)
    {
        return record->arcGisTitle;
    }
    if (record->xyz)
    {
        return record->xyz->name;
    }
    if (record->wmts)
    {
        const auto& layer = record->wmts->source->GetLayers()[record->wmtsLayerIndex];
        return layer.title.empty() ? layer.identifier : layer.title;
    }
    const auto& layer = record->selection.source->GetLayers()[record->selection.layerId - 1];
    return layer.title.empty() ? layer.name : layer.title;
}
const std::string& LayerSource::GetFormat() const noexcept
{
    return record->arcGis ? record->arcGisMediaType : record->wmts ? record->wmts->format : record->xyz ? record->xyz->format : record->selection.format;
}
Result<std::array<double, 4>> LayerSource::GetDisplayBounds() const
{
    if (record->xyz || record->wmts || record->arcGis)
    {
        return Result<std::array<double, 4>>::Success(record->tileBounds);
    }
    return detail::GetWmsSourceDisplayBounds(*this);
}
const detail::LayerSourceRecord& detail::LayerSourceAccess::Read(const LayerSource& source) noexcept
{
    return *source.record;
}
std::shared_ptr<const LayerSource> detail::LayerSourceAccess::Create(std::shared_ptr<const LayerSourceRecord> record)
{
    return std::shared_ptr<const LayerSource>(new LayerSource(std::move(record)));
}
}
