#include <mapweaver/MapSession.h>
#include "RuntimeState.h"

namespace mapweaver
{
MapSession::MapSession(std::shared_ptr<detail::RuntimeState> runtime, std::shared_ptr<detail::SessionRecord> record)
    : runtime(std::move(runtime)), record(std::move(record))
{
}
MapSession::~MapSession()
{
    if (record->registered)
    {
        runtime->CloseSession(record);
    }
}
SessionState MapSession::GetState() const
{
    return runtime->GetSessionState(record);
}
Result<std::shared_ptr<NotificationBinding>> MapSession::BindNotifications(std::shared_ptr<INotificationContext> context, NotificationHandler handler)
{
    return runtime->Bind(record, std::move(context), std::move(handler));
}
Result<std::shared_ptr<TaskHandle>> MapSession::Refresh()
{
    return runtime->ApplyScene(record->value.sessionId, SceneSpec(), true);
}
Result<std::shared_ptr<TaskHandle>> MapSession::ApplyScene(const SceneSpec& sceneSpec)
{
    return runtime->ApplyScene(record->value.sessionId, sceneSpec);
}
std::shared_ptr<CloseHandle> MapSession::Close()
{
    return runtime->CloseSession(record);
}
Result<std::shared_ptr<TaskHandle>> MapSession::ResolveCrs(const CrsDefinition& definition)
{
    return runtime->ResolveCrs(record->value.sessionId, definition);
}
Result<std::shared_ptr<TaskHandle>> MapSession::ListCrs(const CrsCatalogQuery& query)
{
    return runtime->ListCrs(record->value.sessionId, query);
}
Result<std::shared_ptr<TaskHandle>> MapSession::InspectCrs(const CrsDefinition& definition)
{
    return runtime->InspectCrs(record->value.sessionId, definition);
}
Result<std::shared_ptr<TaskHandle>> MapSession::ResolveViewBounds(const ViewBoundsSpec& spec)
{
    return runtime->ResolveViewBounds(record->value.sessionId, spec);
}
Result<std::shared_ptr<TaskHandle>> MapSession::ResolveLayerBounds(const LayerBoundsSpec& spec)
{
    return runtime->ResolveLayerBounds(record->value.sessionId, spec);
}
Result<std::shared_ptr<TaskHandle>> MapSession::DiscoverWms(const WmsConnectionSpec& connectionSpec)
{
    return runtime->DiscoverWms(record->value.sessionId, connectionSpec);
}
} // namespace mapweaver
