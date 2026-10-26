#include "ErrorStateFixture.h"

using mapweaver::detail::OperationStatus;
using mapweaver_operation_test::ErrorStateObservation;

static_assert(__cplusplus == 201703L, "The native error-state fixture requires C++17");

OperationStatus OperationErrorStateFixtureRun(const std::int32_t value, void* userData, ErrorStateObservation* output) noexcept
{
    if (output == nullptr)
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    ErrorStateObservation candidate{};
    auto status = MapWeaverOperationReadErrno(&candidate.before);
    if (status == OperationStatus::Ok)
    {
        status = MapWeaverOperationWriteErrno(value);
    }
    if (status == OperationStatus::Ok)
    {
        status = OperationErrorStateFixturePause(userData);
    }
    if (status == OperationStatus::Ok)
    {
        status = MapWeaverOperationReadErrno(&candidate.after);
    }
    if (status == OperationStatus::Ok)
    {
        status = MapWeaverOperationCheckStop();
    }
    if (status == OperationStatus::Ok)
    {
        *output = candidate;
    }
    return status;
}
