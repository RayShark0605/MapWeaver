#include <catch2/catch_amalgamated.hpp>
#include "warp/OperationMemory.h"
#include "warp/native/OperationSqlite.h"
#include "resources/ResourceBundle.h"
#include "support/SqliteProbe.h"
#include "support/MemoryProviderProbe.h"
#include <sqlite3.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

using namespace mapweaver::detail;
static_assert(__cplusplus == 201402L, "The SQLite component caller must remain an actual C++14 consumer");

namespace
{
struct ResourceProbe
{
    BudgetLedger ledger{32 * 1024 * 1024};
    std::shared_ptr<const ResourceBundle> resource;
    std::atomic<int> references{1};

    ResourceProbe()
    {
        mapweaver::ResourceLocations locations;
        locations.resourceDirectory = MAPWEAVER_SQLITE_TEST_RESOURCES;
        const auto opened = ResourceBundle::Open(locations, ledger);
        INFO(opened.GetStatus().GetDiagnostic());
        REQUIRE(opened.IsSuccess());
        resource = *opened.GetValue();
    }

    static void Retain(void* userData) noexcept
    {
        static_cast<ResourceProbe*>(userData)->references.fetch_add(1, std::memory_order_relaxed);
    }

    static void Release(void* userData) noexcept
    {
        auto* const probe = static_cast<ResourceProbe*>(userData);
        if (probe->references.fetch_sub(1, std::memory_order_acq_rel) == 1)
        {
            probe->resource.reset();
        }
    }

    OperationDatabaseInput Input() noexcept
    {
        const auto& bytes = resource->GetDatabaseBytes();
        const auto& identity = resource->GetDatabaseHash();
        return {bytes.data(), bytes.size(), identity.data(), identity.size(), this, Retain, Release};
    }
};

OperationStatus ReturnStop(void* userData) noexcept
{
    return *static_cast<const OperationStatus*>(userData);
}

struct SqlStopProbe
{
    OperationSqliteStepObservation observation{};
    std::size_t numStepChecks = 0;
    bool useDeadline = false;
    std::chrono::steady_clock::time_point deadline{};

    static OperationStatus Check(void* userData) noexcept
    {
        auto& probe = *static_cast<SqlStopProbe*>(userData);
        if (probe.useDeadline && std::chrono::steady_clock::now() >= probe.deadline)
        {
            return OperationStatus::DeadlineExceeded;
        }
        if (!probe.observation.isStepping)
        {
            return OperationStatus::Ok;
        }
        probe.numStepChecks++;
        if (probe.useDeadline)
        {
            return OperationStatus::Ok;
        }
        return probe.numStepChecks >= 100 ? OperationStatus::Canceled : OperationStatus::Ok;
    }
};

struct EpochFreeProbe
{
    OperationMemoryProvider original{};
    void* firstAllocation = nullptr;
    std::mutex gate;
    std::condition_variable changed;
    bool pauseFree = false;
    bool arrived = false;
    bool releaseFree = false;

    static void* Allocate(void* userData, const std::size_t numBytes, const std::size_t alignment) noexcept
    {
        auto& probe = *static_cast<EpochFreeProbe*>(userData);
        void* const result = probe.original.allocate(probe.original.userData, numBytes, alignment);
        if (probe.firstAllocation == nullptr)
        {
            probe.firstAllocation = result;
        }
        return result;
    }

    static void Free(void* userData, void* memory) noexcept
    {
        auto& probe = *static_cast<EpochFreeProbe*>(userData);
        if (probe.pauseFree && memory == probe.firstAllocation)
        {
            std::unique_lock<std::mutex> lock(probe.gate);
            probe.arrived = true;
            probe.changed.notify_all();
            probe.changed.wait(lock, [&]()
            {
                return probe.releaseFree;
            });
        }
        probe.original.free(probe.original.userData, memory);
    }

    static void Retain(void* userData) noexcept
    {
        const auto& probe = *static_cast<const EpochFreeProbe*>(userData);
        probe.original.retain(probe.original.userData);
    }

