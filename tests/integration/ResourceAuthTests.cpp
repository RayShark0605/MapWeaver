#include "../support/SceneFixture.h"
#include <mapweaver/Identify.h>

using namespace mapweaver;
using namespace mapweaver_test;

namespace
{
ConnectionAuthSpec Access(SceneFixture& fixture, const std::string& path, const ResourceAuthMethod method)
{
    ConnectionAuthSpec auth;
    auth.method = method;
    if (method == ResourceAuthMethod::ApiKeyHeader)
    {
        auth.headerName = "X-Api-Key";
    }
    for (const auto role : {ServiceRequestRole::Catalog, ServiceRequestRole::Map, ServiceRequestRole::Identify})
    {
        auth.scopes.push_back({fixture.server.Url("valid", path), role, true, false});
    }
    return auth;
}
WmsConnectionSpec Connection(SceneFixture& fixture, const std::string& path, const std::shared_ptr<ConnectionAuthentication>& identity)
{
    WmsConnectionSpec connection;
    connection.url = fixture.server.Url("valid", path + "/capabilities");
    connection.authentication = identity;
    return connection;
}
TaskOutcome Discover(SceneFixture& fixture, const WmsConnectionSpec& connection)
{
    const auto task = fixture.core->session->DiscoverWms(connection);
    REQUIRE(task.IsSuccess());
    return fixture.Await(*task.GetValue());
}
}
TEST_CASE("ArcGisOAuthCanceledExpiredAndClosedSessionsCannotAcquireIdentity")
{
    SceneFixture fixture;
    ArcGisOAuthRegistration registration;
    registration.issuer = fixture.server.Url("valid", "/oauth-fixture");
    registration.authorizationEndpoint = registration.issuer + "/authorize";
    registration.tokenEndpoint = registration.issuer + "/token";
    registration.clientId = "installed-public-client";
    registration.allowEphemeralPort = true;
    registration.resourceRoot = fixture.server.Url("valid", "/auth/service");
    registration.scopes = {{registration.resourceRoot, ServiceRequestRole::Catalog, true, false}};
    auto conflicting = registration;
    conflicting.authorizationEndpoint += "?%73tate=predefined";
    CHECK(fixture.core->session->BeginArcGisOAuth(conflicting).GetStatus().GetCode() == StatusCode::InvalidArgument);
    conflicting = registration;
    conflicting.tokenEndpoint += "?Grant_Type=another";
    CHECK(fixture.core->session->BeginArcGisOAuth(conflicting).GetStatus().GetCode() == StatusCode::InvalidArgument);
    for (const std::string scenario : {"cancel", "release", "timeout", "close"})
    {
        const auto opened = fixture.core->state->CreateMapSession();
        REQUIRE(opened.IsSuccess());
        const auto session = *opened.GetValue();
        registration.browserTimeout = scenario == "timeout" ? std::chrono::milliseconds(65) : std::chrono::seconds(5);
        const auto makeLogin = [&]
        {
            const auto login = session->BeginArcGisOAuth(registration);
            REQUIRE(login.IsSuccess());
            return *login.GetValue();
        };
        auto login = makeLogin();
        const auto pending = login->GetTask();
        REQUIRE(pending);
        CHECK(login->GetAuthorizationUrl().find("code_verifier") == std::string::npos);
        if (scenario == "cancel")
        {
            REQUIRE(pending->Cancel().IsSuccess());
        }
        else if (scenario == "release")
        {
            login.reset();
        }
        else if (scenario == "close")
        {
            session->Close();
        }
        const auto outcome = fixture.Await(pending);
        CHECK(outcome.GetCompletionStatus().GetCode() == (scenario == "timeout" ? StatusCode::DeadlineExceeded : StatusCode::Canceled));
        CHECK_FALSE(outcome.GetAuthentication().IsSuccess());
        const auto barrier = session->Close();
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        while (!barrier->GetState().IsQuiescent() && std::chrono::steady_clock::now() < until)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(barrier->GetState().IsQuiescent());
    }
    CHECK(fixture.server.RequestCount("/oauth-fixture/token") == 0);
    CHECK(fixture.server.RequestCount("/auth/service/map") == 0);
}
TEST_CASE("AuthenticatedWmsReadsIndependentMapsAndIdentifyWithoutGlobalAccount")
{
    SceneFixture fixture;
    const auto blue = fixture.core->state->CreateConnectionAuthentication(Access(fixture, "/auth/service", ResourceAuthMethod::Bearer), "fixture.blue");
    const auto red = fixture.core->state->CreateConnectionAuthentication(Access(fixture, "/auth/service", ResourceAuthMethod::ApiKeyHeader), "fixture.red");
    REQUIRE(blue.IsSuccess());
    REQUIRE(red.IsSuccess());
    const auto render = [&](const std::shared_ptr<ConnectionAuthentication>& identity, const bool isBlue)
    {
        const auto discovery = Discover(fixture, Connection(fixture, "/auth/service", identity));
        REQUIRE(discovery.GetCompletionStatus().IsSuccess());
        WmsLayerSelection chosen;
        chosen.source = *discovery.GetWmsSource().GetValue();
        chosen.layerId = 2;
        chosen.crsIdentifier = "CRS:84";
        chosen.format = "image/png";
        const auto layer = fixture.core->state->CreateLayerSource(chosen);
        REQUIRE(layer.IsSuccess());
        const auto frame = fixture.Frame(fixture.Scene(*layer.GetValue()));
        REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        const auto bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        CHECK(bytes[0] == (isBlue ? 36 : 180));
        CHECK(bytes[1] == (isBlue ? 120 : 60));
        IdentifySpec spec;
        spec.frame = frame;
        spec.instanceId = (*layer.GetValue())->GetInstanceId();
        const auto query = fixture.core->session->Identify(spec);
        REQUIRE(query.IsSuccess());
        const auto identified = fixture.Await(*query.GetValue());
        REQUIRE(identified.GetCompletionStatus().IsSuccess());
        REQUIRE(identified.GetIdentify().GetValue()->get()->layers.front().records.size() == 1);
        CHECK(identified.GetIdentify().GetValue()->get()->layers.front().records.front().id == (isBlue ? "blue" : "red"));
    };
    render(*blue.GetValue(), true);
    (*blue.GetValue())->Revoke();
    const auto refreshed = fixture.core->session->Refresh();
    REQUIRE(refreshed.IsSuccess());
    const auto rejected = fixture.Await(*refreshed.GetValue());
    CHECK(rejected.GetCompletionStatus().GetCode() == StatusCode::CredentialRevoked);
    CHECK_FALSE(rejected.GetFrame().IsSuccess());
    render(*red.GetValue(), false);
    CHECK(fixture.server.RequestCount("/auth/service/map") == 2);
    CHECK(fixture.server.RequestCount("/auth/service/info") == 2);
    CHECK_FALSE(Discover(fixture, Connection(fixture, "/auth/service", nullptr)).GetWmsSource().IsSuccess());
    fixture.core->state->Close();
    CHECK((*red.GetValue())->IsRevoked());
}
TEST_CASE("ScopedWmtsXyzAndArcGisKeepExportReferencesIndependent")
{
    SceneFixture fixture;
    const auto identity = [&](const std::string& path, const std::string& token, const std::vector<ServiceRequestRole>& roles)
    {
        ConnectionAuthSpec spec;
        for (const auto role : roles)
        {
            spec.scopes.push_back({fixture.server.Url("valid", path), role, true, false});
        }
        const auto made = fixture.core->state->CreateConnectionAuthentication(spec, token);
        REQUIRE(made.IsSuccess());
        return *made.GetValue();
    };
    const auto arcAuth = identity("/arcgis/rest/services/City/MapServer", "fixture.arc", {ServiceRequestRole::Catalog, ServiceRequestRole::Map, ServiceRequestRole::Identify});
    const auto read = fixture.core->session->DiscoverArcGis({fixture.server.Url("valid", "/arcgis/rest/services/City/MapServer"), false, arcAuth});
    REQUIRE(read.IsSuccess());
    const auto catalog = fixture.Await(*read.GetValue()).GetArcGisSource();
    REQUIRE(catalog.IsSuccess());
    ArcGisLayerSelection subset;
    subset.source = *catalog.GetValue();
    subset.layerIds = {19};
    const auto arc = fixture.core->state->CreateLayerSource(subset);
    REQUIRE(arc.IsSuccess());
    auto scene = fixture.Scene(*arc.GetValue());
    scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
    const auto wmtsAuth = identity("/wmts", "fixture.wmts", {ServiceRequestRole::Catalog, ServiceRequestRole::Tile, ServiceRequestRole::Identify});
    const auto wmtsRead = fixture.core->session->DiscoverWmts({fixture.server.Url("valid", "/wmts/shared.xml"), WmtsCapabilitiesBinding::Document, false, wmtsAuth});
    REQUIRE(wmtsRead.IsSuccess());
    const auto wmts = fixture.Await(*wmtsRead.GetValue()).GetWmtsSource();
    REQUIRE(wmts.IsSuccess());
    const auto tile = fixture.core->state->CreateLayerSource(WmtsLayerSelection{*wmts.GetValue(), "grid", "base", "image/png", "geographic", {}, WmtsTileBinding::Kvp});
    REQUIRE(tile.IsSuccess());
    const auto xyzAuth = identity("/tiles", "fixture.xyz", {ServiceRequestRole::Tile});
    const auto xyz = fixture.core->state->CreateLayerSource(XyzSourceSpec{"tiles", fixture.server.Url("valid", "/tiles/{z}/{x}/{y}.png"), scene.view.crs, 18, 18, false, "image/png", xyzAuth});
    REQUIRE(xyz.IsSuccess());
    scene.layers = {{*xyz.GetValue(), true, SamplingPolicy::NearestNeighbor}, {*tile.GetValue(), true, SamplingPolicy::NearestNeighbor}, {*arc.GetValue(), true, SamplingPolicy::NearestNeighbor}};
    const auto frame = fixture.Frame(scene);
    REQUIRE(frame->GetMetadata().numSucceededLayers == 3);
    CHECK(frame->GetMetadata().numContributingLayers == 3);
    const auto pixel = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixel.IsSuccess());
    CHECK(static_cast<const std::uint8_t*>(pixel.GetValue()->data)[1] == 70);
    CHECK(fixture.server.RequestCount("/observed/reference-anonymous") == 1);
    CHECK(fixture.server.RequestCount("/observed/reference-with-header") == 0);
    IdentifySpec hit;
    hit.frame = frame;
    hit.instanceId = (*arc.GetValue())->GetInstanceId();
    hit.column = 6;
    hit.row = 4;
    const auto queried = fixture.core->session->Identify(hit);
    REQUIRE(queried.IsSuccess());
    CHECK(fixture.Await(*queried.GetValue()).GetCompletionStatus().IsSuccess());
    CHECK(fixture.server.RequestCount("/arcgis/rest/services/City/MapServer/identify") == 1);
}
TEST_CASE("BasicWaitsForRealmAndUsesDeclaredOrConfiguredCharsetOnce")
{
    SceneFixture fixture;
    for (const std::string kind : {"basic-utf8", "basic-default", "basic-legacy", "basic-wrong-realm", "basic-rejected"})
    {
        const auto path = "/auth/" + kind;
        auto spec = Access(fixture, path, ResourceAuthMethod::Basic);
        spec.basicRealm = "maps, east";
        const bool legacy = kind == "basic-legacy";
        spec.basicDefaultCharset = legacy || kind == "basic-utf8" ? BasicDefaultCharset::Latin1 : BasicDefaultCharset::Utf8;
        const auto identity = fixture.core->state->CreateBasicConnectionAuthentication(spec, legacy ? "café" : "地图", kind == "basic-rejected" ? "incorrect" : legacy ? "été:7" : "café:7");
        REQUIRE(identity.IsSuccess());
        const auto discovered = Discover(fixture, Connection(fixture, path, *identity.GetValue()));
        INFO(kind);
        const auto observed = "/observed/" + kind;
        if (kind == "basic-wrong-realm" || kind == "basic-rejected")
        {
            CHECK(discovered.GetCompletionStatus().GetCode() == StatusCode::OriginAuthenticationFailed);
            CHECK(fixture.server.RequestCount(observed + "/challenge") == 1);
            CHECK(fixture.server.RequestCount(observed + "/wrong-credential") == (kind == "basic-rejected" ? 1 : 0));
            CHECK(fixture.server.RequestCount(observed + "/authenticated") == 0);
            continue;
        }
        REQUIRE(discovered.GetWmsSource().IsSuccess());
        WmsLayerSelection selected;
        selected.source = *discovered.GetWmsSource().GetValue();
        selected.layerId = 2;
        selected.format = "image/png";
        selected.crsIdentifier = "CRS:84";
        const auto layer = fixture.core->state->CreateLayerSource(selected);
        REQUIRE(layer.IsSuccess());
        const auto frame = fixture.Frame(fixture.Scene(*layer.GetValue()));
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        CHECK(static_cast<const std::uint8_t*>(pixels.GetValue()->data)[0] == 63);
        IdentifySpec hit;
        hit.frame = frame;
        hit.instanceId = (*layer.GetValue())->GetInstanceId();
        const auto clicked = fixture.core->session->Identify(hit);
        REQUIRE(clicked.IsSuccess());
        const auto identified = fixture.Await(*clicked.GetValue()).GetIdentify();
        REQUIRE(identified.IsSuccess());
        REQUIRE((*identified.GetValue())->layers.front().records.size() == 1);
        CHECK((*identified.GetValue())->layers.front().records.front().id == "basic");
        CHECK(fixture.server.RequestCount(observed + "/challenge") == 3);
        CHECK(fixture.server.RequestCount(observed + "/authenticated") == 3);
        CHECK(fixture.server.RequestCount(observed + "/wrong-credential") == 0);
    }
}
TEST_CASE("QueryKeyIsEncodedOnceAndAbsentFromCatalogAndAddresses")
{
    SceneFixture fixture;
    auto spec = Access(fixture, "/auth/query", ResourceAuthMethod::ApiKeyQuery);
    spec.queryName = "tk";
    const auto grant = fixture.core->state->CreateConnectionAuthentication(spec, "map +/=中&夏");
    REQUIRE(grant.IsSuccess());
    auto connection = Connection(fixture, "/auth/query", *grant.GetValue());
    const auto discovered = Discover(fixture, connection).GetWmsSource();
    REQUIRE(discovered.IsSuccess());
    CHECK((*discovered.GetValue())->GetConnectionSpec().url == connection.url);
    CHECK((*discovered.GetValue())->GetMapUrl().find("tk=") == std::string::npos);
    WmsLayerSelection layerSpec;
    layerSpec.source = *discovered.GetValue();
    layerSpec.layerId = 2;
    layerSpec.format = "image/png";
    layerSpec.crsIdentifier = "CRS:84";
    const auto layer = fixture.core->state->CreateLayerSource(layerSpec);
    REQUIRE(layer.IsSuccess());
    const auto frame = fixture.Frame(fixture.Scene(*layer.GetValue()));
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    REQUIRE(pixels.IsSuccess());
    CHECK(static_cast<const std::uint8_t*>(pixels.GetValue()->data)[2] == 200);
    IdentifySpec query;
    query.frame = frame;
    query.instanceId = (*layer.GetValue())->GetInstanceId();
    const auto submitted = fixture.core->session->Identify(query);
    REQUIRE(submitted.IsSuccess());
    const auto hit = fixture.Await(*submitted.GetValue()).GetIdentify();
    REQUIRE(hit.IsSuccess());
    REQUIRE((*hit.GetValue())->layers.front().records.size() == 1);
    CHECK((*hit.GetValue())->layers.front().records.front().id == "query");
    connection.url += "?t%6B=already-supplied";
    const auto duplicate = Discover(fixture, connection);
    CHECK(duplicate.GetCompletionStatus().GetCode() == StatusCode::CredentialTargetRejected);
    CHECK(fixture.server.RequestCount("/auth/query/capabilities") == 1);
    auto embeddedSpec = Access(fixture, "/auth/query-embedded", ResourceAuthMethod::ApiKeyQuery);
    embeddedSpec.queryName = "tk";
    const auto embeddedIdentity = fixture.core->state->CreateConnectionAuthentication(embeddedSpec, "map +/=中&夏");
    REQUIRE(embeddedIdentity.IsSuccess());
    const auto embedded = Discover(fixture, Connection(fixture, "/auth/query-embedded", *embeddedIdentity.GetValue()));
    CHECK(embedded.GetCompletionStatus().GetCode() == StatusCode::CredentialTargetRejected);
    CHECK_FALSE(embedded.GetWmsSource().IsSuccess());
    spec.queryName = "REQUEST";
    CHECK_FALSE(fixture.core->state->CreateConnectionAuthentication(spec, "not-a-key").IsSuccess());
}
TEST_CASE("ArcGisIssuedAndFederatedTokensReadActualMapAndNeverReplayPosts")
{
    SceneFixture fixture;
    const auto service = fixture.server.Url("valid", "/arcgis/rest/services/City/MapServer");
    const auto serverRoot = fixture.server.Url("valid", "/arcgis");
    ArcGisTokenRequest request;
    request.issuerUrl = fixture.server.Url("valid", "/token-fixture/server/generateToken");
    request.resourceRoot = serverRoot;
    request.expirationMinutes = 37;
    request.placement = ArcGisTokenPlacement::EsriAuthorization;
    request.binding = ArcGisClientBinding::Referer;
    request.bindingValue = "https://app.example.invalid/map";
    for (const auto role : {ServiceRequestRole::Catalog, ServiceRequestRole::Map, ServiceRequestRole::Identify})
    {
        request.scopes.push_back({service, role, true, false});
    }
    const auto obtain = [&](const ArcGisTokenRequest& target)
    {
        const auto task = fixture.core->session->AcquireArcGisToken(target, "测试员", "sample +/&=");
        REQUIRE(task.IsSuccess());
        return fixture.Await(*task.GetValue());
    };
    const auto directResult = obtain(request);
    INFO(directResult.GetCompletionStatus().GetDiagnostic());
    REQUIRE(directResult.GetCompletionStatus().IsSuccess());
    const auto direct = *directResult.GetAuthentication().GetValue();
    REQUIRE(direct->GetArcGisTokenInfo());
    CHECK(direct->GetArcGisTokenInfo()->kind == ArcGisTokenKind::Server);
    CHECK(direct->GetArcGisTokenInfo()->httpsOnly);
    CHECK_FALSE(direct->IsExpired());
    auto portalRequest = request;
    portalRequest.kind = ArcGisTokenKind::Portal;
    portalRequest.issuerUrl = fixture.server.Url("valid", "/token-fixture/portal/generateToken");
    portalRequest.resourceRoot = fixture.server.Url("valid", "/portal");
    portalRequest.scopes.clear();
    portalRequest.binding = ArcGisClientBinding::RequestIp;
    portalRequest.bindingValue.clear();
    const auto portalResult = obtain(portalRequest);
    REQUIRE(portalResult.GetAuthentication().IsSuccess());
    const auto portal = *portalResult.GetAuthentication().GetValue();
    ArcGisFederationRequest exchange;
    exchange.portalIssuerUrl = portalRequest.issuerUrl;
    exchange.serverUrl = serverRoot;
    exchange.scopes = request.scopes;
    exchange.placement = ArcGisTokenPlacement::Query;
    CHECK_FALSE(fixture.core->session->ExchangeArcGisToken(exchange, direct).IsSuccess());
    const auto task = fixture.core->session->ExchangeArcGisToken(exchange, portal);
    REQUIRE(task.IsSuccess());
    const auto exchangedResult = fixture.Await(*task.GetValue());
    INFO(exchangedResult.GetCompletionStatus().GetDiagnostic());
    REQUIRE(exchangedResult.GetAuthentication().IsSuccess());
    const auto exchanged = *exchangedResult.GetAuthentication().GetValue();
    CHECK(exchanged->GetArcGisTokenInfo()->kind == ArcGisTokenKind::FederatedServer);
    CHECK(exchanged->GetArcGisTokenInfo()->resourceRoot == serverRoot);
    for (const auto& identity : {direct, exchanged})
    {
        const auto discovery = fixture.core->session->DiscoverArcGis({service, false, identity});
        REQUIRE(discovery.IsSuccess());
        const auto catalog = fixture.Await(*discovery.GetValue()).GetArcGisSource();
        REQUIRE(catalog.IsSuccess());
        ArcGisLayerSelection selected;
        selected.source = *catalog.GetValue();
        selected.layerIds = {19};
        const auto layer = fixture.core->state->CreateLayerSource(selected);
        REQUIRE(layer.IsSuccess());
        auto scene = fixture.Scene(*layer.GetValue());
        scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
        scene.layers[0].samplingPolicy = SamplingPolicy::NearestNeighbor;
        const auto frame = fixture.Frame(scene);
        REQUIRE(frame->GetMetadata().completeness == FrameCompleteness::Complete);
        const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        CHECK(static_cast<const std::uint8_t*>(pixels.GetValue()->data)[1] == 70);
        IdentifySpec hit;
        hit.frame = frame;
        hit.instanceId = (*layer.GetValue())->GetInstanceId();
        hit.column = 6;
        hit.row = 4;
        const auto submitted = fixture.core->session->Identify(hit);
        REQUIRE(submitted.IsSuccess());
        REQUIRE(fixture.Await(*submitted.GetValue()).GetCompletionStatus().IsSuccess());
    }
    CHECK(fixture.server.RequestCount("/token-observed/issue") == 2);
    CHECK(fixture.server.RequestCount("/token-observed/exchange") == 1);
    CHECK(fixture.server.RequestCount("/token-observed/anonymous-image") == 2);
    CHECK(fixture.server.RequestCount("/token-observed/incorrect-image-identity") == 0);
    exchange.portalIssuerUrl = request.issuerUrl;
    CHECK_FALSE(fixture.core->session->ExchangeArcGisToken(exchange, portal).IsSuccess());
    for (const std::string name : {"redirect", "unavailable", "expired"})
    {
        request.issuerUrl = fixture.server.Url("valid", "/token-fixture/" + name + "/generateToken");
        const auto result = obtain(request);
        CHECK_FALSE(result.GetAuthentication().IsSuccess());
        CHECK(result.GetCompletionStatus().GetCode() == (name == "redirect" ? StatusCode::RedirectRejected : name == "expired" ? StatusCode::CredentialExpired : StatusCode::HttpError));
        CHECK(fixture.server.RequestCount("/token-fixture/" + name + "/generateToken") == 1);
    }
    CHECK(fixture.server.RequestCount("/token-fixture/outside/generateToken") == 0);
    portal->Revoke();
    CHECK(exchanged->IsRevoked());
    CHECK_FALSE(direct->IsRevoked());
    const auto refresh = fixture.core->session->Refresh();
    REQUIRE(refresh.IsSuccess());
    CHECK(fixture.Await(*refresh.GetValue()).GetCompletionStatus().GetCode() == StatusCode::CredentialRevoked);
}
TEST_CASE("ScopedServiceCredentialsRejectRedirectAndLateRevokedCatalog")
{
    SceneFixture fixture;
    auto spec = Access(fixture, "/auth/redirect", ResourceAuthMethod::Bearer);
    const auto allowed = fixture.core->state->CreateConnectionAuthentication(spec, "fixture.blue");
    REQUIRE(allowed.IsSuccess());
    const auto denied = Discover(fixture, Connection(fixture, "/auth/redirect", *allowed.GetValue()));
    CHECK(denied.GetCompletionStatus().GetCode() == StatusCode::CredentialTargetRejected);
    CHECK(fixture.server.RequestCount("/auth/redirect/capabilities") == 1);
    CHECK(fixture.server.RequestCount("/auth/outside/capabilities") == 0);
    const auto slow = fixture.core->state->CreateConnectionAuthentication(Access(fixture, "/auth/slow", ResourceAuthMethod::Bearer), "fixture.blue");
    REQUIRE(slow.IsSuccess());
    const auto pending = fixture.core->session->DiscoverWms(Connection(fixture, "/auth/slow", *slow.GetValue()));
    REQUIRE(pending.IsSuccess());
    REQUIRE(WaitFor([&] { return fixture.server.RequestCount("/auth/slow/capabilities") == 1; }));
    (*slow.GetValue())->Revoke();
    const auto late = fixture.Await(*pending.GetValue());
    CHECK(late.GetCompletionStatus().GetCode() == StatusCode::CredentialRevoked);
    CHECK_FALSE(late.GetWmsSource().IsSuccess());
    spec.method = ResourceAuthMethod::ApiKeyHeader;
    for (const std::string invalid : {"Host", "Cookie", "Proxy-Authorization", "X-Api-Key\r\nOther"})
    {
        spec.headerName = invalid;
        CHECK_FALSE(fixture.core->state->CreateConnectionAuthentication(spec, "fixture.red").IsSuccess());
    }
    spec = Access(fixture, "/auth/service", ResourceAuthMethod::Bearer);
    spec.scopes.front().url = fixture.server.Url("http", "/auth/service");
    CHECK_FALSE(fixture.core->state->CreateConnectionAuthentication(spec, "fixture.blue").IsSuccess());
    spec.scopes.front().allowHttpCredentials = true;
    CHECK(fixture.core->state->CreateConnectionAuthentication(spec, "fixture.blue").IsSuccess());
    CHECK_FALSE(fixture.core->state->CreateConnectionAuthentication(spec, "bad\r\n").IsSuccess());
}
