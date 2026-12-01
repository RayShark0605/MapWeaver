#include <mapweaver/Result.h>
#include <mapweaver/Runtime.h>
#include <mapweaver/NotificationTicket.h>
#include <mapweaver/CrsSnapshot.h>
#include <mapweaver/FrameSnapshot.h>
#include <mapweaver/CrsCatalog.h>
#include <mapweaver/CrsMetadataSnapshot.h>
#include <mapweaver/ViewBoundsSnapshot.h>
#include <mapweaver/CoordinateOperationDescription.h>
#include <algorithm>
#include <cmath>

#include <chrono>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG == 201402L, "The consumer must actually compile as C++14.");
#else
static_assert(__cplusplus == 201402L, "The consumer must actually compile as C++14.");
#endif

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted)
{
    if (!submitted.IsSuccess())
    {
        return {};
    }
    const auto task = *submitted.GetValue();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!task->GetOutcome().IsSuccess())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return {};
        }
        std::this_thread::yield();
    }
    return *task->GetOutcome().GetValue();
}
int RunReprojectionConsumer(const std::string& resourceDirectory)
{
    if (mapweaver::RuntimeOptions().coordinateOperationPolicy != mapweaver::CoordinateOperationPolicy::Strict)
    {
        return 70;
    }
    for (const auto policy : {mapweaver::CoordinateOperationPolicy::Strict, mapweaver::CoordinateOperationPolicy::BestAvailable})
    {
        mapweaver::RuntimeOptions options;
        options.resourceLocations.resourceDirectory = resourceDirectory;
        options.coordinateOperationPolicy = policy;
        const auto created = mapweaver::Runtime::Create(options);
        if (!created.IsSuccess())
        {
            return 71;
        }
        const auto runtime = *created.GetValue();
        const auto opened = runtime->CreateMapSession();
        if (!opened.IsSuccess())
        {
            return 72;
        }
        const auto session = *opened.GetValue();
        const auto source = AwaitPublicTask(session->ResolveCrs({mapweaver::CrsDialect::Authority, "EPSG:4490"})).GetCrs();
        const auto target = AwaitPublicTask(session->ResolveCrs({mapweaver::CrsDialect::Authority, "EPSG:4326"})).GetCrs();
        if (!source.IsSuccess() || !target.IsSuccess())
        {
            return 73;
        }
        mapweaver::ViewBoundsSpec spec;
        spec.sourceView.crs = *source.GetValue();
        spec.sourceView.displayMapping = *spec.sourceView.crs->GetDefaultDisplayMapping().GetValue();
        spec.sourceView.grid.numColumns = 3;
        spec.sourceView.grid.numRows = 2;
        spec.sourceView.grid.transform = {{106.875, 3.75, 0.0, 28.125, 0.0, -4.21875}};
        spec.targetCrs = *target.GetValue();
        spec.targetDisplayMapping = *spec.targetCrs->GetDefaultDisplayMapping().GetValue();
        const auto outcome = AwaitPublicTask(session->ResolveViewBounds(spec));
        if (policy == mapweaver::CoordinateOperationPolicy::Strict && outcome.GetCompletionStatus().GetCode() != mapweaver::StatusCode::UnprovenCrsRelation)
        {
            return 74;
        }
        const auto bounds = outcome.GetViewBounds();
        if (policy == mapweaver::CoordinateOperationPolicy::BestAvailable && (!outcome.GetCompletionStatus().IsSuccess() || !bounds.IsSuccess()))
        {
            return 75;
        }
        const auto closed = runtime->Close();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!closed->GetState().IsQuiescent() && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!closed->GetState().IsQuiescent())
        {
            return 76;
        }
        if (bounds.IsSuccess())
        {
            const auto& operation = (*bounds.GetValue())->GetOperation();
            if (!operation.isBallpark || !operation.usedFallback || operation.hasAccuracy || operation.sourceCrs != *source.GetValue() || operation.targetCrs != *target.GetValue() || operation.identity.empty())
            {
                return 77;
            }
        }
    }
    return 0;
}
int RunXyzConsumer(const std::string& resourceDirectory, const std::string& url, bool jpeg = false);
int RunRegionalXyzConsumer(const std::string& resourceDirectory, const std::string& url, double serviceRatio);
int RunArcGisTimeConsumer(const std::string& directory, const std::string& base);
int RunServiceDpiConsumer(const std::string& directory, const std::string& base);
int RunArcGisQualityConsumer(const std::string& directory, const std::string& base);
int RunWebpConsumer(const std::string& directory, const std::string& base);
int RunApngConsumer(const std::string& directory, const std::string& base);
int RunGifBmpConsumer(const std::string& directory, const std::string& base);
int RunIccConsumer(const std::string& directory, const std::string& base);
int RunJpegIccConsumer(const std::string& directory, const std::string& base);
int RunGtiffConsumer(const std::string& directory, const std::string& base);
int RunWmsFormatConsumer(const std::string& directory, const std::string& origin);
int RunPngSdrConsumer(const std::string& directory, const std::string& origin);
int RunWmtsDimensionConsumer(const std::string& directory, const std::string& origin);
int RunMixedServicesConsumer(const std::string& directory, const std::string& origin);
int RunWmtsTemplateConsumer(const std::string& directory, const std::string& origin);
int RunSignedImageConsumer(const std::string& directory, const std::string& origin, const std::string& httpOrigin, const std::string& cdnOrigin);
int RunOAuthConsumer(const std::string& directory, const std::string& base, const std::string& failure);
int RunOAuthRenewalConsumer(const std::string& directory, const std::string& base, const std::string& scenario);
int RunWmtsConsumer(const std::string& resourceDirectory, const std::string& url);
int RunArcGisConsumer(const std::string& resourceDirectory, const std::string& url);
int RunArcGisTokenConsumer(const std::string& resourceDirectory, const std::string& origin);
int RunSceneConsumer(const std::string& resourceDirectory, const std::string& url, const std::string& mode = "scene")
{
    const bool useDimensions = mode == "dimensions";
    const bool basic = mode == "basic", queryKey = mode == "query-key";
    const bool useAuth = mode == "auth" || basic || queryKey;
    mapweaver::RuntimeOptions options;
    options.resourceLocations.resourceDirectory = resourceDirectory;
    const auto created = mapweaver::Runtime::Create(options);
    if (!created.IsSuccess())
    {
        return 22;
    }
    const auto runtime = *created.GetValue();
    const auto session = *runtime->CreateMapSession().GetValue();
    const auto await = [](const std::shared_ptr<mapweaver::TaskHandle>& task)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!task->GetOutcome().IsSuccess() && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return task->GetOutcome();
    };
    mapweaver::WmsConnectionSpec connection;
    connection.url = url;
    if (useAuth)
    {
        mapweaver::ConnectionAuthSpec identity;
        const auto base = url.substr(0, url.rfind('/'));
        for (const auto role : {mapweaver::ServiceRequestRole::Catalog, mapweaver::ServiceRequestRole::Map, mapweaver::ServiceRequestRole::Identify})
        {
            identity.scopes.push_back({base, role, true, false});
        }
        identity.method = basic ? mapweaver::ResourceAuthMethod::Basic : queryKey ? mapweaver::ResourceAuthMethod::ApiKeyQuery : mapweaver::ResourceAuthMethod::Bearer;
        identity.basicRealm = basic ? "maps, east" : "";
        identity.basicDefaultCharset = basic ? mapweaver::BasicDefaultCharset::Latin1 : mapweaver::BasicDefaultCharset::Utf8;
        identity.queryName = queryKey ? "tk" : "";
        const auto grant = basic ? runtime->CreateBasicConnectionAuthentication(identity, "café", "été:7") : runtime->CreateConnectionAuthentication(identity, queryKey ? "map +/=中&夏" : "fixture.blue");
        if (!grant.IsSuccess())
        {
            return 32;
        }
        connection.authentication = *grant.GetValue();
    }
    const auto discovered = session->DiscoverWms(connection);
    if (!discovered.IsSuccess())
    {
        return 23;
    }
    const auto outcome = await(*discovered.GetValue());
    if (!outcome.IsSuccess() || !outcome.GetValue()->GetWmsSource().IsSuccess())
    {
        return 24;
    }
    mapweaver::WmsLayerSelection selection;
    selection.source = *outcome.GetValue()->GetWmsSource().GetValue();
    selection.layerId = 2;
    selection.format = "image/png";
    selection.crsIdentifier = "EPSG:4326";
    if (useDimensions)
    {
        if (runtime->CreateLayerSource(selection).IsSuccess())
        {
            return 31;
        }
        selection.dimensions = {{"time", "2026-01-02"}, {"Scenario", "Run + A"}};
    }
    const auto createdLayer = runtime->CreateLayerSource(selection);
    if (!createdLayer.IsSuccess())
    {
        return 25;
    }
    mapweaver::SceneSpec scene;
    scene.view.crs = (*createdLayer.GetValue())->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid.numColumns = 3;
    scene.view.grid.numRows = 2;
    scene.view.grid.transform = {{10.0, 20.0, 0.0, 50.0, 0.0, -15.0}};
    scene.layers.push_back({*createdLayer.GetValue(), true});
    scene.outputs.rgbaFloat32 = true;
    scene.outputs.whiteBackground = true;
    std::shared_ptr<const mapweaver::FrameSnapshot> retained;
    std::shared_ptr<const mapweaver::IdentifySnapshot> retainedInfo;
    for (unsigned index = 0; index < 2; index++)
    {
        const auto submitted = index == 0 ? session->ApplyScene(scene) : session->Refresh();
        if (!submitted.IsSuccess())
        {
            return 26;
        }
        const auto rendered = await(*submitted.GetValue());
        if (!rendered.IsSuccess() || !rendered.GetValue()->GetFrame().IsSuccess())
        {
            return 27;
        }
        const auto frame = *rendered.GetValue()->GetFrame().GetValue();
        const auto rgba = frame->GetPixels(mapweaver::PixelFormat::Rgba8Srgb);
        const auto linear = frame->GetPixels(mapweaver::PixelFormat::RgbaFloat32LinearPremultiplied);
        const auto white = frame->GetWhiteBackgroundPixels();
        if (!rgba.IsSuccess() || !linear.IsSuccess() || !white.IsSuccess())
        {
            return 28;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(rgba.GetValue()->data);
        const auto* floats = static_cast<const float*>(linear.GetValue()->data);
        const auto* background = static_cast<const std::uint8_t*>(white.GetValue()->data);
        const bool correctPixel = basic ? bytes[0] == 63 && bytes[1] == 94 && bytes[2] == 125 && bytes[3] == 255 : queryKey ? bytes[0] == 70 && bytes[1] == 100 && bytes[2] == 200 && bytes[3] == 255 : useAuth ? bytes[0] == 36 && bytes[1] == 120 && bytes[2] == 170 && bytes[3] == 255 : useDimensions ? bytes[0] == 80 && bytes[1] == 100 && bytes[2] == 210 && bytes[3] == 255 : bytes[0] == 255 && bytes[3] == 128 && std::abs(floats[0] - 128.0 / 255.0) < 1e-6 && background[1] == 187 && background[3] == 255;
        if (!correctPixel || frame->GetMetadata().generation != index + 1 || rgba.GetValue()->numBytes != 24)
        {
            return 29;
        }
        if (index == 0)
        {
            retained = frame;
            mapweaver::IdentifySpec identify;
            identify.frame = frame;
            identify.instanceId = (*createdLayer.GetValue())->GetInstanceId();
            identify.column = 2;
            identify.row = 1;
            const auto info = session->Identify(identify);
            if (!info.IsSuccess()) { return 45; }
            const auto terminal = await(*info.GetValue());
            if (!terminal.IsSuccess() || !terminal.GetValue()->GetCompletionStatus().IsSuccess() || !terminal.GetValue()->GetIdentify().IsSuccess()) { return 46; }
            retainedInfo = *terminal.GetValue()->GetIdentify().GetValue();
        }
    }
    if (useAuth)
    {
        connection.authentication->Revoke();
        const auto rejected = AwaitPublicTask(session->Refresh());
        if (rejected.GetCompletionStatus().GetCode() != mapweaver::StatusCode::CredentialRevoked || rejected.GetFrame().IsSuccess())
        {
            return 33;
        }
    }
    const auto close = runtime->Close();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!close->GetState().IsQuiescent() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return close->GetState().IsQuiescent() && retainedInfo && retainedInfo->layers.size() == 1 && retainedInfo->layers[0].records.size() == 1 && retainedInfo->layers[0].records[0].id == (basic ? "basic" : queryKey ? "query" : useAuth ? "blue" : "2:1") && retained->GetMetadata().generation == 1 && static_cast<const std::uint8_t*>(retained->GetPixels(mapweaver::PixelFormat::Rgba8Srgb).GetValue()->data)[3] == (useDimensions || useAuth ? 255 : 128) ? 0 : 30;
}