    static void Release(void* userData) noexcept
    {
        const auto& probe = *static_cast<const EpochFreeProbe*>(userData);
        probe.original.release(probe.original.userData);
    }

    OperationMemoryProvider Provider() noexcept
    {
        return {this, Allocate, Free, Retain, Release};
    }
};
}

TEST_CASE("SqliteColdStartRetiresAndCanRestart")
{
    for (int cycle = 0; cycle < 2; cycle++)
    {
        ResourceProbe resources;
        const BudgetLedger ledger(16 * 1024 * 1024);
        const OperationMemoryDomain domain(ledger);
        const auto baseline = ledger.GetUsedBytes();
        void* database = nullptr;
        {
            OperationScope scope(domain.GetProvider(), {});
            const auto input = resources.Input();
            REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &database, nullptr) == OperationStatus::Ok);
            REQUIRE(database != nullptr);
            CHECK(ledger.GetUsedBytes() > baseline);
            CHECK(resources.references.load() == 2);
            ResourceProbe::Release(&resources);
            REQUIRE(resources.references.load() == 1);
            std::int64_t version = -1;
            CHECK(OperationSqliteProbeQuery(database, "SELECT value FROM metadata WHERE key='DATABASE.LAYOUT.VERSION.MAJOR'", &version) == OperationStatus::Ok);
            CHECK(version == 1);
        }
        OperationDatabaseObservation observation{};
        CHECK(MapWeaverOperationDestroySqliteDatabase(database, &observation) == OperationStatus::Ok);
        CHECK(observation.numOpenedFiles == 1);
        CHECK(observation.numClosedFiles == 1);
        CHECK(observation.numReadCalls != 0);
        CHECK(resources.references.load() == 0);
        CHECK(resources.ledger.GetUsedBytes() == 0);
        CHECK(ledger.GetUsedBytes() == baseline);
    }
}

TEST_CASE("SqliteOsOtherMutexIsRealAndRecursive")
{
    ResourceProbe resources;
    const BudgetLedger ledger(16 * 1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    void* database = nullptr;
    void* mutex = nullptr;
    {
        OperationScope scope(domain.GetProvider(), {});
        const auto input = resources.Input();
        REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &database, nullptr) == OperationStatus::Ok);
        mutex = OperationSqliteProbeMutexCreate();
        REQUIRE(mutex != nullptr);
    }
    OperationSqliteProbeMutexEnter(mutex);
    OperationSqliteProbeMutexEnter(mutex);
    for (int depth = 2; depth > 0; depth--)
    {
        int observed = -1;
        std::thread worker([&]()
        {
            observed = OperationSqliteProbeMutexTry(mutex);
            if (observed == 0)
            {
                OperationSqliteProbeMutexLeave(mutex);
            }
        });
        worker.join();
        CHECK(observed == 5);
        OperationSqliteProbeMutexLeave(mutex);
    }
    int observed = -1;
    std::thread worker([&]()
    {
        observed = OperationSqliteProbeMutexTry(mutex);
        if (observed == 0)
        {
            OperationSqliteProbeMutexLeave(mutex);
        }
    });
    worker.join();
    CHECK(observed == 0);
    OperationSqliteProbeMutexFree(mutex);
    CHECK(MapWeaverOperationDestroySqliteDatabase(database, nullptr) == OperationStatus::Ok);
    CHECK(resources.references.load() == 1);
}

