#include "../support/FixtureClient.h"
#include <mapweaver/Runtime.h>
#include <mapweaver/WmsSourceSnapshot.h>
#include <mapweaver/WmsLayerSelection.h>
#include <mapweaver/LayerSource.h>
#include "../support/ManualNotificationContext.h"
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
    CHECK((*layer.GetValue())->GetSelection().source == source);
    CHECK((*layer.GetValue())->GetSelection().source->GetVersion() == WmsVersion::V130);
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
                             readable.store(source->GetSelection().source->GetLayers()[1].name == "parent" && source->GetCrs()->GetAxes().size() == 2);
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
