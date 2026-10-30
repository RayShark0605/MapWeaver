#include "CrsCatalogResolver.h"
namespace mapweaver
{
CrsCatalogSnapshot::CrsCatalogSnapshot(std::shared_ptr<const detail::CrsCatalogRecord> input)
    : record(std::move(input))
{
}
const std::vector<CrsCatalogEntry>& CrsCatalogSnapshot::GetEntries() const noexcept
{
    return record->entries;
}
const std::string& CrsCatalogSnapshot::GetDatabaseHash() const noexcept
{
    return record->databaseHash;
}
CrsMetadataSnapshot::CrsMetadataSnapshot(std::shared_ptr<const detail::CrsMetadataRecord> input)
    : record(std::move(input))
{
}
const CrsDefinition& CrsMetadataSnapshot::GetDefinition() const noexcept
{
    return record->definition;
}
const std::string& CrsMetadataSnapshot::GetName() const noexcept
{
    return record->name;
}
const std::string& CrsMetadataSnapshot::GetAuthorityIdentifier() const noexcept
{
    return record->authorityIdentifier;
}
const std::string& CrsMetadataSnapshot::GetTypeName() const noexcept
{
    return record->typeName;
}
const std::string& CrsMetadataSnapshot::GetCelestialBodyName() const noexcept
{
    return record->celestialBodyName;
}
const std::string& CrsMetadataSnapshot::GetDatumName() const noexcept
{
    return record->datumName;
}
const std::string& CrsMetadataSnapshot::GetEllipsoidName() const noexcept
{
    return record->ellipsoidName;
}
const std::string& CrsMetadataSnapshot::GetProjectionMethodName() const noexcept
{
    return record->projectionMethodName;
}
const std::string& CrsMetadataSnapshot::GetCanonicalWkt() const noexcept
{
    return record->canonicalWkt;
}
const std::string& CrsMetadataSnapshot::GetDatabaseHash() const noexcept
{
    return record->databaseHash;
}
const std::vector<CrsAxis>& CrsMetadataSnapshot::GetAxes() const noexcept
{
    return record->axes;
}
const CrsAreaOfUse& CrsMetadataSnapshot::GetAreaOfUse() const noexcept
{
    return record->areaOfUse;
}
Result<std::shared_ptr<const CrsSnapshot>> CrsMetadataSnapshot::GetResolvedCrs() const
{
    return record->resolved;
}
}
