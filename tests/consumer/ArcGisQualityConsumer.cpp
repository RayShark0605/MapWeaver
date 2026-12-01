#include <mapweaver/Runtime.h>
#include <array>
#include <cstdlib>

mapweaver::TaskOutcome AwaitPublicTask(const mapweaver::Result<std::shared_ptr<mapweaver::TaskHandle>>& submitted);

namespace
{
using namespace mapweaver;
bool MatchesSample(const std::uint8_t* pixel, const std::array<int, 4>& reference, const int tolerance)
{
    for (std::size_t channel = 0; channel < reference.size(); channel++)
    {
        if (std::abs(static_cast<int>(pixel[channel]) - reference[channel]) > (channel == 3 ? 0 : tolerance))
        {
            return false;
        }
    }
    return true;
}
bool CheckQualityFrame(MapSession& session, const std::shared_ptr<const LayerSource>& source, const int quality, const bool actualPng, const bool refresh)
{
    SceneSpec scene;
    scene.view.crs = source->GetCrs();
    scene.view.displayMapping = *scene.view.crs->GetDefaultDisplayMapping().GetValue();
    scene.view.grid = {64, 32, {{10, 0.25, 0, 50, 0, -0.1875}}};
    scene.layers.push_back({source, true, SamplingPolicy::NearestNeighbor});
    const auto answer = AwaitPublicTask(refresh ? session.Refresh() : session.ApplyScene(scene)).GetFrame();
    if (!answer.IsSuccess() || (*answer.GetValue())->GetMetadata().completeness != FrameCompleteness::Complete)
    {
        return false;
    }
    const auto pixels = (*answer.GetValue())->GetPixels(PixelFormat::Rgba8Srgb);
    if (!pixels.IsSuccess() || pixels.GetValue()->width != 64 || pixels.GetValue()->height != 32)
    {
        return false;
    }
    const auto row = static_cast<const std::uint8_t*>(pixels.GetValue()->data) + 16 * pixels.GetValue()->rowStride;
    const std::array<int, 4> left = !actualPng && quality == 0 ? std::array<int, 4>{{186, 61, 39, 255}} : std::array<int, 4>{{184, 56, 45, 255}};
    const std::array<int, 4> right = actualPng ? std::array<int, 4>{{44, 161, 93, 128}} : quality == 0 ? std::array<int, 4>{{38, 174, 128, 255}}
                                                                                                       : std::array<int, 4>{{44, 161, 93, 255}};
    if (!MatchesSample(row + 12 * 4, left, actualPng ? 1 : 5) || !MatchesSample(row + 51 * 4, right, actualPng ? 1 : 5))
    {
        return false;
    }
    IdentifySpec click;
    click.frame = *answer.GetValue();
    click.column = 51;
    click.row = 16;
    click.instanceId = source->GetInstanceId();
    const auto identified = AwaitPublicTask(session.Identify(click)).GetIdentify();
    return identified.IsSuccess() && !(*identified.GetValue())->layers.empty() && !(*identified.GetValue())->layers.front().records.empty();
}
} // namespace

int RunArcGisQualityConsumer(const std::string& directory, const std::string& base)
{
    using namespace mapweaver;
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = directory;
    const auto runtime = Runtime::Create(options);
    if (!runtime.IsSuccess())
    {
        return 185;
    }
    const auto opened = (*runtime.GetValue())->CreateMapSession();
    if (!opened.IsSuccess())
    {
        return 186;
    }
    const auto session = *opened.GetValue();
    const auto root = base + "/arcgis/rest/services/Raster/Study/ImageServer?case=quality";
    for (const bool mixedPng : {false, true})
    {
        const auto read = AwaitPublicTask(session->DiscoverArcGis({root + (mixedPng ? "&mixed=png" : "")})).GetArcGisSource();
        if (!read.IsSuccess())
        {
            return 187;
        }
        const auto catalog = *read.GetValue();
        if (!catalog->CanUseCompressionQuality("JpG") || !catalog->CanUseCompressionQuality("JPGPNG") || catalog->CanUseCompressionQuality("png"))
        {
            return 188;
        }
        ArcGisLayerSelection selected;
        selected.source = catalog;
        selected.mode = ArcGisRenderMode::DynamicExport;
        selected.format = mixedPng ? "jpgpng" : "jpg";
        const std::vector<int> qualities = mixedPng ? std::vector<int>{75} : std::vector<int>{-1, 0, 100};
        for (const auto quality : qualities)
        {
            selected.compressionQuality = quality;
            const auto built = (*runtime.GetValue())->CreateLayerSource(selected);
            if (!built.IsSuccess() || (*built.GetValue())->GetArcGisSelection()->compressionQuality != quality || !CheckQualityFrame(*session, *built.GetValue(), quality, mixedPng, false))
            {
                return 189;
            }
            if (quality == 100 && !CheckQualityFrame(*session, *built.GetValue(), quality, false, true))
            {
                return 190;
            }
        }
        if (!mixedPng)
        {
            selected.format = "jpgpng";
            selected.compressionQuality = 0;
            const auto source = (*runtime.GetValue())->CreateLayerSource(selected);
            if (!source.IsSuccess() || !CheckQualityFrame(*session, *source.GetValue(), 0, false, false))
            {
                return 191;
            }
        }
        for (const int bad : {-2, 101})
        {
            selected.compressionQuality = bad;
            if ((*runtime.GetValue())->CreateLayerSource(selected).GetStatus().GetCode() != StatusCode::InvalidArgument)
            {
                return 192;
            }
        }
        selected.compressionQuality = 75;
        selected.format = "png";
        if ((*runtime.GetValue())->CreateLayerSource(selected).GetStatus().GetCode() != StatusCode::UnsupportedInput)
        {
            return 193;
        }
        selected.format.clear();
        selected.mode = ArcGisRenderMode::CachedTiles;
        if ((*runtime.GetValue())->CreateLayerSource(selected).GetStatus().GetCode() != StatusCode::UnsupportedInput)
        {
            return 194;
        }
    }
    const auto map = AwaitPublicTask(session->DiscoverArcGis({base + "/arcgis/rest/services/City/MapServer"})).GetArcGisSource();
    if (!map.IsSuccess() || (*map.GetValue())->CanUseCompressionQuality("jpg"))
    {
        return 195;
    }
    ArcGisLayerSelection wrong;
    wrong.source = *map.GetValue();
    wrong.mode = ArcGisRenderMode::DynamicExport;
    wrong.format = "jpg";
    wrong.compressionQuality = 75;
    if ((*runtime.GetValue())->CreateLayerSource(wrong).GetStatus().GetCode() != StatusCode::UnsupportedInput)
    {
        return 196;
    }
    for (const auto& extra : {"&compressionQuality=0", "&%64PI=144"})
    {
        if (session->DiscoverArcGis({root + extra}).GetStatus().GetCode() != StatusCode::InvalidArgument)
        {
            return 197;
        }
    }
    return 0;
}
