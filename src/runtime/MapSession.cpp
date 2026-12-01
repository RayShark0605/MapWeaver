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
Result<std::shared_ptr<TaskHandle>> MapSession::Identify(const IdentifySpec& spec)
{
    return runtime->Identify(record->value.sessionId, spec);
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
Result<std::shared_ptr<TaskHandle>> MapSession::DiscoverWmts(const WmtsConnectionSpec& connectionSpec)
{
    return runtime->DiscoverWmts(record->value.sessionId, connectionSpec);
}
Result<std::shared_ptr<TaskHandle>> MapSession::DiscoverArcGis(const ArcGisConnectionSpec& connectionSpec)
{
    return runtime->DiscoverArcGis(record->value.sessionId, connectionSpec);
}
Result<std::shared_ptr<ArcGisOAuthLogin>> MapSession::BeginArcGisOAuth(const ArcGisOAuthRegistration& registration)
{
    return runtime->BeginArcGisOAuth(record->value.sessionId, registration);
}
Result<std::shared_ptr<TaskHandle>> MapSession::RefreshArcGisOAuth(const std::shared_ptr<ConnectionAuthentication>& identity)
{
    return runtime->RefreshArcGisOAuth(record->value.sessionId, identity);
}
Result<std::shared_ptr<TaskHandle>> MapSession::AcquireArcGisToken(const ArcGisTokenRequest& request, const std::string& username, const std::string& password)
{
    return runtime->AcquireArcGisToken(record->value.sessionId, request, username, password);
}
Result<std::shared_ptr<TaskHandle>> MapSession::ExchangeArcGisToken(const ArcGisFederationRequest& request, const std::shared_ptr<ConnectionAuthentication>& portal)
{
    return runtime->ExchangeArcGisToken(record->value.sessionId, request, portal);
}
} // namespace mapweaver
