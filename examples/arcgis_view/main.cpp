#include <mapweaver/Runtime.h>
#include <mapweaver/FrameSnapshot.h>
#include <mapweaver/Identify.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <locale>
#include <set>
#include <sstream>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace
{
using namespace mapweaver;
Result<TaskOutcome> Wait(const Result<std::shared_ptr<TaskHandle>>& submitted)
{
    if (!submitted.IsSuccess())
    {
        return Result<TaskOutcome>::Failure(submitted.GetStatus());
    }
    for (;;)
    {
        const auto outcome = (*submitted.GetValue())->GetOutcome();
        if (outcome.GetStatus().GetCode() != StatusCode::NotReady)
        {
            return outcome;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
bool Check(const Status& status)
{
    if (!status.IsSuccess())
    {
        std::cerr << "status=" << static_cast<int>(status.GetCode()) << ' ' << status.GetDiagnostic() << '\n';
    }
    return status.IsSuccess();
}
int View(const std::shared_ptr<Runtime>& runtime, const std::vector<std::string>& arguments)
{
    auto mode = ArcGisRenderMode::Automatic;
    bool identify = false;
    bool hasTimeInstant = false;
    std::int64_t timeUtcMilliseconds = 0;
    std::vector<std::int32_t> layers;
    for (std::size_t index = 2; index < arguments.size(); index++)
    {
        const auto& option = arguments[index];
        if (option == "--dynamic" || option == "--cache")
        {
            mode = option == "--cache" ? ArcGisRenderMode::CachedTiles : ArcGisRenderMode::DynamicExport;
        }
        else if (option == "--identify")
        {
            identify = true;
        }
        else if (option == "--time-ms" && index + 1 < arguments.size() && !hasTimeInstant)
        {
            index++;
            std::istringstream input(arguments[index]);
            input.imbue(std::locale::classic());
            if (!(input >> std::noskipws >> timeUtcMilliseconds) || !input.eof())
            {
                return 2;
            }
            hasTimeInstant = true;
        }
        else if (option == "--layer" && index + 1 < arguments.size())
        {
            index++;
            const auto& text = arguments[index];
            if (text.empty() || text.size() > 10 || text.find_first_not_of("0123456789") != std::string::npos || std::stoll(text) > INT32_MAX)
            {
                return 2;
            }
            layers.push_back(static_cast<std::int32_t>(std::stoll(text)));
        }
        else
        {
            return 2;
        }
    }
    const auto opened = runtime->CreateMapSession();
    if (!Check(opened.GetStatus()))
    {
        return 3;
    }
    const auto& session = *opened.GetValue();
    const auto discovered = Wait(session->DiscoverArcGis({arguments[1], true}));
    if (!Check(discovered.GetStatus()) || !Check(discovered.GetValue()->GetCompletionStatus()))
    {
        return 4;
    }
    const auto catalog = discovered.GetValue()->GetArcGisSource();
    if (!Check(catalog.GetStatus()))
    {
        return 4;
    }
    const auto source = *catalog.GetValue();
    if (source->GetKind() == ArcGisResourceKind::Directory)
    {
        for (const auto& item : source->GetEntries())
        {
            std::cout << (item.kind == ArcGisResourceKind::Directory ? "Folder" : item.serviceType) << "\t" << item.name << '\n';
        }
        return 0;
    }
    ArcGisLayerSelection selection{source, mode, layers, {}};
    selection.hasTimeInstant = hasTimeInstant;
    selection.timeUtcMilliseconds = timeUtcMilliseconds;
    const auto layer = runtime->CreateLayerSource(selection);
    if (!Check(layer.GetStatus()))
    {
        return 5;
    }
    const auto instance = *layer.GetValue();
    const auto bounds = instance->GetDisplayBounds();
    const auto mapping = instance->GetCrs()->GetDefaultDisplayMapping();
    if (!Check(bounds.GetStatus()) || !Check(mapping.GetStatus()))
    {
        return 6;
    }
    const auto& box = *bounds.GetValue();
    const double step = std::max(box[2] - box[0], box[3] - box[1]) / 160.0;
    if (!std::isfinite(step) || step <= 0.0)
    {
        return 6;
    }
    const auto width = static_cast<std::uint32_t>(std::max(1.0, std::round((box[2] - box[0]) / step)));
    const auto height = static_cast<std::uint32_t>(std::max(1.0, std::round((box[3] - box[1]) / step)));
    SceneSpec scene;
    scene.view = {instance->GetCrs(), {width, height, {{box[0], (box[2] - box[0]) / width, 0, box[3], 0, -(box[3] - box[1]) / height}}}, *mapping.GetValue()};
    scene.layers.push_back({instance, true});
    const auto outcome = Wait(session->ApplyScene(scene));
    if (!Check(outcome.GetStatus()) || !Check(outcome.GetValue()->GetCompletionStatus()))
    {
        return 7;
    }
    const auto frame = outcome.GetValue()->GetFrame();
    if (!Check(frame.GetStatus()))
    {
        return 7;
    }
    const auto& snapshot = *frame.GetValue();
    const auto pixels = snapshot->GetPixels(PixelFormat::Rgba8Srgb);
    if (!Check(pixels.GetStatus()))
    {
        return 8;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(pixels.GetValue()->data);
    std::set<std::uint32_t> colors;
    std::size_t covered = 0;
    for (std::uint32_t row = 0; row < height; row++)
    {
        for (std::uint32_t column = 0; column < width; column++)
        {
            const auto* pixel = bytes + row * pixels.GetValue()->rowStride + column * 4;
            covered += pixel[3] != 0 ? 1 : 0;
            colors.insert((static_cast<std::uint32_t>(pixel[0]) << 24) | (static_cast<std::uint32_t>(pixel[1]) << 16) | (static_cast<std::uint32_t>(pixel[2]) << 8) | pixel[3]);
        }
    }
    const auto& reads = snapshot->GetMetadata().layers.front().processing->requests;
    std::cout << (source->GetKind() == ArcGisResourceKind::MapServer ? "MapServer" : "ImageServer") << " mode=" << (instance->GetArcGisSelection()->mode == ArcGisRenderMode::CachedTiles ? "cache" : "export") << " view=" << width << 'x' << height << " images=" << reads.size() << " visiblePixels=" << covered << " distinctRGBA=" << colors.size() << '\n';
    if (identify)
    {
        IdentifySpec click;
        click.frame = snapshot;
        click.instanceId = instance->GetInstanceId();
        click.column = width / 2;
        click.row = height / 2;
        const auto result = Wait(session->Identify(click));
        if (!Check(result.GetStatus()) || !Check(result.GetValue()->GetCompletionStatus()))
        {
            return 9;
        }
        const auto hit = result.GetValue()->GetIdentify();
        if (!Check(hit.GetStatus()) || (*hit.GetValue())->layers.empty())
        {
            return 9;
        }
        std::cout << "identify records=" << (*hit.GetValue())->layers.front().records.size() << '\n';
    }
    return 0;
}
int Run(const std::vector<std::string>& args)
{
    if (args.size() < 2)
    {
        std::cerr << "mapweaver_arcgis_view <resources> <directory-or-service-url> [--dynamic|--cache] [--layer id] [--time-ms utcMilliseconds] [--identify]\n";
        return 2;
    }
    RuntimeOptions options;
    options.resourceLocations.resourceDirectory = args[0];
    const auto runtime = Runtime::Create(options);
    if (!Check(runtime.GetStatus()))
    {
        return 3;
    }
    const int status = View(*runtime.GetValue(), args);
    const auto close = (*runtime.GetValue())->Close();
    while (!close->GetState().IsQuiescent())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return status;
}
}
#ifdef _WIN32
int wmain(const int count, wchar_t** values)
{
    std::vector<std::string> args;
    for (int index = 1; index < count; index++)
    {
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, values[index], -1, nullptr, 0, nullptr, nullptr);
        if (size < 1)
        {
            return 2;
        }
        std::string item(static_cast<std::size_t>(size), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, values[index], -1, &item[0], size, nullptr, nullptr) != size)
        {
            return 2;
        }
        item.pop_back();
        args.push_back(std::move(item));
    }
    return Run(args);
}
#else
int main(const int count, char** values)
{
    return Run(std::vector<std::string>(values + 1, values + count));
}
#endif