TEST_CASE("SqliteMissingScopeAndInvalidResourceNeverInitialize")
{
    ResourceProbe resources;
    const BudgetLedger ledger(16 * 1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    const auto baseline = ledger.GetUsedBytes();
    void* database = reinterpret_cast<void*>(1);
    const auto input = resources.Input();
    CHECK(MapWeaverOperationCreateSqliteDatabase(&input, &database, nullptr) == OperationStatus::InvalidArgument);
    CHECK(database == nullptr);
    for (int variant = 0; variant < 4; variant++)
    {
        auto changed = input;
        if (variant == 0)
        {
            changed.numBytes--;
        }
        else if (variant == 1)
        {
            changed.identity = "invalid";
            changed.numIdentityBytes = 7;
        }
        else if (variant == 2)
        {
            changed.retain = nullptr;
        }
        else
        {
            changed.owner = nullptr;
        }
        OperationScope scope(domain.GetProvider(), {});
        CHECK(MapWeaverOperationCreateSqliteDatabase(&changed, &database, nullptr) == OperationStatus::InvalidArgument);
        CHECK(database == nullptr);
        CHECK(ledger.GetUsedBytes() == baseline);
        CHECK(resources.references.load() == 1);
    }
}

TEST_CASE("SqliteVoidEnterStillOwnsMutexWhenCanceled")
{
    ResourceProbe resources;
    const BudgetLedger ledger(16 * 1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    void* database = nullptr;
    void* sqliteMutex = nullptr;
    {
        OperationScope scope(domain.GetProvider(), {});
        const auto input = resources.Input();
        REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &database, nullptr) == OperationStatus::Ok);
        sqliteMutex = OperationSqliteProbeMutexCreate();
        REQUIRE(sqliteMutex != nullptr);
    }
    std::mutex gate;
    std::condition_variable changed;
    bool approachingEnter = false;
    bool entered = false;
    bool releaseWorker = false;
    int firstTry = -1;
    auto finalStatus = OperationStatus::Ok;
    OperationSqliteProbeMutexEnter(sqliteMutex);
    std::thread worker([&]()
    {
        auto reason = OperationStatus::Canceled;
        OperationScope scope(domain.GetProvider(), {&reason, ReturnStop});
        firstTry = OperationSqliteProbeMutexTry(sqliteMutex);
        if (firstTry == 0)
        {
            OperationSqliteProbeMutexLeave(sqliteMutex);
        }
        {
            std::lock_guard<std::mutex> lock(gate);
            approachingEnter = true;
        }
        changed.notify_all();
        OperationSqliteProbeMutexEnter(sqliteMutex);
        {
            std::unique_lock<std::mutex> lock(gate);
            entered = true;
            changed.notify_all();
            changed.wait(lock, [&]()
            {
                return releaseWorker;
            });
        }
        finalStatus = MapWeaverOperationCheckStop();
        OperationSqliteProbeMutexLeave(sqliteMutex);
    });
    {
        std::unique_lock<std::mutex> lock(gate);
        changed.wait(lock, [&]()
        {
            return approachingEnter;
        });
    }
    CHECK(firstTry == 5);
    OperationSqliteProbeMutexLeave(sqliteMutex);
    {
        std::unique_lock<std::mutex> lock(gate);
        changed.wait(lock, [&]()
        {
            return entered;
        });
        const auto observed = OperationSqliteProbeMutexTry(sqliteMutex);
        CHECK(observed == 5);
        if (observed == 0)
        {
            OperationSqliteProbeMutexLeave(sqliteMutex);
        }
        releaseWorker = true;
    }
    changed.notify_all();
    worker.join();
    CHECK(finalStatus == OperationStatus::Canceled);
    OperationSqliteProbeMutexFree(sqliteMutex);
    CHECK(MapWeaverOperationDestroySqliteDatabase(database, nullptr) == OperationStatus::Ok);
}

