#include "CrossingObservation.h"
#include <cstring>
#include <stdexcept>

namespace
{
void ThrowPrivateOwnedError(const char* message)
{
    throw std::runtime_error(message);
}
}

std::uint32_t OperationFixtureCatchHostErrorByValue(void (*callback)(const char*), const char* message) noexcept
{
    try
    {
        callback(message);
    }
    catch (std::runtime_error error)
    {
        return std::strcmp(error.what(), message) == 0 ? 1 : 0;
    }
    catch (...)
    {
        return 0;
    }
    return 0;
}

std::uint32_t OperationFixtureCatchHostErrorByReference(void (*callback)(const char*), const char* message) noexcept
{
    try
    {
        callback(message);
    }
    catch (const std::runtime_error& error)
    {
        return std::strcmp(error.what(), message) == 0 ? 1 : 0;
    }
    catch (...)
    {
        return 0;
    }
    return 0;
}

std::uint32_t OperationFixtureThrowOwnedErrorToHost(const char* message, std::uint32_t (*catcher)(void (*)(const char*), const char*)) noexcept
{
    try
    {
        return catcher(ThrowPrivateOwnedError, message);
    }
    catch (...)
    {
        return 0;
    }
}
