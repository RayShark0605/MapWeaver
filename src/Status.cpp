#include <mapweaver/Status.h>

#include <utility>

namespace mapweaver
{
Status::Status(const StatusCode statusCode, const OperationStage operationStage, std::string diagnostic) noexcept : statusCode(statusCode), operationStage(operationStage), diagnostic(std::move(diagnostic))
{
}

Status Status::Ok() noexcept
{
    return Status(StatusCode::Ok, OperationStage::None, std::string());
}

Status Status::Error(const StatusCode statusCode, const OperationStage operationStage, std::string diagnostic)
{
    if (statusCode == StatusCode::Ok)
    {
        return Status(StatusCode::InvalidArgument, OperationStage::Validation, "Invalid status");
    }
    return Status(statusCode, operationStage, std::move(diagnostic));
}

bool Status::IsSuccess() const noexcept
{
    return statusCode == StatusCode::Ok;
}

StatusCode Status::GetCode() const noexcept
{
    return statusCode;
}

OperationStage Status::GetStage() const noexcept
{
    return operationStage;
}

const std::string& Status::GetDiagnostic() const noexcept
{
    return diagnostic;
}
}