TEST_CASE("SqliteEpochKeepsOriginalLedgerUntilForeignThreadFinalClose")
{
    ResourceProbe resources;
    const BudgetLedger firstLedger(16 * 1024 * 1024);
    const BudgetLedger secondLedger(16 * 1024 * 1024);
    const OperationMemoryDomain second(secondLedger);
    const auto secondBaseline = secondLedger.GetUsedBytes();
    void* firstDatabase = nullptr;
    void* secondDatabase = nullptr;
    auto firstStop = OperationStatus::Ok;
    {
        const OperationMemoryDomain first(firstLedger);
        OperationScope scope(first.GetProvider(), {&firstStop, ReturnStop});
        const auto input = resources.Input();
        REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &firstDatabase, nullptr) == OperationStatus::Ok);
        std::int64_t value = -1;
        REQUIRE(OperationSqliteProbeQuery(firstDatabase, "SELECT count(*) FROM metadata", &value) == OperationStatus::Ok);
        CHECK(value > 0);
    }
    const auto firstOwned = firstLedger.GetUsedBytes();
    REQUIRE(firstOwned > 0);
    firstStop = OperationStatus::Canceled;
    {
        OperationScope scope(second.GetProvider(), {});
        const auto input = resources.Input();
        REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &secondDatabase, nullptr) == OperationStatus::Ok);
        REQUIRE(MapWeaverOperationBorrowSqliteHandle(firstDatabase) != MapWeaverOperationBorrowSqliteHandle(secondDatabase));
        std::int64_t value = -1;
        CHECK(OperationSqliteProbeQuery(secondDatabase, "SELECT count(*) FROM metadata", &value) == OperationStatus::Ok);
        CHECK(value > 0);
    }
    CHECK(firstLedger.GetUsedBytes() == firstOwned);
    ResourceProbe::Release(&resources);
    OperationDatabaseObservation firstObservation{};
    CHECK(MapWeaverOperationDestroySqliteDatabase(firstDatabase, &firstObservation) == OperationStatus::Ok);
    CHECK(firstObservation.numOpenedFiles == 1);
    CHECK(firstObservation.numClosedFiles == 1);
    CHECK(firstLedger.GetUsedBytes() > 0);
    CHECK(firstLedger.GetUsedBytes() < firstOwned);
    CHECK(resources.references.load() == 1);
    const auto originalEpochBytes = firstLedger.GetUsedBytes();
    {
        OperationScope scope(second.GetProvider(), {});
        std::int64_t value = -1;
        CHECK(OperationSqliteProbeQuery(secondDatabase, "SELECT value FROM metadata WHERE key='DATABASE.LAYOUT.VERSION.MAJOR'", &value) == OperationStatus::Ok);
        CHECK(value == 1);
    }
    CHECK(firstLedger.GetUsedBytes() == originalEpochBytes);
    OperationDatabaseObservation secondObservation{};
    auto closed = OperationStatus::NativeFailure;
    std::thread worker([&]()
    {
        closed = MapWeaverOperationDestroySqliteDatabase(secondDatabase, &secondObservation);
    });
    worker.join();
    CHECK(closed == OperationStatus::Ok);
    CHECK(secondObservation.numOpenedFiles == 1);
    CHECK(secondObservation.numClosedFiles == 1);
    CHECK(firstLedger.GetUsedBytes() == 0);
    CHECK(secondLedger.GetUsedBytes() == secondBaseline);
    CHECK(resources.ledger.GetUsedBytes() == 0);
}

