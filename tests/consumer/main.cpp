#include <mapweaver/Result.h>
#include <mapweaver/Runtime.h>
#include <mapweaver/NotificationTicket.h>
#include <mapweaver/CrsSnapshot.h>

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
    if (retainedLayer && (retainedLayer->GetSelection().source->GetLayers()[1].name != "parent" || retainedLayer->GetCrs()->GetKind() != mapweaver::CrsKind::Geographic))
    {
        return 17;
    }
    if (retainedLayer && (retainedLayer->GetSelection().source->GetDiagnostics().size() != 4 || retainedLayer->GetSelection().source->GetLayers()[1].GetCrsIdentifiers().size() != 4))
    {
        return 20;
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
    if (numArguments != 2 && numArguments != 3)
    {
        return 7;
    }
    std::string resourceDirectory;
    std::string url;
    if (!ReadArgument(arguments[1], resourceDirectory) || (numArguments == 3 && !ReadArgument(arguments[2], url)))
    {
        return 12;
    }
    return RunConsumer(resourceDirectory, url);
}
#else
int main(const int numArguments, char* arguments[])
{
    return numArguments == 2 ? RunConsumer(arguments[1]) : numArguments == 3 ? RunConsumer(arguments[1], arguments[2]) : 7;
}
#endif
