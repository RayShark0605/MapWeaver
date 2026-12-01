#include <mapweaver/Runtime.h>
#include <algorithm>
#include <array>
#include <iostream>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

namespace
{
using namespace mapweaver;
using Color = std::array<unsigned char, 4>;
using Frame = std::shared_ptr<const FrameSnapshot>;
const Color first{{34, 113, 167, 255}}, second{{181, 64, 100, 255}}, other{{63, 157, 93, 255}};
const std::string route = "/signed-image-fixture";

bool HasPixels(const Frame& frame, const Color& expected)
{
    if (!frame || frame->GetMetadata().completeness != FrameCompleteness::Complete || frame->GetMetadata().layers.size() != 1)
    {
        return false;
    }
    const auto& layer = frame->GetMetadata().layers.front();
    if (!layer.acquired || !layer.status.IsSuccess() || layer.encodedWidth != 8 || layer.encodedHeight != 6 || !layer.processing || layer.processing->requests.size() != 1 || !layer.processing->requests.front().status.IsSuccess())
    {
        return false;
    }
    const auto pixels = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!pixels.IsSuccess() || pixels.GetValue()->width != 8 || pixels.GetValue()->height != 6)
    {
        return false;
    }
    for (std::size_t row = 0; row < 6; row++)
    {
        const auto* bytes = static_cast<const unsigned char*>(pixels.GetValue()->data) + row * pixels.GetValue()->rowStride;
        for (std::size_t column = 0; column < 8; column++)
        {
            if (!std::equal(expected.begin(), expected.end(), bytes + 4 * column))
            {
                return false;
            }
        }
    }
    return true;
}
bool CleanStatus(const Status& status)
{
    const auto& text = status.GetDiagnostic();
    return text.find("fixture") == std::string::npos && text.find("only-parent") == std::string::npos && text.find("Exact") == std::string::npos && text.find("sig=") == std::string::npos;
}
class SignedMaps
{
public:
    bool Open(const std::string& directory, const std::vector<std::string>& sites)
    {
        RuntimeOptions options;
        options.resourceLocations.resourceDirectory = directory;
        const auto created = Runtime::Create(options);
        if (!created.IsSuccess())
        {
            return false;
        }
        runtime = *created.GetValue();
        const auto opened = runtime->CreateMapSession();
        if (!opened.IsSuccess())
        {
            return false;
        }
        session = *opened.GetValue();
        ConnectionAuthSpec auth;
        auth.method = ResourceAuthMethod::ApiKeyQuery;
        auth.queryName = "tk";
        for (const auto& origin : sites)
        {
            for (const auto role : {ServiceRequestRole::Catalog, ServiceRequestRole::Map, ServiceRequestRole::ImageReference})
            {
                auth.scopes.push_back({origin + route, role, true, true});
            }
        }
        const auto createdIdentity = runtime->CreateConnectionAuthentication(auth, "only-parent");
        if (!createdIdentity.IsSuccess())
        {
            return false;
        }
        identity = *createdIdentity.GetValue();
        return true;
    }
    ~SignedMaps()
    {
        if (runtime)
        {
            runtime->Close();
        }
    }
    ArcGisConnectionSpec Spec(const std::string& address, const std::vector<std::string>& scopes, bool parent = true) const
    {
        ArcGisConnectionSpec spec;
        spec.url = address;
        spec.allowHttp = true;
        spec.signedImageTargetRoots = scopes;
        if (parent)
        {
            spec.authentication = identity;
        }
        return spec;
    }
    bool Run(const ArcGisConnectionSpec& spec, const StatusCode expect, const Color& color, bool refresh = false)
    {
        const auto catalog = AwaitPublicTask(session->DiscoverArcGis(spec)).GetArcGisSource();
        if (!catalog.IsSuccess())
        {
            return false;
        }
        const auto& returned = (*catalog.GetValue())->GetConnectionSpec();
        if (returned.url != spec.url || returned.signedImageTargetRoots != spec.signedImageTargetRoots || returned.signedImageConnectionOrigin != spec.signedImageConnectionOrigin)
        {
            return false;
        }
        ArcGisLayerSelection selected;
        selected.source = *catalog.GetValue();
        selected.mode = ArcGisRenderMode::DynamicExport;
        selected.format = "png32";
        const auto layer = runtime->CreateLayerSource(selected);
        if (!layer.IsSuccess())
        {
            return false;
        }
        SceneSpec scene;
        scene.view.crs = (*layer.GetValue())->GetCrs();
        scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {8, 6, {{0, 1, 0, 6, 0, -1}}};
        scene.layers.push_back({*layer.GetValue(), true, SamplingPolicy::NearestNeighbor});
        const auto outcome = AwaitPublicTask(session->ApplyScene(scene));
        const auto& status = outcome.GetCompletionStatus();
        const auto result = outcome.GetFrame();
        if (status.GetCode() != expect || !CleanStatus(status))
        {
            std::cerr << "Unexpected completion code: expected " << static_cast<int>(expect) << ", actual " << static_cast<int>(status.GetCode()) << std::endl;
            return false;
        }
        if (expect != StatusCode::Ok)
        {
            return !result.IsSuccess();
        }
        if (!result.IsSuccess() || !HasPixels(*result.GetValue(), color))
        {
            return false;
        }
        if (!refresh)
        {
            return true;
        }
        const auto refreshed = AwaitPublicTask(session->Refresh()).GetFrame();
        return refreshed.IsSuccess() && (*refreshed.GetValue())->GetMetadata().generation > (*result.GetValue())->GetMetadata().generation && HasPixels(*refreshed.GetValue(), second) && HasPixels(*result.GetValue(), first);
    }
    std::shared_ptr<Runtime> runtime;
    std::shared_ptr<MapSession> session;
    std::shared_ptr<ConnectionAuthentication> identity;
};
}
int RunSignedImageConsumer(const std::string& directory, const std::string& origin, const std::string& httpOrigin, const std::string& cdnOrigin)
{
    SignedMaps maps;
    if (!maps.Open(directory, {origin, httpOrigin, cdnOrigin}))
    {
        return 1;
    }
    const auto publicScope = cdnOrigin + route + "/allowed", httpScope = httpOrigin + route + "/allowed";
    const auto invalidUrl = origin + route + "/service/invalid/MapServer";
    for (const auto& invalid : {cdnOrigin + "/?sig=disposable", cdnOrigin + "/a/../b", cdnOrigin + "/a%2Fb", std::string("https://user@example.invalid/download")})
    {
        const auto submission = maps.session->DiscoverArcGis(maps.Spec(invalidUrl, {invalid}));
        if (submission.IsSuccess() || submission.GetStatus().GetCode() != StatusCode::InvalidArgument || !CleanStatus(submission.GetStatus()))
        {
            return 2;
        }
    }
    for (const auto& invalid : {origin + "/", origin + "/file", origin + "?sig=disposable"})
    {
        auto spec = maps.Spec(invalidUrl, {});
        spec.signedImageConnectionOrigin = invalid;
        const auto submission = maps.session->DiscoverArcGis(spec);
        if (submission.IsSuccess() || submission.GetStatus().GetCode() != StatusCode::InvalidArgument || !CleanStatus(submission.GetStatus()))
        {
            return 3;
        }
    }
    const auto caseSpec = [&](const std::string& name, bool imageServer, const std::vector<std::string>& permits, const std::string& endpoint, bool parent)
    {
        return maps.Spec(endpoint + route + "/service/" + name + (imageServer ? "/ImageServer" : "/MapServer"), permits, parent);
    };
    if (!maps.Run(caseSpec("same", false, {}, origin, true), StatusCode::Ok, first, true))
    {
        return 4;
    }
    const auto denied = StatusCode::CredentialTargetRejected;
    if (!maps.Run(caseSpec("cdn-deny", true, {}, origin, true), denied, other))
    {
        return 5;
    }
    if (!maps.Run(caseSpec("cdn", true, {publicScope}, origin, true), StatusCode::Ok, other))
    {
        return 6;
    }
    if (!maps.Run(caseSpec("http-deny", false, {publicScope}, origin, true), denied, other))
    {
        return 7;
    }
    if (!maps.Run(caseSpec("same-http", false, {}, httpOrigin, true), denied, other))
    {
        return 8;
    }
    if (!maps.Run(caseSpec("http", false, {httpScope}, origin, true), StatusCode::Ok, other))
    {
        return 9;
    }
    if (!maps.Run(caseSpec("neighbor", true, {publicScope}, origin, true), denied, other))
    {
        return 10;
    }
    if (!maps.Run(caseSpec("redirect", false, {publicScope}, origin, true), StatusCode::RedirectRejected, other))
    {
        return 11;
    }
    if (!maps.Run(caseSpec("expired", false, {}, origin, true), StatusCode::HttpError, other))
    {
        return 12;
    }
    if (!maps.Run(caseSpec("ordinary", false, {}, origin, false), StatusCode::Ok, other))
    {
        return 13;
    }
    const auto catalog = AwaitPublicTask(maps.session->DiscoverArcGis(maps.Spec(origin + route + "/directory-start", {}, false))).GetArcGisSource();
    if (!catalog.IsSuccess() || (*catalog.GetValue())->GetEntries().size() != 1)
    {
        return 14;
    }
    const auto& child = (*catalog.GetValue())->GetEntries().front().url;
    if (child.find(cdnOrigin + route + "/directory/rest/services/Atlas/MapServer") != 0)
    {
        return 15;
    }
    auto fromRoot = maps.Spec(child, {}, false);
    fromRoot.signedImageConnectionOrigin = origin;
    if (!maps.Run(fromRoot, denied, other))
    {
        return 16;
    }
    fromRoot.signedImageTargetRoots = {publicScope};
    if (!maps.Run(fromRoot, StatusCode::Ok, other))
    {
        return 17;
    }
    return 0;
}