int RunConsumer(const std::string& resourceDirectory, const std::string& wmsUrl = std::string())
{
    const auto success = mapweaver::Result<int>::Success(7);
    const auto failure = mapweaver::Result<int>::Failure(mapweaver::Status::Error(mapweaver::StatusCode::InvalidArgument, mapweaver::OperationStage::Validation, "invalid input"));
    if (!success.IsSuccess() || success.GetValue() == nullptr || *success.GetValue() != 7)
    {
        return 1;
    }
    if (failure.IsSuccess() || failure.GetValue() != nullptr || failure.GetStatus().IsSuccess())
    {
        return 2;
    }
    mapweaver::RuntimeOptions options;
    options.resourceLocations.resourceDirectory = resourceDirectory;
    const auto created = mapweaver::Runtime::Create(options);
    if (!created.IsSuccess())
    {
        return 3;
    }
    const auto runtime = *created.GetValue();
    const auto session = runtime->CreateMapSession();
    if (!session.IsSuccess() || (*session.GetValue())->Refresh().GetStatus().GetCode() != mapweaver::StatusCode::NoScene)
    {
        return 4;
    }
    const auto submitted = (*session.GetValue())->ResolveCrs({mapweaver::CrsDialect::Authority, "EPSG:32650"});
    if (!submitted.IsSuccess())
    {
        return 8;
    }
    const auto task = *submitted.GetValue();
    const auto resolveDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!task->GetOutcome().IsSuccess())
    {
        if (std::chrono::steady_clock::now() >= resolveDeadline)
        {
            return 9;
        }
        std::this_thread::yield();
    }
    const auto resolved = task->GetOutcome().GetValue()->GetCrs();
    if (!resolved.IsSuccess() || (*resolved.GetValue())->GetKind() != mapweaver::CrsKind::Projected || (*resolved.GetValue())->GetAxes()[0].direction != "east")
    {
        return 10;
    }
    const auto mapSession = *session.GetValue();
    const auto catalog = AwaitPublicTask(mapSession->ListCrs({})).GetCrsCatalog();
    const auto metadata = AwaitPublicTask(mapSession->InspectCrs({mapweaver::CrsDialect::Authority, "EPSG:3857"})).GetCrsMetadata();
    const auto geographic = AwaitPublicTask(mapSession->ResolveCrs({mapweaver::CrsDialect::Authority, "EPSG:4326"})).GetCrs();
    if (!catalog.IsSuccess() || !metadata.IsSuccess() || !geographic.IsSuccess() || (*catalog.GetValue())->GetEntries().size() < 1000 || !(*metadata.GetValue())->GetResolvedCrs().IsSuccess())
    {
        return 60;
    }
    mapweaver::ViewBoundsSpec viewBounds;
    viewBounds.sourceView.crs = *geographic.GetValue();
    viewBounds.sourceView.displayMapping = *(*geographic.GetValue())->GetDefaultDisplayMapping().GetValue();
    viewBounds.sourceView.grid.numColumns = 10;
    viewBounds.sourceView.grid.numRows = 10;
    viewBounds.sourceView.grid.transform = {{10, 0.1, 0, 50, 0, -0.1}};
    viewBounds.targetCrs = *(*metadata.GetValue())->GetResolvedCrs().GetValue();
    viewBounds.targetDisplayMapping = *viewBounds.targetCrs->GetDefaultDisplayMapping().GetValue();
    const auto transformed = AwaitPublicTask(mapSession->ResolveViewBounds(viewBounds)).GetViewBounds();
    if (!transformed.IsSuccess() || std::abs((*transformed.GetValue())->GetExtent()[0] - 1113194.9079327357) > 0.001 || mapSession->GetState().generation != 0)
    {
        return 61;
    }
    std::shared_ptr<const mapweaver::LayerSource> retainedLayer;
    if (!wmsUrl.empty())
    {
        mapweaver::WmsConnectionSpec connection;
        connection.url = wmsUrl;
        const auto accepted = (*session.GetValue())->DiscoverWms(connection);
        if (!accepted.IsSuccess())
        {
            return 13;
        }
        const auto discovery = *accepted.GetValue();
        const auto discoveryDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!discovery->GetOutcome().IsSuccess())
        {
            if (std::chrono::steady_clock::now() >= discoveryDeadline)
            {
                return 14;
            }
            std::this_thread::yield();
        }
        const auto source = discovery->GetOutcome().GetValue()->GetWmsSource();
        if (!source.IsSuccess() || (*source.GetValue())->GetVersion() != mapweaver::WmsVersion::V130 || (*source.GetValue())->GetFormats().size() != 2)
        {
            return 15;
        }
        if ((*source.GetValue())->GetDiagnostics().size() != 4 || (*source.GetValue())->GetLayers()[1].GetCrsIdentifiers().size() != 4 || (*source.GetValue())->GetLayers()[1].title != "parent")
        {
            return 18;
        }
        if ((*source.GetValue())->GetMapUrl().compare(0, 7, "http://") != 0 || (*source.GetValue())->GetConnectionSpec().allowHttp)
        {
            return 21;
        }
        mapweaver::WmsLayerSelection selection;
        selection.source = *source.GetValue();
        selection.layerId = 2;
        selection.format = "image/png";
        selection.crsIdentifier = "EPSG:4326";
        const auto layer = runtime->CreateLayerSource(selection);
        if (!layer.IsSuccess() || (*session.GetValue())->GetState().generation != 0)
        {
            return 16;
        }
        retainedLayer = *layer.GetValue();
        selection.layerId = 3;
        if (runtime->CreateLayerSource(selection).GetStatus().GetCode() != mapweaver::StatusCode::InvalidCapabilities)
        {
            return 19;
        }
    }
    const auto close = runtime->Close();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!close->GetState().IsQuiescent())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return 5;
        }
        std::this_thread::yield();
    }
    if (!close->GetState().AreOwnedThreadsStopped())
    {
        return 6;
    }
    if ((*resolved.GetValue())->GetAxes()[1].direction != "north")
    {
        return 11;
    }
    if (retainedLayer && (retainedLayer->GetWmsSelection()->source->GetLayers()[1].name != "parent" || retainedLayer->GetCrs()->GetKind() != mapweaver::CrsKind::Geographic))
    {
        return 17;
    }
    if (retainedLayer && (retainedLayer->GetWmsSelection()->source->GetDiagnostics().size() != 4 || retainedLayer->GetWmsSelection()->source->GetLayers()[1].GetCrsIdentifiers().size() != 4))
    {
        return 20;
    }
    if ((*catalog.GetValue())->GetDatabaseHash() != (*metadata.GetValue())->GetDatabaseHash() || (*metadata.GetValue())->GetCanonicalWkt().empty() || (*transformed.GetValue())->GetPieces().empty())
    {
        return 62;
    }
    return 0;
}

