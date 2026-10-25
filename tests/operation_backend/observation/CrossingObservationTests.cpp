#include <catch2/catch_amalgamated.hpp>
#include "CrossingObservation.h"
#include "warp/OperationMemory.h"
#include <cstring>
#include <stdexcept>
#include <string>

using namespace mapweaver::detail;
static_assert(__cplusplus == 201402L, "The observation host remains C++14");

namespace
{
void ThrowHostOwnedError(const char* message)
{
    throw std::runtime_error(message);
}

std::uint32_t CatchPrivateOwnedErrorByValue(void (*callback)(const char*), const char* message)
{
    try
    {
        callback(message);
    }
    catch (std::runtime_error error)
    {
        return std::strcmp(error.what(), message) == 0 ? 1 : 0;
    }
    return 0;
}

std::uint32_t CatchPrivateOwnedErrorByReference(void (*callback)(const char*), const char* message)
{
    try
    {
        callback(message);
    }
    catch (const std::runtime_error& error)
    {
        return std::strcmp(error.what(), message) == 0 ? 1 : 0;
    }
    return 0;
}
}

TEST_CASE("OwnedStandardExceptionValueCatchKeepsAllocatorPairing")
{
    const std::string message(8192, 'e');
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    OperationScope scope(domain.GetProvider(), {});
    SECTION("host-to-private")
    {
        CHECK(OperationFixtureCatchHostErrorByValue(ThrowHostOwnedError, message.c_str()) == 1);
    }
    SECTION("private-to-host")
    {
        CHECK(OperationFixtureThrowOwnedErrorToHost(message.c_str(), CatchPrivateOwnedErrorByValue) == 1);
    }
    CHECK(scope.GetStatus() == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("OwnedStandardExceptionReferenceCatchKeepsAllocatorPairing")
{
    const std::string message(8192, 'e');
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    OperationScope scope(domain.GetProvider(), {});
    CHECK(OperationFixtureCatchHostErrorByReference(ThrowHostOwnedError, message.c_str()) == 1);
    CHECK(OperationFixtureThrowOwnedErrorToHost(message.c_str(), CatchPrivateOwnedErrorByReference) == 1);
    CHECK(scope.GetStatus() == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == before);
}
