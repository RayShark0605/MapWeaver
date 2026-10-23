#pragma once

#include "FixtureClient.h"
#include "ManualNotificationContext.h"
#include "CrsFixture.h"
#include <mapweaver/SceneSpec.h>
#include <mapweaver/FrameSnapshot.h>
#include <mapweaver/WmsSourceSnapshot.h>

namespace mapweaver_test
{
class SceneFixture
{
public:
    explicit SceneFixture(mapweaver::RuntimeOptions options = mapweaver::RuntimeOptions()) : server({}, false)
    {
        options.resourceLocations.resourceDirectory = server.metadata.at("resources").at("trusted").get<std::string>();
        core.reset(new RuntimeFixture(options));
    }
    mapweaver::TaskOutcome Await(const std::shared_ptr<mapweaver::TaskHandle>& task)
    {
        REQUIRE(WaitFor([&]
        {
            return task->GetOutcome().IsSuccess();
        }));
        return *task->GetOutcome().GetValue();
    }
    std::shared_ptr<const mapweaver::LayerSource> Layer(const std::string& kind, const std::string& crs = "EPSG:4326")
    {
        mapweaver::WmsConnectionSpec connection;
        connection.url = server.Url("valid", "/scene/" + kind + "/capabilities");
        connection.crsAliases.push_back({"LOCAL:fixture", EngineeringDefinition("metre", "1")});
        const auto discovered = core->session->DiscoverWms(connection);
        REQUIRE(discovered.IsSuccess());
        const auto outcome = Await(*discovered.GetValue());
        INFO(outcome.GetCompletionStatus().GetDiagnostic());
        REQUIRE(outcome.GetCompletionStatus().IsSuccess());
        mapweaver::WmsLayerSelection selection;
        selection.source = *outcome.GetWmsSource().GetValue();
        selection.layerId = 2;
        selection.format = "image/png";
        selection.crsIdentifier = crs;
        const auto created = core->state->CreateLayerSource(selection);
        REQUIRE(created.IsSuccess());
        return *created.GetValue();
    }
    mapweaver::SceneSpec Scene(const std::shared_ptr<const mapweaver::LayerSource>& layer)
    {
        mapweaver::SceneSpec scene;
        scene.view.crs = layer->GetCrs();
        scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
        scene.view.grid.numColumns = 3;
        scene.view.grid.numRows = 2;
        scene.view.grid.transform = {{10.0, 20.0, 0.0, 50.0, 0.0, -15.0}};
        scene.layers.push_back({layer, true});
        scene.outputs.rgbaFloat32 = true;
        scene.outputs.whiteBackground = true;
        return scene;
    }
    std::shared_ptr<const mapweaver::FrameSnapshot> Frame(const mapweaver::SceneSpec& scene)
    {
        const auto applied = core->session->ApplyScene(scene);
        INFO(applied.GetStatus().GetDiagnostic());
        REQUIRE(applied.IsSuccess());
        const auto outcome = Await(*applied.GetValue());
        INFO(outcome.GetCompletionStatus().GetDiagnostic());
        const auto frame = outcome.GetFrame();
        REQUIRE(frame.IsSuccess());
        return *frame.GetValue();
    }
    FixtureClient server;
    std::unique_ptr<RuntimeFixture> core;
};
} // namespace mapweaver_test