#ifdef _WIN32
bool ReadArgument(const wchar_t* argument, std::string& value)
{
    const auto numBytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argument, -1, nullptr, 0, nullptr, nullptr);
    if (numBytes <= 0)
    {
        return false;
    }
    value.assign(static_cast<std::size_t>(numBytes), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argument, -1, &value[0], numBytes, nullptr, nullptr) != numBytes)
    {
        return false;
    }
    value.pop_back();
    return true;
}
int wmain(const int numArguments, wchar_t* arguments[])
{
    if (numArguments != 2 && numArguments != 3 && numArguments != 4 && numArguments != 6)
    {
        return 7;
    }
    std::string resourceDirectory;
    std::string url;
    if (!ReadArgument(arguments[1], resourceDirectory) || (numArguments >= 3 && !ReadArgument(arguments[2], url)))
    {
        return 12;
    }
    if (numArguments == 6)
    {
        std::string httpOrigin, cdnOrigin;
        return std::wstring(arguments[3]) == L"signed-image" && ReadArgument(arguments[4], httpOrigin) && ReadArgument(arguments[5], cdnOrigin) ? RunSignedImageConsumer(resourceDirectory, url, httpOrigin, cdnOrigin) : 12;
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"wmts")
    {
        return RunWmtsConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"arcgis")
    {
        return RunArcGisConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"arcgis-quality")
    {
        return RunArcGisQualityConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"webp")
    {
        return RunWebpConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"apng")
    {
        return RunApngConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"gif-bmp")
    {
        return RunGifBmpConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"icc")
    {
        return RunIccConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"jpeg-icc")
    {
        return RunJpegIccConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"gtiff")
    {
        return RunGtiffConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"wms-format")
    {
        return RunWmsFormatConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"png-sdr")
    {
        return RunPngSdrConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"wmts-dimensions")
    {
        return RunWmtsDimensionConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"mixed-crs")
    {
        return RunMixedServicesConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"wmts-templates")
    {
        return RunWmtsTemplateConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"service-dpi")
    {
        return RunServiceDpiConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"arcgis-time")
    {
        return RunArcGisTimeConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]).find(L"oauth-renew-") == 0)
    {
        std::string mode;
        return ReadArgument(arguments[3], mode) ? RunOAuthRenewalConsumer(resourceDirectory, url, mode.substr(12)) : 12;
    }
    if (numArguments == 4 && (std::wstring(arguments[3]) == L"oauth" || std::wstring(arguments[3]) == L"oauth-refused" || std::wstring(arguments[3]) == L"oauth-redirect"))
    {
        return RunOAuthConsumer(resourceDirectory, url, std::wstring(arguments[3]) == L"oauth" ? "" : std::wstring(arguments[3]) == L"oauth-refused" ? "refused" : "redirect");
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"arcgis-token")
    {
        return RunArcGisTokenConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"xyz")
    {
        return RunXyzConsumer(resourceDirectory, url);
    }
    if (numArguments == 4 && (std::wstring(arguments[3]) == L"xyz-regional" || std::wstring(arguments[3]) == L"xyz-fractional"))
    {
        return RunRegionalXyzConsumer(resourceDirectory, url, std::wstring(arguments[3]) == L"xyz-fractional" ? 1.5 : 2.0);
    }
    if (numArguments == 4 && std::wstring(arguments[3]) == L"jpeg")
    {
        return RunXyzConsumer(resourceDirectory, url, true);
    }
    if (numArguments == 4)
    {
        std::string action;
        return ReadArgument(arguments[3], action) ? RunSceneConsumer(resourceDirectory, url, action) : 12;
    }
    return url == "--best-available" ? RunReprojectionConsumer(resourceDirectory) : RunConsumer(resourceDirectory, url);
}
#else
int main(const int numArguments, char* arguments[])
{
    if (numArguments == 6)
    {
        return std::string(arguments[3]) == "signed-image" ? RunSignedImageConsumer(arguments[1], arguments[2], arguments[4], arguments[5]) : 12;
    }
    if (numArguments == 4 && std::string(arguments[3]) == "wmts")
    {
        return RunWmtsConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "arcgis")
    {
        return RunArcGisConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "arcgis-quality")
    {
        return RunArcGisQualityConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "webp")
    {
        return RunWebpConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "apng")
    {
        return RunApngConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "gif-bmp")
    {
        return RunGifBmpConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "icc")
    {
        return RunIccConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "jpeg-icc")
    {
        return RunJpegIccConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "gtiff")
    {
        return RunGtiffConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "wms-format")
    {
        return RunWmsFormatConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "png-sdr")
    {
        return RunPngSdrConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "wmts-dimensions")
    {
        return RunWmtsDimensionConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "mixed-crs")
    {
        return RunMixedServicesConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "wmts-templates")
    {
        return RunWmtsTemplateConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "service-dpi")
    {
        return RunServiceDpiConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "arcgis-time")
    {
        return RunArcGisTimeConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]).find("oauth-renew-") == 0)
    {
        return RunOAuthRenewalConsumer(arguments[1], arguments[2], std::string(arguments[3]).substr(12));
    }
    if (numArguments == 4 && (std::string(arguments[3]) == "oauth" || std::string(arguments[3]) == "oauth-refused" || std::string(arguments[3]) == "oauth-redirect"))
    {
        const std::string mode = arguments[3];
        return RunOAuthConsumer(arguments[1], arguments[2], mode == "oauth" ? "" : mode.substr(6));
    }
    if (numArguments == 4 && std::string(arguments[3]) == "arcgis-token")
    {
        return RunArcGisTokenConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "xyz")
    {
        return RunXyzConsumer(arguments[1], arguments[2]);
    }
    if (numArguments == 4 && (std::string(arguments[3]) == "xyz-regional" || std::string(arguments[3]) == "xyz-fractional"))
    {
        return RunRegionalXyzConsumer(arguments[1], arguments[2], std::string(arguments[3]) == "xyz-fractional" ? 1.5 : 2.0);
    }
    if (numArguments == 4 && std::string(arguments[3]) == "jpeg")
    {
        return RunXyzConsumer(arguments[1], arguments[2], true);
    }
    return numArguments == 2 ? RunConsumer(arguments[1]) : numArguments == 3 && std::string(arguments[2]) == "--best-available" ? RunReprojectionConsumer(arguments[1]) : numArguments == 3 ? RunConsumer(arguments[1], arguments[2]) : numArguments == 4 ? RunSceneConsumer(arguments[1], arguments[2], arguments[3]) : 7;
}
#endif
