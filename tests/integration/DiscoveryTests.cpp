#include "../support/FixtureClient.h"
#include <mapweaver/Runtime.h>
#include <mapweaver/WmsSourceSnapshot.h>
#include <mapweaver/WmsLayerSelection.h>
#include <mapweaver/LayerSource.h>
#include <mapweaver/ArcGisSourceSnapshot.h>
#include <mapweaver/FrameSnapshot.h>
#include "../support/ManualNotificationContext.h"
#include "wms/GetMapRequest.h"
#include <algorithm>
#include <atomic>
#include <thread>

using namespace mapweaver;
using namespace mapweaver_test;

namespace
{
TaskOutcome Discover(const std::shared_ptr<MapSession>& session, const WmsConnectionSpec& connection)
{
    const auto admitted = session->DiscoverWms(connection);
    REQUIRE(admitted.IsSuccess());
    const auto task = *admitted.GetValue();
    REQUIRE(WaitFor([&]
                    {
                        return task->GetOutcome().IsSuccess();
                    }));
    return *task->GetOutcome().GetValue();
}
} // namespace

TEST_CASE("ArcGisUnusableCacheKeepsDynamicExport")
{
    FixtureClient fixture({}, false);
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("trusted").get<std::string>();
    RuntimeFixture core(options);
    const std::string route = "/arcgis/rest/services/City/MapServer";
    const auto await = [](const Result<std::shared_ptr<TaskHandle>>& admitted)
    {
        REQUIRE(admitted.IsSuccess());
        const auto task = *admitted.GetValue();
        REQUIRE(WaitFor([&] { return task->GetOutcome().IsSuccess(); }));
        return *task->GetOutcome().GetValue();
    };
    for (const std::string metadataCase : {"vertical-cache", "malformed-cache-reference", "independent-cache-reference"})
    {
        CAPTURE(metadataCase);
        const auto catalog = await(core.session->DiscoverArcGis({fixture.Url("valid", route + "?case=" + metadataCase), false})).GetArcGisSource();
        INFO(catalog.GetStatus().GetDiagnostic());
        REQUIRE(catalog.IsSuccess());
        const auto source = *catalog.GetValue();
        CHECK_FALSE(source->GetTileInfo().rendered);
        REQUIRE(source->CanExport());
        ArcGisLayerSelection selection;
        selection.source = source;
        selection.mode = ArcGisRenderMode::CachedTiles;
        CHECK(core.state->CreateLayerSource(selection).GetStatus().GetCode() == StatusCode::UnsupportedInput);
        selection.mode = ArcGisRenderMode::Automatic;
        const auto layer = core.state->CreateLayerSource(selection);
        REQUIRE(layer.IsSuccess());
        REQUIRE((*layer.GetValue())->GetArcGisSelection()->mode == ArcGisRenderMode::DynamicExport);
        SceneSpec scene;
        scene.view.crs = (*layer.GetValue())->GetCrs();
        scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid = {8, 6, {{10, 1, 0, 50, 0, -1}}};
        scene.layers = {{*layer.GetValue(), true, SamplingPolicy::NearestNeighbor}};
        const auto frame = await(core.session->ApplyScene(scene)).GetFrame();
        REQUIRE(frame.IsSuccess());
        REQUIRE((*frame.GetValue())->GetMetadata().completeness == FrameCompleteness::Complete);
        const auto pixels = (*frame.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
        REQUIRE(pixels.IsSuccess());
        const auto* first = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
        CHECK(first[0] == 20);
        CHECK(first[1] == 70);
        CHECK(first[3] == 255);
    }
    CHECK(fixture.RequestCount(route + "/export") == 3);
    CHECK(fixture.RequestCount(route + "/tile/7/0/0") == 0);
    const auto unusableService = await(core.session->DiscoverArcGis({fixture.Url("valid", route + "?case=vertical-service"), false}));
    CHECK(unusableService.GetCompletionStatus().GetCode() == StatusCode::UnsupportedInput);
}

TEST_CASE("RefreshDiscoveryKeepsLoadedSource")
{
    FixtureClient fixture({}, false);
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("trusted").get<std::string>();
    const auto created = Runtime::Create(options);
    REQUIRE(created.IsSuccess());
    const auto runtime = *created.GetValue();
    const auto session = *runtime->CreateMapSession().GetValue();
    WmsConnectionSpec connection;
    connection.url = fixture.Url("valid", "/wms/redirect");
    connection.preferredVersion = WmsVersion::V111;
    const auto first = Discover(session, connection);
    INFO(first.GetCompletionStatus().GetDiagnostic());
    REQUIRE(first.GetCompletionStatus().IsSuccess());
    const auto source = *first.GetWmsSource().GetValue();
    CHECK(source->GetVersion() == WmsVersion::V130);
    CHECK(source->GetMapUrl() == fixture.Url("valid", "/wms/sub/map?deployment=fixture%2Bbase"));
    WmsLayerSelection selection;
    selection.source = source;
    selection.layerId = 2;
    selection.format = "image/png";
    selection.crsIdentifier = "EPSG:4326";
    const auto layer = runtime->CreateLayerSource(selection);
    REQUIRE(layer.IsSuccess());
    const auto secondInstance = runtime->CreateLayerSource(selection);
    REQUIRE(secondInstance.IsSuccess());
    CHECK((*layer.GetValue())->GetInstanceId() != (*secondInstance.GetValue())->GetInstanceId());
    connection.url = fixture.Url("valid", "/wms/capabilities111");
    const auto second = Discover(session, connection);
    REQUIRE(second.GetCompletionStatus().IsSuccess());
    CHECK((*second.GetWmsSource().GetValue())->GetSourceId() != source->GetSourceId());
    CHECK((*layer.GetValue())->GetWmsSelection()->source == source);
    CHECK((*layer.GetValue())->GetWmsSelection()->source->GetVersion() == WmsVersion::V130);
    CHECK(session->GetState().generation == 0);
    CHECK(fixture.RequestCount("/wms/sub/map") == 0);
    CHECK(fixture.RequestCount("/wms/map") == 0);
    CHECK(fixture.RequestCount("/wms/external-dtd") == 0);
    auto requests = OpenFixtureInput(fixture.metadata.at("requestLog").get<std::string>());
    std::string line;
    bool checkedRequest = false;
    while (std::getline(requests, line))
    {
        const auto entry = nlohmann::json::parse(line);
        if (entry.at("route").get<std::string>() != "/wms/redirect")
        {
            continue;
        }
        const auto& query = entry.at("query");
        CHECK(query == nlohmann::json::array({{"SERVICE", "WMS"}, {"REQUEST", "GetCapabilities"}, {"VERSION", "1.1.1"}}));
        checkedRequest = true;
    }
    CHECK(checkedRequest);
    const auto foreign = *Runtime::Create(options).GetValue();
    CHECK_FALSE(foreign->CreateLayerSource(selection).IsSuccess());
    const auto foreignClose = foreign->Close();
    REQUIRE(WaitFor([&]
                    {
                        return foreignClose->GetState().IsQuiescent();
                    }));
    const auto close = runtime->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    CHECK(runtime->CreateLayerSource(selection).GetStatus().GetCode() == StatusCode::Closed);
    CHECK(source->GetLayers()[1].name == "parent");
}

TEST_CASE("DiscoveryRetainsOriginalLedgerUntilCrossThreadSourceRelease")
{
    FixtureClient fixture({}, false);
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("trusted").get<std::string>();
    RuntimeFixture core(options);
    auto ledger = core.state->GetBudgetLedger();
    std::shared_ptr<const LayerSource> retained;
    {
        WmsConnectionSpec connection;
        connection.url = fixture.Url("valid", "/wms/capabilities130");
        const auto outcome = Discover(core.session, connection);
        REQUIRE(outcome.GetCompletionStatus().IsSuccess());
        WmsLayerSelection selection;
        selection.source = *outcome.GetWmsSource().GetValue();
        selection.layerId = 2;
        selection.format = "image/png";
        selection.crsIdentifier = "EPSG:4326";
        // 任务终态不等于后台已释放解析/NW 工作内存。先静止独立发现会话，再精确填满其 Runtime 账本；
        // 来源和仍开放的 Runtime 不依赖发现会话继续存活，原“耗尽时必须拒绝”断言保持不变。
        const auto readerClosed = core.session->Close();
        REQUIRE(WaitFor([&]
        {
            return readerClosed->GetState().IsQuiescent();
        }));
        {
            const auto pressure = ledger.TryReserve(options.budgetLimits.numTotalBytes - ledger.GetUsedBytes());
            REQUIRE(pressure.IsSuccess());
            CHECK(core.state->CreateLayerSource(selection).GetStatus().GetCode() == StatusCode::ResourceExhausted);
        }
        const auto layer = core.state->CreateLayerSource(selection);
        REQUIRE(layer.IsSuccess());
        retained = *layer.GetValue();
    }
    const auto close = core.state->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    const auto heldBytes = ledger.GetUsedBytes();
    CHECK(heldBytes > 262144);
    std::atomic<bool> readable{false};
    std::thread releaser([source = std::move(retained), &readable]() mutable
                         {
                             readable.store(source->GetWmsSelection()->source->GetLayers()[1].name == "parent" && source->GetCrs()->GetAxes().size() == 2);
                             source.reset();
                         });
    releaser.join();
    CHECK(readable.load());
    CHECK(ledger.GetUsedBytes() + 262144 < heldBytes);
    CHECK(fixture.RequestCount("/wms/capabilities130") == 1);
    CHECK(fixture.RequestCount("/wms/map") == 0);
}

TEST_CASE("DiscoveryCancelAndDeadlineDoNotPublishSuccess")
{
    FixtureClient fixture({}, false);
    for (const bool cancel : {true, false})
    {
        RuntimeOptions options;
        options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("trusted").get<std::string>();
        options.budgetLimits.metadataDeadline = std::chrono::milliseconds(500);
        const auto runtime = *Runtime::Create(options).GetValue();
        const auto session = *runtime->CreateMapSession().GetValue();
        WmsConnectionSpec connection;
        connection.url = fixture.Url("valid", "/wms/slow-capabilities");
        const auto before = fixture.RequestCount("/wms/slow-capabilities");
        const auto admitted = session->DiscoverWms(connection);
        REQUIRE(admitted.IsSuccess());
        const auto task = *admitted.GetValue();
        REQUIRE(WaitFor([&]
                        {
                            return fixture.RequestCount("/wms/slow-capabilities") > before;
                        }));
        if (cancel)
        {
            CHECK(task->Cancel().IsSuccess());
        }
        REQUIRE(WaitFor([&]
                        {
                            return task->GetOutcome().IsSuccess();
                        }));
        const auto outcome = *task->GetOutcome().GetValue();
        CHECK(outcome.GetCompletionStatus().GetCode() == (cancel ? StatusCode::Canceled : StatusCode::DeadlineExceeded));
        CHECK_FALSE(outcome.GetWmsSource().IsSuccess());
        CHECK(session->GetState().generation == 0);
        const auto close = runtime->Close();
        REQUIRE(WaitFor([&]
                        {
                            return close->GetState().IsQuiescent();
                        }));
    }
}

TEST_CASE("DiscoveryFailuresDoNotChangeMapOrRetryBusinessErrors")
{
    FixtureClient fixture({}, false);
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("trusted").get<std::string>();
    const auto runtime = *Runtime::Create(options).GetValue();
    const auto session = *runtime->CreateMapSession().GetValue();
    for (const auto& route : std::vector<std::string>{"/wms/exception", "/wms/html", "/wms/malformed"})
    {
        WmsConnectionSpec connection;
        connection.url = fixture.Url("valid", route);
        const auto outcome = Discover(session, connection);
        CHECK_FALSE(outcome.GetCompletionStatus().IsSuccess());
        CHECK_FALSE(outcome.GetWmsSource().IsSuccess());
        CHECK(outcome.GetCompletionStatus().GetDiagnostic().find("secret-sentinel") == std::string::npos);
        CHECK(fixture.RequestCount(route) == 1);
        CHECK(session->GetState().generation == 0);
    }
    const auto close = runtime->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
}

TEST_CASE("DiscoveryWarningsKeepOldSourceAndTaskIdentity")
{
    FixtureClient fixture({}, false);
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("trusted").get<std::string>();
    const auto runtime = *Runtime::Create(options).GetValue();
    const auto session = *runtime->CreateMapSession().GetValue();
    const auto context = std::make_shared<ManualNotificationContext>();
    std::vector<Notification> notifications;
    const auto binding = session->BindNotifications(context, [&](const Notification& value)
                                                    {
                                                        notifications.push_back(value);
                                                    });
    REQUIRE(binding.IsSuccess());
    WmsConnectionSpec connection;
    connection.url = fixture.Url("valid", "/wms/capabilities130");
    const auto first = Discover(session, connection);
    REQUIRE(first.GetCompletionStatus().IsSuccess());
    const auto firstTicket = context->Take();
    REQUIRE(firstTicket);
    CHECK(firstTicket->Execute() == TicketResult::Executed);
    const auto oldSource = *first.GetWmsSource().GetValue();
    connection.url = fixture.Url("valid", "/wms/warnings");
    const auto second = Discover(session, connection);
    REQUIRE(second.GetCompletionStatus().IsSuccess());
    const auto secondTicket = context->Take();
    REQUIRE(secondTicket);
    CHECK(secondTicket->Execute() == TicketResult::Executed);
    REQUIRE(notifications.size() == 2);
    CHECK(notifications[1].taskId == notifications[0].taskId + 1);
    CHECK(notifications[1].generation == 0);
    const auto warned = *second.GetWmsSource().GetValue();
    REQUIRE(warned->GetDiagnostics().size() == 4);
    CHECK(oldSource->GetDiagnostics().empty());
    CHECK(oldSource->GetLayers()[1].title == "Named parent");
    CHECK(warned->GetLayers()[1].title == "parent");
    CHECK(warned->GetLayers()[1].styles[0].title == "Nearest style");
    WmsLayerSelection selection;
    selection.source = warned;
    selection.layerId = 3;
    selection.format = "image/png";
    selection.crsIdentifier = "EPSG:4326";
    CHECK(runtime->CreateLayerSource(selection).GetStatus().GetCode() == StatusCode::InvalidCapabilities);
    selection.layerId = 4;
    CHECK(runtime->CreateLayerSource(selection).IsSuccess());
    const auto sibling = *Runtime::Create(options).GetValue();
    CHECK_FALSE(sibling->CreateLayerSource(selection).IsSuccess());
    const auto siblingSession = *sibling->CreateMapSession().GetValue();
    CHECK(Discover(siblingSession, connection).GetCompletionStatus().IsSuccess());
    CHECK(oldSource->GetDiagnostics().empty());
    CHECK(session->GetState().generation == 0);
    CHECK(fixture.RequestCount("/wms/warnings") == 2);
    CHECK(fixture.RequestCount("/wms/map") == 0);
    const auto siblingClose = sibling->Close();
    const auto close = runtime->Close();
    REQUIRE(WaitFor([&]
                    {
                        return siblingClose->GetState().IsQuiescent() && close->GetState().IsQuiescent();
                    }));
}

TEST_CASE("DiscoveryRetainedLayerAndDiagnosticsSurviveClose")
{
    FixtureClient fixture({}, false);
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("trusted").get<std::string>();
    RuntimeFixture core(options);
    auto ledger = core.state->GetBudgetLedger();
    std::shared_ptr<const WmsSourceSnapshot> retainedSource;
    std::shared_ptr<const WmsLayerInfo> retainedLayer;
    {
        WmsConnectionSpec connection;
        connection.url = fixture.Url("valid", "/wms/warnings");
        const auto outcome = Discover(core.session, connection);
        REQUIRE(outcome.GetCompletionStatus().IsSuccess());
        retainedSource = *outcome.GetWmsSource().GetValue();
        retainedLayer = std::make_shared<WmsLayerInfo>(retainedSource->GetLayers()[1]);
    }
    const auto close = core.state->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
    REQUIRE(retainedSource->GetDiagnostics().size() == 4);
    const auto withSource = ledger.GetUsedBytes();
    retainedSource.reset();
    const auto withLayer = ledger.GetUsedBytes();
    CHECK(withLayer + 262144 < withSource);
    CHECK(retainedLayer->GetCrsIdentifiers().size() == 4);
    std::atomic<bool> readable{false};
    std::thread releaser([layer = std::move(retainedLayer), &readable]
                         {
                             readable.store(layer->GetCrsIdentifiers().size() == 4 && layer->title == "parent");
                         });
    releaser.join();
    CHECK(readable.load());
    CHECK(ledger.GetUsedBytes() < withLayer);
    CHECK(fixture.RequestCount("/wms/warnings") == 1);
    CHECK(fixture.RequestCount("/wms/map") == 0);
}

TEST_CASE("DiscoveryMixedSchemeAddressesReachDeclaredOperation")
{
    FixtureClient fixture;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = fixture.metadata.at("resources").at("trusted").get<std::string>();
    const auto runtime = *Runtime::Create(options).GetValue();
    const auto session = *runtime->CreateMapSession().GetValue();
    unsigned numMapRequests = 0;
    for (const auto* route : {"/wms/http-endpoint", "/wms/to-http", "/wms/http-roundtrip"})
    {
        WmsConnectionSpec connection;
        connection.url = fixture.Url("valid", route);
        REQUIRE_FALSE(connection.allowHttp);
        const auto outcome = Discover(session, connection);
        INFO(route);
        REQUIRE(outcome.GetCompletionStatus().IsSuccess());
        const auto source = *outcome.GetWmsSource().GetValue();
        CHECK_FALSE(source->GetConnectionSpec().allowHttp);
        CHECK(source->GetMapUrl() == fixture.Url("http", "/wms/http-map?deployment=fixture%2Bbase"));
        CHECK(fixture.RequestCount("/wms/http-map") == numMapRequests);
        WmsLayerSelection selection;
        selection.source = source;
        selection.layerId = 2;
        selection.format = "image/png";
        selection.crsIdentifier = "EPSG:4326";
        const auto layer = runtime->CreateLayerSource(selection);
        REQUIRE(layer.IsSuccess());
        const detail::DirectGridPlan plan{{3, 2, {{10, 20, 0, 50, 0, -15}}}, {{10, 20, 70, 50}}};
        const auto built = detail::BuildGetMapRequest(**layer.GetValue(), plan);
        REQUIRE(built.IsSuccess());
        auto request = *built.GetValue();
        request.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        const auto response = fixture.Run(std::move(request));
        REQUIRE(response.IsSuccess());
        CHECK(FixtureClient::Body(*response.GetValue()) == "fixture-wms-map-request");
        numMapRequests++;
        CHECK(fixture.RequestCount("/wms/http-map") == numMapRequests);
        CHECK(session->GetState().generation == 0);
    }
    CHECK(fixture.RequestCount("/wms/http-endpoint") == 3);
    CHECK(fixture.RequestCount("/wms/to-http") == 1);
    CHECK(fixture.RequestCount("/wms/http-roundtrip") == 1);
    CHECK(fixture.RequestCount("/wms/to-https") == 1);
    auto requests = OpenFixtureInput(fixture.metadata.at("requestLog").get<std::string>());
    std::string line;
    while (std::getline(requests, line))
    {
        const auto entry = nlohmann::json::parse(line);
        if (entry.at("route") != "/wms/http-map")
        {
            continue;
        }
        const auto& query = entry.at("query");
        CHECK(std::find(query.begin(), query.end(), nlohmann::json::array({"LAYERS", "parent"})) != query.end());
        CHECK(std::find(query.begin(), query.end(), nlohmann::json::array({"BBOX", "20,10,50,70"})) != query.end());
        CHECK(std::find(query.begin(), query.end(), nlohmann::json::array({"WIDTH", "3"})) != query.end());
        CHECK(std::find(query.begin(), query.end(), nlohmann::json::array({"HEIGHT", "2"})) != query.end());
    }
    const auto close = runtime->Close();
    REQUIRE(WaitFor([&]
                    {
                        return close->GetState().IsQuiescent();
                    }));
}
