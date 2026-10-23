#include <mapweaver/Runtime.h>
#include <mapweaver/FrameSnapshot.h>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <locale>
#include <sstream>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace
{
/** @brief 示例明确等待异步关闭；真实GUI应保持自身事件循环，不照搬阻塞等待。 */
class RuntimeScope
{
public:
    explicit RuntimeScope(std::shared_ptr<mapweaver::Runtime> runtime)
        : runtime(std::move(runtime))
    {
    }
    ~RuntimeScope()
    {
        const auto close = runtime->Close();
        while (!close->GetState().IsQuiescent())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        std::cout << "Close: quiescent\n";
    }

private:
    std::shared_ptr<mapweaver::Runtime> runtime;
};
bool ReportStatus(const mapweaver::Status& status)
{
    if (status.IsSuccess())
    {
        return true;
    }
    std::cerr << "Status " << static_cast<int>(status.GetCode()) << ": " << status.GetDiagnostic() << '\n';
    return false;
}
mapweaver::TaskOutcome Await(const std::shared_ptr<mapweaver::TaskHandle>& task)
{
    for (;;)
    {
        const auto result = task->GetOutcome();
        if (result.IsSuccess())
        {
            return *result.GetValue();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
bool ReadNumber(const std::string& input, double& output)
{
    std::istringstream stream(input);
    stream.imbue(std::locale::classic());
    stream >> output;
    return !stream.fail() && stream.peek() == std::char_traits<char>::eof() && std::isfinite(output);
}
bool ReadSize(const std::string& input, std::uint32_t& output)
{
    double value = 0.0;
    if (!ReadNumber(input, value) || value < 1.0 || value > std::numeric_limits<std::uint32_t>::max() || std::floor(value) != value)
    {
        return false;
    }
    output = static_cast<std::uint32_t>(value);
    return true;
}
void ShowUsage()
{
    std::cout << "wms_view <absolute-resource-directory> <wms-url>\n"
                 "wms_view <absolute-resource-directory> <wms-url> <layer-name> <style-name-or-empty> <format> <request-crs> <minX> <minY> <maxX> <maxY> <width> <height>\n"
                 "Without a complete selection, only capabilities are listed. Bounds use the selected CRS default display axes and original units.\n";
}
bool ShowPixels(const char* label, const mapweaver::Result<mapweaver::PixelBufferView>& result)
{
    if (!result.IsSuccess())
    {
        ReportStatus(result.GetStatus());
        return false;
    }
    const auto& pixels = *result.GetValue();
    const auto bytes = static_cast<const std::uint8_t*>(pixels.data);
    std::cout << label << " first pixel: " << static_cast<unsigned>(bytes[0]) << ' ' << static_cast<unsigned>(bytes[1]) << ' ' << static_cast<unsigned>(bytes[2]) << ' ' << static_cast<unsigned>(bytes[3]) << '\n';
    return true;
}
int Run(const std::vector<std::string>& arguments)
{
    if (arguments.size() != 2 && arguments.size() != 12)
    {
        ShowUsage();
        return arguments.size() == 1 && arguments[0] == "--help" ? 0 : 2;
    }
    mapweaver::RuntimeOptions options;
    options.resourceLocations.resourceDirectory = arguments[0];
    const auto created = mapweaver::Runtime::Create(options);
    if (!ReportStatus(created.GetStatus()))
    {
        return 3;
    }
    const auto runtime = *created.GetValue();
    const RuntimeScope scope(runtime);
    const auto opened = runtime->CreateMapSession();
    if (!ReportStatus(opened.GetStatus()))
    {
        return 3;
    }
    const auto session = *opened.GetValue();
    mapweaver::WmsConnectionSpec connection;
    connection.url = arguments[1];
    connection.allowHttp = true; // 本示例只访问调用者明确给出的入口；不自动改写或回退协议。
    const auto started = session->DiscoverWms(connection);
    if (!ReportStatus(started.GetStatus()))
    {
        return 4;
    }
    const auto discovered = Await(*started.GetValue()).GetWmsSource();
    if (!ReportStatus(discovered.GetStatus()))
    {
        return 4;
    }
    const auto source = *discovered.GetValue();
    if (arguments.size() == 2)
    {
        for (const auto& layer : source->GetLayers())
        {
            std::cout << "Layer " << layer.layerId << " parent=" << layer.parentLayerId << " Name=" << layer.name << " Title=" << layer.title << '\n';
            ReportStatus(layer.metadataStatus);
            std::cout << "  Style: service default (empty STYLES)\n";
            for (const auto& style : layer.styles)
            {
                std::cout << "  Style: " << style.name << '\n';
            }
            for (const auto& identifier : layer.GetCrsIdentifiers())
            {
                std::cout << "  CRS: " << identifier << '\n';
            }
        }
        for (const auto& format : source->GetFormats())
        {
            std::cout << "GetMap format: " << format << '\n';
        }
        std::cout << "Capability diagnostics: " << source->GetDiagnostics().size() << '\n';
        return 0;
    }
    mapweaver::WmsLayerSelection selection;
    selection.source = source;
    for (const auto& layer : source->GetLayers())
    {
        if (!layer.name.empty() && layer.name == arguments[2])
        {
            if (selection.layerId)
            {
                std::cerr << "Layer Name is ambiguous; use explicit snapshot layerId in your application.\n";
                return 5;
            }
            selection.layerId = layer.layerId;
        }
    }
    selection.styleName = arguments[3];
    selection.styleKind = selection.styleName.empty() ? mapweaver::WmsStyleKind::ServiceDefault : mapweaver::WmsStyleKind::Named;
    selection.format = arguments[4];
    selection.crsIdentifier = arguments[5];
    const auto layer = runtime->CreateLayerSource(selection);
    if (!ReportStatus(layer.GetStatus()))
    {
        return 5;
    }
    mapweaver::SceneSpec scene;
    scene.view.crs = (*layer.GetValue())->GetCrs();
    const auto mapping = scene.view.crs->GetDefaultDisplayMapping();
    if (!ReportStatus(mapping.GetStatus()))
    {
        return 6;
    }
    scene.view.displayMapping = *mapping.GetValue();
    std::array<double, 4> bounds{};
    for (std::size_t index = 0; index < bounds.size(); index++)
    {
        if (!ReadNumber(arguments[index + 6], bounds[index]))
        {
            std::cerr << "Bounds must contain finite decimal values.\n";
            return 6;
        }
    }
    if (bounds[0] >= bounds[2] || bounds[1] >= bounds[3] || !ReadSize(arguments[10], scene.view.grid.numColumns) || !ReadSize(arguments[11], scene.view.grid.numRows))
    {
        std::cerr << "Bounds or positive integer pixel dimensions are invalid.\n";
        return 6;
    }
    scene.view.grid.transform = {{bounds[0], (bounds[2] - bounds[0]) / scene.view.grid.numColumns, 0.0, bounds[3], 0.0, (bounds[1] - bounds[3]) / scene.view.grid.numRows}};
    scene.layers.push_back({*layer.GetValue(), true});
    scene.outputs.rgbaFloat32 = true;
    scene.outputs.whiteBackground = true;
    for (int index = 0; index < 2; index++)
    {
        const auto applied = index == 0 ? session->ApplyScene(scene) : session->Refresh();
        if (!ReportStatus(applied.GetStatus()))
        {
            return 7;
        }
        const auto outcome = Await(*applied.GetValue());
        const auto frameResult = outcome.GetFrame();
        ReportStatus(outcome.GetCompletionStatus());
        if (!ReportStatus(frameResult.GetStatus()))
        {
            return 7;
        }
        const auto frame = *frameResult.GetValue();
        const auto& metadata = frame->GetMetadata();
        std::cout << "Frame generation=" << metadata.generation << " task=" << metadata.taskId << " completeness=" << static_cast<int>(metadata.completeness) << " dimensions=" << metadata.view.grid.numColumns << 'x' << metadata.view.grid.numRows << '\n';
        if (!ShowPixels("RGBA8", frame->GetPixels(mapweaver::PixelFormat::Rgba8Srgb)) || !ShowPixels("White", frame->GetWhiteBackgroundPixels()))
        {
            return 7;
        }
    }
    return 0;
}
} // namespace

#ifdef _WIN32
int wmain(const int numArguments, wchar_t* arguments[])
{
    std::vector<std::string> input;
    for (int index = 1; index < numArguments; index++)
    {
        const auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arguments[index], -1, nullptr, 0, nullptr, nullptr);
        if (size <= 0)
        {
            return 2;
        }
        std::string text(static_cast<std::size_t>(size), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arguments[index], -1, &text[0], size, nullptr, nullptr) != size)
        {
            return 2;
        }
        text.pop_back();
        input.push_back(std::move(text));
    }
    return Run(input);
}
#else
int main(const int numArguments, char* arguments[])
{
    return Run(std::vector<std::string>(arguments + 1, arguments + numArguments));
}
#endif
