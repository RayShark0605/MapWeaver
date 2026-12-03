#include <mapweaver/Runtime.h>
#include <mapweaver/FrameSnapshot.h>
#include <iostream>
#include <algorithm>
#include <thread>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

/** @brief 只使用公开头文件。输出用于连接临时受控浏览器的私有管道，不显示或持久化 code/verifier/token。 */
int RunOAuthConsumer(const std::string& directory, const std::string& base, const std::string& failure)
{
    using namespace mapweaver;
    RuntimeOptions settings;
    settings.resourceLocations.resourceDirectory = directory;
    const auto runtime = Runtime::Create(settings);
    if (!runtime.IsSuccess()) { return 140; }
    const auto opened = (*runtime.GetValue())->CreateMapSession();
    if (!opened.IsSuccess()) { return 141; }
    const auto session = *opened.GetValue();
    ArcGisOAuthRegistration registration;
    registration.issuer = base + "/oauth-fixture";
    registration.authorizationEndpoint = registration.issuer + "/authorize?tenant=Arc%2BGIS";
    registration.tokenEndpoint = registration.issuer + "/token";
    if (!failure.empty())
    {
        registration.tokenEndpoint += "-" + failure;
    }
    registration.tokenEndpoint += "?tenant=Arc%2BGIS";
    registration.clientId = "installed-public-client";
    registration.authorizationScope = "map.read";
    registration.allowEphemeralPort = true;
    registration.callbackPath = "/map/callback";
    registration.resourceRoot = base + "/auth/service";
    for (const auto role : {ServiceRequestRole::Catalog, ServiceRequestRole::Map, ServiceRequestRole::Identify})
    {
        registration.scopes.push_back({registration.resourceRoot, role, true, false});
    }
    const auto login = session->BeginArcGisOAuth(registration);
    if (!login.IsSuccess()) { return 142; }
    std::cout << (*login.GetValue())->GetAuthorizationUrl() << std::endl;
    const auto task = (*login.GetValue())->GetTask();
    const auto done = AwaitPublicTask(Result<std::shared_ptr<TaskHandle>>::Success(task));
    const auto grant = done.GetAuthentication();
    if (!failure.empty())
    {
        return !grant.IsSuccess() && done.GetCompletionStatus().GetCode() == (failure == "refused" ? StatusCode::OriginAuthenticationFailed : StatusCode::RedirectRejected) ? 0 : 152;
    }
    if (!done.GetCompletionStatus().IsSuccess() || !grant.IsSuccess()) { return 143; }
    const auto identity = *grant.GetValue();
    const auto info = identity->GetArcGisTokenInfo();
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (!info || info->kind != ArcGisTokenKind::UserOAuth || !info->httpsOnly || info->issuerUrl != registration.tokenEndpoint || info->expiresUtcMilliseconds <= now + 270000 || info->expiresUtcMilliseconds > now + 300500) { return 144; }
    WmsConnectionSpec wms;
    wms.url = registration.resourceRoot + "/capabilities";
    wms.authentication = identity;
    const auto catalog = AwaitPublicTask(session->DiscoverWms(wms)).GetWmsSource();
    if (!catalog.IsSuccess()) { return 145; }
    WmsLayerSelection selection;
    selection.source = *catalog.GetValue();
    selection.layerId = 2;
    selection.crsIdentifier = "CRS:84";
    selection.format = "image/png";
    const auto source = (*runtime.GetValue())->CreateLayerSource(selection);
    if (!source.IsSuccess()) { return 146; }
    SceneSpec scene;
    scene.view.crs = (*source.GetValue())->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid = {3, 2, {{10, 20, 0, 50, 0, -15}}};
    scene.layers.push_back({*source.GetValue(), true});
    for (unsigned generation = 0; generation < 2; generation++)
    {
        const auto frame = AwaitPublicTask(generation == 0 ? session->ApplyScene(scene) : session->Refresh()).GetFrame();
        if (!frame.IsSuccess() || (*frame.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete) { return 147; }
        const auto plane = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
        if (!plane.IsSuccess()) { return 148; }
        const auto* first = static_cast<const std::uint8_t*>(plane.GetValue()->data);
        if (first[0] != 36 || first[1] != 120 || first[2] != 170 || first[3] != 255) { return 149; }
        if (generation == 1)
        {
            IdentifySpec click;
            click.frame = *frame.GetValue();
            click.instanceId = (*source.GetValue())->GetInstanceId();
            const auto hit = AwaitPublicTask(session->Identify(click)).GetIdentify();
            if (!hit.IsSuccess() || (*hit.GetValue())->layers.size() != 1 || (*hit.GetValue())->layers.front().records.size() != 1 || (*hit.GetValue())->layers.front().records.front().id != "blue") { return 150; }
        }
    }
    identity->Revoke();
    const auto rejected = AwaitPublicTask(session->Refresh());
    return rejected.GetCompletionStatus().GetCode() == StatusCode::CredentialRevoked && !rejected.GetFrame().IsSuccess() ? 0 : 151;
}

/** @brief 同一个已加载的 MapServer 子层在原身份上续期；服务以实际收到的访问材料决定像元及识别记录。 */
int RunOAuthRenewalConsumer(const std::string& directory, const std::string& base, const std::string& scenario)
{
    using namespace mapweaver;
    RuntimeOptions settings;
    settings.resourceLocations.resourceDirectory = directory;
    const auto runtime = Runtime::Create(settings);
    if (!runtime.IsSuccess()) { return 153; }
    const auto opened = (*runtime.GetValue())->CreateMapSession();
    if (!opened.IsSuccess()) { return 154; }
    const auto session = *opened.GetValue();
    ArcGisOAuthRegistration registration;
    registration.issuer = base + "/oauth-fixture";
    registration.authorizationEndpoint = registration.issuer + "/authorize?tenant=Arc%2BGIS";
    registration.tokenEndpoint = registration.issuer + "/token?tenant=Arc%2BGIS";
    if (scenario == "rotate")
    {
        // HTTPS 的协议名不区分大小写；首登与原图续期都应给同一个已登记的 TLS 端点。
        registration.tokenEndpoint.replace(0, 5, "HTTPS");
    }
    registration.clientId = "installed-public-client";
    registration.authorizationScope = "map.read";
    registration.allowEphemeralPort = true;
    registration.callbackPath = "/map/callback";
    registration.resourceRoot = base + "/arcgis/rest/services/City/MapServer";
    for (const auto role : {ServiceRequestRole::Catalog, ServiceRequestRole::Map, ServiceRequestRole::Identify})
    {
        registration.scopes.push_back({registration.resourceRoot, role, true, false});
    }
    const auto login = session->BeginArcGisOAuth(registration);
    if (!login.IsSuccess()) { return 155; }
    std::cout << (*login.GetValue())->GetAuthorizationUrl() << std::endl;
    const auto got = AwaitPublicTask(Result<std::shared_ptr<TaskHandle>>::Success((*login.GetValue())->GetTask())).GetAuthentication();
    if (!got.IsSuccess()) { return 156; }
    const auto identity = *got.GetValue();
    if (identity->HasOAuthRefreshGrant() != (scenario != "none")) { return 157; }
    const auto discovered = AwaitPublicTask(session->DiscoverArcGis({registration.resourceRoot, false, identity})).GetArcGisSource();
    if (!discovered.IsSuccess()) { return 158; }
    ArcGisLayerSelection selection;
    selection.source = *discovered.GetValue();
    selection.mode = ArcGisRenderMode::DynamicExport;
    selection.layerIds = {19};
    const auto created = (*runtime.GetValue())->CreateLayerSource(selection);
    if (!created.IsSuccess()) { return 159; }
    const auto source = *created.GetValue();
    SceneSpec scene;
    scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
    scene.view.crs = source->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
    const auto verify = [&](const int number)
    {
        const auto frame = AwaitPublicTask(number ? session->Refresh() : session->ApplyScene(scene)).GetFrame();
        if (!frame.IsSuccess() || (*frame.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete || (*frame.GetValue())->GetMetadata().layers.front().source->GetInstanceId() != source->GetInstanceId()) { return false; }
        const auto plane = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
        if (!plane.IsSuccess() || static_cast<const std::uint8_t*>(plane.GetValue()->data)[1] != 60 + 25 * number) { return false; }
        IdentifySpec click;
        click.frame = *frame.GetValue();
        click.instanceId = source->GetInstanceId();
        click.column = 6;
        click.row = 4;
        const auto identified = AwaitPublicTask(session->Identify(click)).GetIdentify();
        if (!identified.IsSuccess() || (*identified.GetValue())->layers.front().records.size() != 1) { return false; }
        const auto& fields = (*identified.GetValue())->layers.front().records.front().fields;
        return std::any_of(fields.begin(), fields.end(), [&](const IdentifyField& field) { return field.name == "credentialGeneration" && field.value == std::to_string(number); });
    };
    if (!verify(0)) { return 160; }
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (!identity->IsExpired() && std::chrono::steady_clock::now() < limit)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!identity->IsExpired() || AwaitPublicTask(session->Refresh()).GetCompletionStatus().GetCode() != StatusCode::CredentialExpired) { return 161; }
    if (scenario == "none")
    {
        return session->RefreshArcGisOAuth(identity).GetStatus().GetCode() == StatusCode::CredentialExpired ? 0 : 162;
    }
    for (int number = 1; number <= 3; number++)
    {
        const auto first = session->RefreshArcGisOAuth(identity);
        const auto same = session->RefreshArcGisOAuth(identity);
        if (!first.IsSuccess() || !same.IsSuccess() || *first.GetValue() != *same.GetValue()) { return 163; }
        if (scenario == "cancel" || scenario == "revoke")
        {
            std::string message;
            if (!std::getline(std::cin, message) || message != "invalidate") { return 164; }
            if (scenario == "cancel") { (*first.GetValue())->Cancel(); }
            else { identity->Revoke(); }
            std::cout << "invalidated" << std::endl;
        }
        const auto done = AwaitPublicTask(first);
        if (scenario != "rotate")
        {
            const auto expected = scenario == "refused" ? StatusCode::OriginAuthenticationFailed : scenario == "redirect" ? StatusCode::RedirectRejected : scenario == "cancel" ? StatusCode::Canceled : StatusCode::CredentialRevoked;
            if (done.GetCompletionStatus().GetCode() != expected || done.GetAuthentication().IsSuccess()) { return 165; }
            const auto barrier = session->Close();
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(4);
            while (!barrier->GetState().IsQuiescent() && std::chrono::steady_clock::now() < end) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
            return barrier->GetState().IsQuiescent() && !identity->HasOAuthRefreshGrant() && (identity->IsExpired() || identity->IsRevoked()) ? 0 : 166;
        }
        const auto renewed = done.GetAuthentication();
        if (!renewed.IsSuccess() || *renewed.GetValue() != identity || identity->IsExpired() || !identity->GetArcGisTokenInfo()->httpsOnly || !identity->HasOAuthRefreshGrant() || !verify(number)) { return 167; }
    }
    identity->Revoke();
    return !identity->HasOAuthRefreshGrant() && session->RefreshArcGisOAuth(identity).GetStatus().GetCode() == StatusCode::CredentialRevoked ? 0 : 168;
}