TEST_CASE("SqliteEveryObservedAllocationFailureRollsBackAndRetries")
{
    ResourceProbe resources;
    const BudgetLedger ledger(16 * 1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    const auto baseline = ledger.GetUsedBytes();
    constexpr std::size_t numFailureShards = 64;
    char shardText[4]{};
    std::size_t numShardCharacters = 0;
    REQUIRE(getenv_s(&numShardCharacters, shardText, sizeof(shardText), "MAPWEAVER_SQLITE_FAULT_SHARD") == 0);
    REQUIRE(numShardCharacters >= 2);
    char* tail = nullptr;
    const auto shard = static_cast<std::size_t>(std::strtoul(shardText, &tail, 10));
    REQUIRE(*tail == '\0');
    REQUIRE(shard < numFailureShards);
    std::size_t numBaselineAllocations = 0;
    std::size_t numRejectedPoints = 0;
    for (std::size_t ordinal = 0; ordinal <= numBaselineAllocations; ordinal = ordinal == 0 ? shard + 1 : ordinal + numFailureShards)
    {
        INFO("allocation ordinal=" << ordinal);
        mapweaver_operation_test::MemoryProviderProbe provider{domain.GetProvider()};
        provider.failAt = ordinal;
        void* database = nullptr;
        std::int64_t value = -12345;
        auto observed = OperationStatus::NativeFailure;
        {
            OperationScope scope(provider.GetProvider(), {});
            const auto input = resources.Input();
            observed = MapWeaverOperationCreateSqliteDatabase(&input, &database, nullptr);
            if (observed == OperationStatus::Ok)
            {
                observed = OperationSqliteProbeQuery(database, "SELECT value FROM metadata WHERE key='DATABASE.LAYOUT.VERSION.MAJOR'", &value);
            }
        }
        CHECK(MapWeaverOperationDestroySqliteDatabase(database, nullptr) == OperationStatus::Ok);
        CHECK(resources.references.load() == 1);
        REQUIRE(ledger.GetUsedBytes() == baseline);
        if (ordinal == 0)
        {
            REQUIRE(observed == OperationStatus::Ok);
            REQUIRE(value == 1);
            numBaselineAllocations = provider.numAllocations;
            REQUIRE(numBaselineAllocations > 10);
        }
        else
        {
            numRejectedPoints++;
            CHECK(provider.numAllocations >= ordinal);
            CHECK(observed == OperationStatus::ResourceExhausted);
            CHECK(value == -12345);
            void* retry = nullptr;
            {
                OperationScope scope(domain.GetProvider(), {});
                const auto input = resources.Input();
                REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &retry, nullptr) == OperationStatus::Ok);
                REQUIRE(OperationSqliteProbeQuery(retry, "SELECT 7", &value) == OperationStatus::Ok);
                CHECK(value == 7);
            }
            REQUIRE(MapWeaverOperationDestroySqliteDatabase(retry, nullptr) == OperationStatus::Ok);
            REQUIRE(ledger.GetUsedBytes() == baseline);
        }
    }
    std::printf("SQLite fault shard %zu/%zu: baseline=%zu, rejected=%zu\n", shard, numFailureShards, numBaselineAllocations, numRejectedPoints);
}

TEST_CASE("SqliteFinalEpochFreeCannotRetireLedgerEarly")
{
    ResourceProbe resources;
    constexpr std::uint64_t numLimitBytes = 16 * 1024 * 1024;
    BudgetLedger ledger(numLimitBytes);
    EpochFreeProbe probe;
    void* database = nullptr;
    {
        const OperationMemoryDomain domain(ledger);
        probe.original = domain.GetProvider();
        OperationScope scope(probe.Provider(), {});
        const auto input = resources.Input();
        REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &database, nullptr) == OperationStatus::Ok);
    }
    REQUIRE(probe.firstAllocation != nullptr);
    ResourceProbe::Release(&resources);
    probe.pauseFree = true;
    auto observed = OperationStatus::NativeFailure;
    std::thread worker([&]()
    {
        observed = MapWeaverOperationDestroySqliteDatabase(database, nullptr);
    });
    {
        std::unique_lock<std::mutex> lock(probe.gate);
        const bool reached = probe.changed.wait_for(lock, std::chrono::seconds(5), [&]()
        {
            return probe.arrived;
        });
        CHECK(reached);
        if (reached)
        {
            CHECK(ledger.GetUsedBytes() > 0);
            CHECK(resources.ledger.GetUsedBytes() == 0);
            const auto fullBudget = ledger.TryReserve(numLimitBytes);
            CHECK_FALSE(fullBudget.IsSuccess());
        }
        probe.releaseFree = true;
    }
    probe.changed.notify_all();
    worker.join();
    CHECK(observed == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == 0);
    CHECK(resources.references.load() == 0);
}

