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

int RunConsumer(const std::string& resourceDirectory)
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
    return 0;
}

#ifdef _WIN32
int wmain(const int numArguments, wchar_t* arguments[])
{
    if (numArguments != 2)
    {
        return 7;
    }
    const auto numBytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arguments[1], -1, nullptr, 0, nullptr, nullptr);
    if (numBytes <= 0)
    {
        return 12;
    }
    std::string resourceDirectory(static_cast<std::size_t>(numBytes), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, arguments[1], -1, &resourceDirectory[0], numBytes, nullptr, nullptr) != numBytes)
    {
        return 12;
    }
    resourceDirectory.pop_back();
    return RunConsumer(resourceDirectory);
}
#else
int main(const int numArguments, char* arguments[])
{
    return numArguments == 2 ? RunConsumer(arguments[1]) : 7;
}
#endif
