#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/ResourceLocations.h>
#include "resources/ResourceBundle.h"
#include "budget/BudgetLedger.h"
#include "resources/Sha256.h"
#include "resources/DatabaseVfs.h"
#include "crs/CrsResolver.h"
#include "../support/CrsFixture.h"
#include <cstdlib>
#include <fstream>
#include <locale>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

using namespace mapweaver;

namespace
{
std::string GetUtf8CaseDirectory()
{
#ifdef _WIN32
    const auto numCharacters = GetEnvironmentVariableW(L"MAPWEAVER_RESOURCE_CASE_DIRECTORY", nullptr, 0);
    REQUIRE(numCharacters > 0);
    std::wstring value(numCharacters, L'\0');
    REQUIRE(GetEnvironmentVariableW(L"MAPWEAVER_RESOURCE_CASE_DIRECTORY", &value[0], numCharacters) > 0);
    const auto numBytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(numBytes), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.c_str(), -1, &result[0], numBytes, nullptr, nullptr);
    result.pop_back();
    return result;
#else
    const char* value = std::getenv("MAPWEAVER_RESOURCE_CASE_DIRECTORY");
    REQUIRE(value != nullptr);
    return value;
#endif
}
} // namespace

TEST_CASE("MissingResourceDoesNotSearchEnvironment")
{
    detail::BudgetLedger ledger(1024 * 1024);
    const auto opened = detail::ResourceBundle::Open(ResourceLocations(), ledger);
    CHECK_FALSE(opened.IsSuccess());
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("FixedCrsResourcesIgnoreHostDigitGrouping")
{
    struct GroupedDigits final : std::numpunct<char>
    {
        std::string do_grouping() const override
        {
            return "\3";
        }
    };
    struct LocaleGuard
    {
        const std::locale original;
        ~LocaleGuard()
        {
            std::locale::global(original);
        }
    };
    const LocaleGuard guard{std::locale()};
    std::locale::global(std::locale(guard.original, new GroupedDigits));
    mapweaver_test::CrsFixture fixture;
    const auto crs = fixture.Resolve({CrsDialect::Authority, "EPSG:4326"});
    REQUIRE(crs->GetAxes().size() == 2);
    CHECK(crs->GetAxes().front().direction == "north");
}

TEST_CASE("RelativeResourcePathIsNotAnImplicitSearch")
{
    detail::BudgetLedger ledger(64ULL * 1024 * 1024);
    ResourceLocations locations;
    locations.resourceDirectory = ".";
    CHECK(detail::ResourceBundle::Open(locations, ledger).GetStatus().GetCode() == StatusCode::InvalidArgument);
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("CrsBackendDoesNotOutliveItsBudget")
{
    detail::BudgetLedger ledger(512ULL * 1024 * 1024);
    ResourceLocations locations;
    locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
    const detail::WorkContext work{std::make_shared<detail::StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(10)};
    const auto before = sqlite3_memory_used();
    std::shared_ptr<const CrsSnapshot> held;
    {
        const auto result = detail::CrsResolver::Resolve({CrsDialect::Authority, "EPSG:4326"}, locations, ledger, std::make_shared<const int>(0), work);
        REQUIRE(result.IsSuccess());
        held = *result.GetValue();
        CHECK(ledger.GetUsedBytes() > 0);
        CHECK(ledger.GetUsedBytes() < 1024 * 1024);
    }
    CHECK(sqlite3_memory_used() == before);
    CHECK(held->GetAxes()[0].direction == "north");
    held.reset();
    CHECK(ledger.GetUsedBytes() == 0);
}

TEST_CASE("NativeWorkReservationFailureReturnsAllOwnedBytes")
{
    detail::BudgetLedger ledger(16ULL * 1024 * 1024);
    ResourceLocations locations;
    locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
    const detail::WorkContext work{std::make_shared<detail::StopRecord>(), std::chrono::steady_clock::now() + std::chrono::seconds(10)};
    const auto result = detail::CrsResolver::Resolve({CrsDialect::Authority, "EPSG:4326"}, locations, ledger, std::make_shared<const int>(0), work);
    CHECK_FALSE(result.IsSuccess());
    CHECK(result.GetStatus().GetCode() == StatusCode::ResourceExhausted);
    CHECK(ledger.GetUsedBytes() == 0);
    CHECK(sqlite3_memory_used() == 0);
}

TEST_CASE("VerifiedDatabaseVfsDeniesOtherFilesAndWrites")
{
    detail::BudgetLedger ledger(64ULL * 1024 * 1024);
    ResourceLocations locations;
    locations.resourceDirectory = MAPWEAVER_TEST_RESOURCES;
    const auto opened = detail::ResourceBundle::Open(locations, ledger);
    REQUIRE(opened.IsSuccess());
    detail::DatabaseVfs vfs(*opened.GetValue());
    REQUIRE(vfs.IsRegistered());
    sqlite3* database = nullptr;
    CHECK(sqlite3_open_v2("not-the-verified-database", &database, SQLITE_OPEN_READONLY, vfs.GetName()) != SQLITE_OK);
    if (database != nullptr)
    {
        sqlite3_close(database);
    }
    database = nullptr;
    REQUIRE(sqlite3_open_v2("mapweaver-proj.db", &database, SQLITE_OPEN_READONLY, vfs.GetName()) == SQLITE_OK);
    const auto databaseOwner = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>(database, sqlite3_close);
    CHECK(sqlite3_exec(database, "CREATE TABLE forbidden(value)", nullptr, nullptr, nullptr) == SQLITE_READONLY);
    sqlite3_stmt* statement = nullptr;
    REQUIRE(sqlite3_prepare_v2(database, "SELECT value FROM metadata WHERE key='PROJ.VERSION'", -1, &statement, nullptr) == SQLITE_OK);
    const auto statementOwner = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>(statement, sqlite3_finalize);
    REQUIRE(sqlite3_step(statement) == SQLITE_ROW);
    CHECK(std::string(reinterpret_cast<const char*>(sqlite3_column_text(statement, 0))) == "9.9.0");
}

TEST_CASE("Sha256KnownVectors")
{
    detail::Sha256 empty;
    CHECK(empty.Finish() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    detail::Sha256 digest;
    const std::string input = "abc";
    digest.Update(reinterpret_cast<const unsigned char*>(input.data()), 1);
    digest.Update(reinterpret_cast<const unsigned char*>(input.data() + 1), 2);
    CHECK(digest.Finish() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    detail::Sha256 multipleBlocks;
    const std::string longInput = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    multipleBlocks.Update(reinterpret_cast<const unsigned char*>(longInput.data()), longInput.size());
    CHECK(multipleBlocks.Finish() == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

TEST_CASE("ControlledResourceIntegrityAndUnicode")
{
#ifdef _WIN32
    std::array<char, 32> scenarioBuffer{};
    const auto numCharacters = GetEnvironmentVariableA("MAPWEAVER_RESOURCE_CASE", scenarioBuffer.data(), static_cast<DWORD>(scenarioBuffer.size()));
    REQUIRE(numCharacters > 0);
    REQUIRE(numCharacters < scenarioBuffer.size());
    const char* scenario = scenarioBuffer.data();
#else
    const char* scenario = std::getenv("MAPWEAVER_RESOURCE_CASE");
#endif
    REQUIRE(scenario != nullptr);
    detail::BudgetLedger ledger(64ULL * 1024 * 1024);
    ResourceLocations locations;
    locations.resourceDirectory = GetUtf8CaseDirectory();
    auto result = detail::ResourceBundle::Open(locations, ledger);
    const std::string scenarioName(scenario);
    if (scenarioName == "corrupt" || scenarioName == "manifest" || scenarioName == "missing")
    {
        CHECK_FALSE(result.IsSuccess());
        CHECK(result.GetStatus().GetCode() == (scenarioName == "missing" ? StatusCode::MissingResource : StatusCode::ResourceIntegrityMismatch));
        CHECK(ledger.GetUsedBytes() == 0);
        CHECK(result.GetStatus().GetDiagnostic().find(locations.resourceDirectory) == std::string::npos);
        return;
    }
    REQUIRE(result.IsSuccess());
    const auto bundle = *result.GetValue();
    CHECK(ledger.GetUsedBytes() >= bundle->GetNumDatabaseBytes());
    CHECK(bundle->GetDatabaseBytes()[0] == static_cast<unsigned char>('S'));
    if (scenarioName == "replace")
    {
#ifdef _WIN32
        const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bundle->GetDatabasePath().c_str(), -1, nullptr, 0);
        REQUIRE(count > 0);
        std::wstring path(static_cast<std::size_t>(count), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bundle->GetDatabasePath().c_str(), -1, &path[0], count);
        std::ofstream changed(path.c_str(), std::ios::binary | std::ios::trunc);
#else
        std::ofstream changed(bundle->GetDatabasePath(), std::ios::binary | std::ios::trunc);
#endif
        changed << "replaced-after-verification";
        changed.close();
        CHECK(bundle->GetDatabaseBytes()[0] == static_cast<unsigned char>('S'));
        CHECK_FALSE(detail::ResourceBundle::Open(locations, ledger).IsSuccess());
        detail::DatabaseVfs vfs(bundle);
        sqlite3* database = nullptr;
        REQUIRE(sqlite3_open_v2("mapweaver-proj.db", &database, SQLITE_OPEN_READONLY, vfs.GetName()) == SQLITE_OK);
        const auto owner = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>(database, sqlite3_close);
        CHECK(sqlite3_exec(database, "SELECT count(*) FROM metadata", nullptr, nullptr, nullptr) == SQLITE_OK);
    }
}
