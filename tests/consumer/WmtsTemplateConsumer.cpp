#include <mapweaver/Runtime.h>
#include <algorithm>
#include <array>
#include <iostream>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

namespace
{
using namespace mapweaver;
using Source = std::shared_ptr<const LayerSource>;
using Frame = std::shared_ptr<const FrameSnapshot>;
using Catalog = std::shared_ptr<const WmtsSourceSnapshot>;
using Color = std::array<std::uint8_t, 4>;

WmtsLayerSelection Choice(const Catalog& catalog, const std::string& layer = "chart", const std::string& style = "default", const std::string& matrix = "grid")
{
    WmtsLayerSelection selection;
    selection.source = catalog;
    selection.layer = layer;
    selection.style = style;
    selection.matrixSet = matrix;
    selection.format = "image/png";
    return selection;
}

Frame Draw(MapSession& session, const Source& source)
{
    SceneSpec scene;
    scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
    scene.view.crs = source->GetCrs();
    const auto mapping = scene.view.crs->GetDefaultDisplayMapping();
    if (!mapping.IsSuccess()) { return {}; }
    scene.view.displayMapping = *mapping.GetValue();
    scene.view.grid = {64,64,{{0,1,0,64,0,-1}}};
    const auto rendered = AwaitPublicTask(session.ApplyScene(scene)).GetFrame();
    return rendered.IsSuccess() ? *rendered.GetValue() : Frame{};
}

bool HasColor(const Frame& frame, const Color& color)
{
    if (!frame || frame->GetMetadata().completeness != FrameCompleteness::Complete || frame->GetMetadata().layers.size()!=1) { return false; }
    const auto& layer = frame->GetMetadata().layers.front();
    if (!layer.acquired || !layer.processing || layer.processing->requests.size()!=1 || layer.processing->requests[0].encodedWidth!=64 || layer.processing->requests[0].encodedHeight!=64) { return false; }
    const auto plane = frame->GetPixels(PixelFormat::Rgba8Srgb);
    if (!plane.IsSuccess() || plane.GetValue()->width != 64 || plane.GetValue()->height != 64) { return false; }
    for (unsigned row=0; row<64; row++)
    {
        const auto* line = static_cast<const std::uint8_t*>(plane.GetValue()->data) + row * plane.GetValue()->rowStride;
        for (unsigned column=0; column<64; column++)
        {
            if (!std::equal(color.begin(), color.end(), line + 4 * column)) { return false; }
        }
    }
    return true;
}

bool Check(MapSession& session, Runtime& runtime, const WmtsLayerSelection& selection, const Color& expected, const std::string& pointId, const bool askInfo=true)
{
    const auto created = runtime.CreateLayerSource(selection);
    if (!created.IsSuccess()) { std::cerr << created.GetStatus().GetDiagnostic() << '\n'; return false; }
    const auto source = *created.GetValue();
    const auto frame = Draw(session, source);
    if (!HasColor(frame,expected)) { return false; }
    if (!askInfo) { return true; }
    IdentifySpec point;
    point.frame = frame;
    point.instanceId = source->GetInstanceId();
    point.mode = IdentifyMode::CurrentLayer;
    point.column=7; point.row=11;
    point.infoFormat="application/json";
    const auto queried = session.Identify(point);
    if (!queried.IsSuccess()) { return pointId.empty(); }
    const auto outcome = AwaitPublicTask(queried);
    if (!outcome.GetCompletionStatus().IsSuccess()) { return pointId.empty(); }
    const auto result = outcome.GetIdentify();
    if (!result.IsSuccess()) { return pointId.empty(); }
    const auto& layers = (*result.GetValue())->layers;
    if (pointId.empty()) { return layers.empty() || std::none_of(layers.begin(),layers.end(),[](const IdentifyLayerResult& layer){return layer.status.IsSuccess();}); }
    return layers.size()==1 && layers[0].status.IsSuccess() && layers[0].records.size()==1 && layers[0].records[0].id==pointId;
}

std::vector<std::uint64_t> Options(const WmtsLayerSelection& selection, const WmtsResourceKind kind)
{
    return selection.source->GetEligibleResourceTemplates(selection,kind,kind==WmtsResourceKind::Tile?"image/png":"application/json");
}
}

