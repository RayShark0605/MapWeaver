#include <mapweaver/Result.h>
#include <mapweaver/Runtime.h>
#include <mapweaver/NotificationTicket.h>

#include <chrono>
#include <thread>

#if defined(_MSVC_LANG)
static_assert(_MSVC_LANG == 201402L, "The consumer must actually compile as C++14.");
#else
static_assert(__cplusplus == 201402L, "The consumer must actually compile as C++14.");
#endif

int main()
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
    const auto created = mapweaver::Runtime::Create(mapweaver::RuntimeOptions());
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
    return 0;
}