TEST_CASE("SqliteProgressStopsSqlAndRealDeadlineWithoutPublishing")
{
    ResourceProbe resources;
    const BudgetLedger ledger(16 * 1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    const auto baseline = ledger.GetUsedBytes();
    void* database = nullptr;
    {
        OperationScope scope(domain.GetProvider(), {});
        const auto input = resources.Input();
        REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &database, nullptr) == OperationStatus::Ok);
    }
    for (int variant = 0; variant < 2; variant++)
    {
        SqlStopProbe stop;
        stop.useDeadline = variant != 0;
        stop.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        std::int64_t value = -12345;
        {
            OperationScope scope(domain.GetProvider(), {&stop, SqlStopProbe::Check});
            const auto observed = OperationSqliteProbeQuery(database, "WITH RECURSIVE counter(value) AS (VALUES(0) UNION ALL SELECT value+1 FROM counter WHERE value<1000000000) SELECT sum(value) FROM counter", &value, &stop.observation);
            CHECK(observed == (stop.useDeadline ? OperationStatus::DeadlineExceeded : OperationStatus::Canceled));
            CHECK(scope.GetStatus() == observed);
        }
        CHECK(value == -12345);
        CHECK_FALSE(stop.observation.isStepping);
        CHECK(stop.observation.numVmSteps > 1000);
        CHECK(stop.numStepChecks > 0);
        {
            OperationScope scope(domain.GetProvider(), {});
            CHECK(OperationSqliteProbeQuery(database, "SELECT 9", &value) == OperationStatus::Ok);
            CHECK(value == 9);
        }
    }
    CHECK(MapWeaverOperationDestroySqliteDatabase(database, nullptr) == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == baseline);
}

TEST_CASE("SqlitePrivateVfsDeniesFallbackAndHostSqliteSurvives")
{
    sqlite3* host = nullptr;
    REQUIRE(sqlite3_open_v2(":memory:", &host, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) == SQLITE_OK);
    sqlite3_stmt* hostStatement = nullptr;
    REQUIRE(sqlite3_prepare_v2(host, "SELECT 42", -1, &hostStatement, nullptr) == SQLITE_OK);
    ResourceProbe resources;
    const BudgetLedger ledger(16 * 1024 * 1024);
    const OperationMemoryDomain domain(ledger);
    const auto baseline = ledger.GetUsedBytes();
    void* database = nullptr;
    {
        OperationScope scope(domain.GetProvider(), {});
        const auto input = resources.Input();
        REQUIRE(MapWeaverOperationCreateSqliteDatabase(&input, &database, nullptr) == OperationStatus::Ok);
        OperationSqliteVfsObservation observation{};
        REQUIRE(OperationSqliteProbeVfsDenials(database, &observation) == OperationStatus::Ok);
        CHECK(observation.defaultOpen == SQLITE_CANTOPEN);
        CHECK(observation.unknownVfs == SQLITE_ERROR);
        CHECK(observation.wrongName == SQLITE_CANTOPEN);
        CHECK(observation.writeOpen == SQLITE_CANTOPEN);
        CHECK(observation.attachedOpen == SQLITE_ERROR);
        CHECK(observation.attachedSame == SQLITE_ERROR);
        CHECK(observation.attachedMemory == SQLITE_ERROR);
        CHECK(observation.numDatabases == 1);
        CHECK(observation.writeSql == SQLITE_READONLY);
        CHECK(sqlite3_step(hostStatement) == SQLITE_ROW);
        CHECK(sqlite3_column_int(hostStatement, 0) == 42);
        CHECK(sqlite3_reset(hostStatement) == SQLITE_OK);
    }
    CHECK(MapWeaverOperationDestroySqliteDatabase(database, nullptr) == OperationStatus::Ok);
    CHECK(ledger.GetUsedBytes() == baseline);
    CHECK(sqlite3_step(hostStatement) == SQLITE_ROW);
    CHECK(sqlite3_column_int(hostStatement, 0) == 42);
    CHECK(sqlite3_finalize(hostStatement) == SQLITE_OK);
    CHECK(sqlite3_close(host) == SQLITE_OK);
}
