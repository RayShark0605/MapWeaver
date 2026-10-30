#include "CustomCrsLibrary.h"
#include <algorithm>
namespace mapweaver
{
namespace app
{
CustomCrsLibrary::CustomCrsLibrary(std::shared_ptr<MapSession> session)
    : session(std::move(session))
{
}
StoreResult CustomCrsLibrary::Load(const QString& configPath)
{
    const auto result = store.Load(configPath);
    if (result.IsSuccess())
    {
        cache.clear();
    }
    return result;
}
StoreResult CustomCrsLibrary::Save(const QVector<CustomCrsRecord>& records)
{
    const auto result = store.Save(records);
    if (result.IsSuccess())
    {
        cache.erase(std::remove_if(cache.begin(), cache.end(), [&](const Cached& cached)
                                   {
                                       return std::none_of(records.begin(), records.end(), [&](const CustomCrsRecord& record)
                                                           {
                                                               return record.id == cached.record.id && record.revision == cached.record.revision;
                                                           });
                                   }),
                    cache.end());
    }
    return result;
}
const QVector<CustomCrsRecord>& CustomCrsLibrary::GetRecords() const noexcept
{
    return store.GetRecords();
}
std::shared_ptr<MapSession> CustomCrsLibrary::GetSession() const
{
    return session;
}
std::shared_ptr<const CrsSnapshot> CustomCrsLibrary::FindResolved(const CustomCrsRecord& record) const
{
    for (const auto& cached : cache)
    {
        if (cached.record.id == record.id && cached.record.revision == record.revision && cached.record.definition.dialect == record.definition.dialect && cached.record.definition.text == record.definition.text)
        {
            return cached.crs;
        }
    }
    return {};
}
void CustomCrsLibrary::RememberResolved(const CustomCrsRecord& record, std::shared_ptr<const CrsSnapshot> crs)
{
    if (!crs || crs->GetDefinition().dialect != record.definition.dialect || crs->GetDefinition().text != record.definition.text || FindResolved(record))
    {
        return;
    }
    cache.erase(std::remove_if(cache.begin(), cache.end(), [&](const Cached& cached)
                               {
                                   return cached.record.id == record.id;
                               }),
                cache.end());
    cache.push_back({record, std::move(crs)});
}
}
}