int RunWmtsTemplateConsumer(const std::string& directory, const std::string& origin)
{
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory=directory;
    const auto started=Runtime::Create(options);
    if(!started.IsSuccess()) { return 1; }
    const auto runtime=*started.GetValue();
    const auto opened=runtime->CreateMapSession();
    if(!opened.IsSuccess()) {return 2;}
    const auto session=*opened.GetValue();
    const auto discover=[&](const std::string& name)
    {
        WmtsConnectionSpec connection;
        connection.url=origin+"/wmts-template-fixture/"+name+".xml";
        connection.binding=WmtsCapabilitiesBinding::Document;
        const auto found=AwaitPublicTask(session->DiscoverWmts(connection)).GetWmtsSource();
        return found.IsSuccess()?*found.GetValue():Catalog{};
    };
    const auto both=discover("both");
    const auto rest=discover("rest");
    if(!both || !rest || both->GetLayers().size()!=4 || rest->GetLayers().size()!=4) { return 3; }
    auto automatic=Choice(both), restOnly=Choice(rest);
    const auto tile=Options(automatic,WmtsResourceKind::Tile), info=Options(automatic,WmtsResourceKind::FeatureInfo);
    const auto restTiles=Options(restOnly,WmtsResourceKind::Tile), restInfos=Options(restOnly,WmtsResourceKind::FeatureInfo);
    if(tile.size()!=2 || info.size()!=2 || restTiles.size()!=2 || restInfos.size()!=2 || !both->GetLayers()[0].hasTileKvp || !both->GetLayers()[0].hasFeatureInfoKvp || rest->GetLayers()[0].hasTileKvp) { return 4; }
    const auto& chart=both->GetLayers()[0];
    if(chart.resourceTemplates.size()!=4 || chart.resourceTemplates[0].id!=tile[0] || chart.resourceTemplates[1].id!=tile[1] ||
       chart.resourceTemplates[2].id!=info[0] || chart.resourceTemplates[3].id!=info[1] || chart.resourceTemplates[0].displayLabel==chart.resourceTemplates[1].displayLabel) {return 5;}
    if(!both->GetEligibleResourceTemplates(restOnly,WmtsResourceKind::Tile,"image/png").empty() || runtime->CreateLayerSource(restOnly).IsSuccess()) { return 6; }
    auto invalid=automatic;
    invalid.binding=WmtsTileBinding::Rest;
    if(runtime->CreateLayerSource(invalid).IsSuccess()) {return 7;}
    for(const auto wrong:{info[0],restTiles[0],UINT64_MAX})
    {
        invalid=automatic;invalid.tileTemplateId=wrong;
        if(runtime->CreateLayerSource(invalid).IsSuccess()) { return 8; }
    }
    invalid=automatic;invalid.featureInfoTemplateIds={{"application/json",tile[0]}};
    if(runtime->CreateLayerSource(invalid).IsSuccess()) {return 9;}
    invalid=automatic;invalid.tileTemplateId=tile[0];invalid.binding=WmtsTileBinding::Kvp;
    if(runtime->CreateLayerSource(invalid).IsSuccess()) {return 10;}
    const Color green{{20,110,55,255}},red{{190,40,70,255}},blue{{35,80,195,255}};
    if(!Check(*session,*runtime,automatic,green,"info-kvp")) {return 11;}
    automatic.tileTemplateId=tile[0];
    if(!Check(*session,*runtime,automatic,red,"info-kvp")) {return 12;}
    restOnly.tileTemplateId=restTiles[1];
    if(!Check(*session,*runtime,restOnly,blue,"")) {return 13;}
    restOnly.featureInfoTemplateIds={{"application/json",restInfos[0]}};
    if(!Check(*session,*runtime,restOnly,blue,"info-a")) {return 14;}
    restOnly.tileTemplateId=restTiles[0];restOnly.featureInfoTemplateIds={{"application/json",restInfos[1]}};
    if(!Check(*session,*runtime,restOnly,red,"info-b")) {return 15;}
    auto qualified=Choice(rest,"qualified","blue");
    const auto forDefault=Options(qualified,WmtsResourceKind::Tile);
    const auto& templates=rest->GetLayers()[1].resourceTemplates;
    if(forDefault.size()!=2 || templates.size()!=2 || templates[0].id!=forDefault[0] || templates[1].dimensionPlaceholders!=std::vector<std::string>{"Time"}) {return 16;}
    for(const auto& entry:templates)
    {
        if(entry.displayLabel.empty() || entry.displayLabel.find("fixture-only")!=std::string::npos || entry.displayLabel.find("private_hint")!=std::string::npos) {return 17;}
    }
    qualified.tileTemplateId=forDefault[0];
    if(!Check(*session,*runtime,qualified,Color{{15,80,212,255}},"",false)) {return 18;}
    qualified.dimensions={{"Time","t1"}};
    const auto forExplicit=Options(qualified,WmtsResourceKind::Tile);
    if(forExplicit!=std::vector<std::uint64_t>{forDefault[1]} || runtime->CreateLayerSource(qualified).IsSuccess()) {return 19;}
    qualified.tileTemplateId=0;
    if(!Check(*session,*runtime,qualified,Color{{203,142,63,255}},"",false)) {return 20;}
    qualified.dimensions.clear();qualified.tileTemplateId=forDefault[0];qualified.style="red";
    if(runtime->CreateLayerSource(qualified).IsSuccess()) {return 21;}
    qualified.style="blue";qualified.matrixSet="other";
    if(runtime->CreateLayerSource(qualified).IsSuccess()) {return 22;}
    const auto split=runtime->CreateLayerSource(Choice(rest,"split"));
    if (!split.IsSuccess()) {return 26;}
    const auto splitFrame=Draw(*session,*split.GetValue());
    if (!HasColor(splitFrame,red)) {return 27;}
    IdentifySpec ask;
    ask.frame=splitFrame;ask.instanceId=(*split.GetValue())->GetInstanceId();ask.column=7;ask.row=11;ask.mode=IdentifyMode::CurrentLayer;
    const auto available=AwaitPublicTask(session->Identify(ask)).GetIdentify();
    if (!available.IsSuccess() || (*available.GetValue())->layers.size()!=1) {return 28;}
    const auto& text=(*available.GetValue())->layers.front();
    if (!text.status.IsSuccess() || text.infoFormat!="text/plain" || text.text!="independent-text" || !text.hasRequest) {return 29;}
    ask.infoFormat="application/json";
    const auto unavailable=AwaitPublicTask(session->Identify(ask)).GetIdentify();
    if (!unavailable.IsSuccess() || (*unavailable.GetValue())->layers.size()!=1) {return 30;}
    const auto& rejected=(*unavailable.GetValue())->layers.front();
    if (rejected.status.GetCode()!=StatusCode::UnsupportedInput || rejected.hasRequest) {return 31;}
    auto failing=Choice(rest,"failure");
    const auto failChoices=Options(failing,WmtsResourceKind::Tile);
    if(failChoices.size()!=2) {return 23;}
    failing.tileTemplateId=failChoices.front();
    const auto failSource=runtime->CreateLayerSource(failing);
    if(!failSource.IsSuccess()) {return 24;}
    const auto bad=Draw(*session,*failSource.GetValue());
    if(bad && bad->GetMetadata().completeness==FrameCompleteness::Complete) {return 25;}
    runtime->Close();
    return 0;
}
