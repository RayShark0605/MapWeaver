#include <catch2/catch_amalgamated.hpp>
#include "warp/OperationMemory.h"
#include "warp/native/OperationText.h"
#include "../warp_kernel/support/NewObserver.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cfenv>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <thread>

using namespace mapweaver::detail;
static_assert(__cplusplus == 201402L, "The text caller must remain an actual C++14 consumer");

namespace
{
std::uint64_t GetTextDoubleBits(const double value)
{
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

struct TextRoundingRestore
{
    const int original = std::fegetround();
    ~TextRoundingRestore()
    {
        std::fesetround(original);
    }
};

struct TextProvider
{
    OperationMemoryProvider original;
    const BudgetLedger* ledger;
    std::size_t numAllocations = 0;
    std::size_t numFrees = 0;
    std::size_t peakObserved = 0;
    bool deny = false;
    OperationStatus stopOnFree = OperationStatus::Ok;

    static void* Allocate(void* userData, const std::size_t numBytes, const std::size_t alignment) noexcept
    {
        auto& provider = *static_cast<TextProvider*>(userData);
        provider.numAllocations++;
        if (provider.deny)
        {
            return nullptr;
        }
        const bool observing = mapweaver_kernel_test::PauseCppAllocationObservation();
        void* const memory = provider.original.allocate(provider.original.userData, numBytes, alignment);
        mapweaver_kernel_test::RestoreCppAllocationObservation(observing);
        provider.peakObserved = std::max(provider.peakObserved, provider.ledger->GetUsedBytes());
        return memory;
    }
    static void Free(void* userData, void* memory) noexcept
    {
        auto& provider = *static_cast<TextProvider*>(userData);
        provider.numFrees++;
        provider.original.free(provider.original.userData, memory);
        if (provider.stopOnFree != OperationStatus::Ok)
        {
            MapWeaverOperationFail(provider.stopOnFree);
        }
    }
    static void Retain(void* userData) noexcept
    {
        const auto& provider = *static_cast<TextProvider*>(userData);
        provider.original.retain(provider.original.userData);
    }
    static void Release(void* userData) noexcept
    {
        const auto& provider = *static_cast<TextProvider*>(userData);
        provider.original.release(provider.original.userData);
    }
    OperationMemoryProvider GetProvider() noexcept
    {
        return {this, Allocate, Free, Retain, Release};
    }
};

struct TextStop
{
    std::size_t numChecks = 0;
    std::size_t stopAt = 0;
    static OperationStatus Check(void* userData) noexcept
    {
        auto& stop = *static_cast<TextStop*>(userData);
        stop.numChecks++;
        return stop.stopAt != 0 && stop.numChecks >= stop.stopAt ? OperationStatus::Canceled : OperationStatus::Ok;
    }
};
}

TEST_CASE("SlowNumericGrammarKeepsPlusWhitespaceAndTailRules")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    struct ParseCase
    {
        const char* text;
        std::size_t size;
        bool valid;
        std::uint64_t bits;
    };
    const ParseCase cases[] =
    {
        {" +1.25e+02", 10, true, 0x405f400000000000ULL}, {"\t-1e-3", 6, true, 0xbf50624dd2f1a9fcULL},
        {"1e+0 ", 5, false, 0}, {"1e+0\t", 5, false, 0}, {"+-1e0", 5, false, 0},
        {"nan", 3, false, 0}, {"inf", 3, false, 0}, {"0x1p+0", 6, true, 0x3ff0000000000000ULL},
        {"-0.00000000000000", 17, true, 0x8000000000000000ULL}, {"1.0e0\0", 6, false, 0},
        {"4.9406564584124654e-324", 23, true, 1}, {"2.4703282292062327e-324", 23, false, 0},
        {"1e-999", 6, false, 0}, {"1e309", 5, false, 0}, {"", 0, false, 0}
    };
    TextRoundingRestore restore;
    REQUIRE(std::fesetround(FE_TONEAREST) == 0);
    for (const auto& entry : cases)
    {
        OperationScope scope(domain.GetProvider(), {});
        double value = 7;
        bool valid = true;
        REQUIRE(ParseOperationSlowDouble(entry.text, entry.size, &value, &valid) == OperationStatus::Ok);
        CHECK(valid == entry.valid);
        CHECK(GetTextDoubleBits(value) == entry.bits);
        CHECK(ledger.GetUsedBytes() == before);
    }
}

TEST_CASE("PrecisionFifteenFallbackRemainsEquivalent")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    TextRoundingRestore restore;
    REQUIRE(std::fesetround(FE_TONEAREST) == 0);
    OperationScope scope(domain.GetProvider(), {});
    struct FormatCase
    {
        double value;
        int precision;
        const char* expected;
    };
    const FormatCase cases[] =
    {
        {1.2345678901234567, -1, "1.23457"}, {1.2345678901234567, 0, "1"},
        {1.2345678901234567, 17, "1.2345678901234567"}, {1.99999999999999, 15, "2"},
        {0.999999999999999, 15, "1"}, {-0.0, 15, "-0"}, {0.125, (std::numeric_limits<int>::max)(), "0.125"},
        {std::numeric_limits<double>::infinity(), 15, "inf"}, {std::numeric_limits<double>::quiet_NaN(), 15, "nan"}
    };
    for (const auto& entry : cases)
    {
        char buffer[128]{};
        std::size_t numBytes = 99;
        REQUIRE(FormatOperationDouble(entry.value, entry.precision, buffer, sizeof(buffer), &numBytes) == OperationStatus::Ok);
        CHECK(std::string(buffer) == entry.expected);
        CHECK(numBytes == std::strlen(entry.expected));
    }
    char buffer[32]{};
    std::size_t numBytes = 0;
    REQUIRE(FormatOperationInteger((std::numeric_limits<int>::min)(), buffer, sizeof(buffer), &numBytes) == OperationStatus::Ok);
    CHECK(std::string(buffer) == "-2147483648");
}

TEST_CASE("SlowNumericExponentCancellationKeepsOriginalValue")
{
    const BudgetLedger ledger(131072);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    const std::string inputs[] =
    {
        " 0." + std::string(6000, '0') + "1e6001", " 1" + std::string(6000, '0') + "e-6000",
        " 0x0." + std::string(2000, '0') + "1p8004", " 0x1" + std::string(2000, '0') + "p-8000"
    };
    TextRoundingRestore restore;
    for (const int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO})
    {
        REQUIRE(std::fesetround(mode) == 0);
        for (const auto& input : inputs)
        {
            OperationScope scope(domain.GetProvider(), {});
            double value = 7;
            bool valid = false;
            REQUIRE(ParseOperationSlowDouble(input.data(), input.size(), &value, &valid) == OperationStatus::Ok);
            CHECK(valid);
            CHECK(GetTextDoubleBits(value) == 0x3ff0000000000000ULL);
            CHECK(ledger.GetUsedBytes() == before);
            CHECK(std::fegetround() == mode);
        }
    }
}

TEST_CASE("DirectedRoundingKeepsOriginalTextAndBits")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    TextRoundingRestore restore;
    struct RoundingCase
    {
        int mode;
        std::uint64_t positiveBits;
        const char* positiveText;
        const char* negativeText;
    };
    const RoundingCase cases[] =
    {
        {FE_TONEAREST, 0x3fb999999999999aULL, "1.2", "-1.2"},
        {FE_DOWNWARD, 0x3fb9999999999999ULL, "1.2", "-1.3"},
        {FE_UPWARD, 0x3fb999999999999aULL, "1.3", "-1.2"},
        {FE_TOWARDZERO, 0x3fb9999999999999ULL, "1.2", "-1.2"}
    };
    for (const auto& entry : cases)
    {
        REQUIRE(std::fesetround(entry.mode) == 0);
        OperationScope scope(domain.GetProvider(), {});
        const char* const text = "0.1000000000000000000";
        double value = 7;
        bool valid = false;
        REQUIRE(ParseOperationSlowDouble(text, std::strlen(text), &value, &valid) == OperationStatus::Ok);
        CHECK(valid);
        CHECK(GetTextDoubleBits(value) == entry.positiveBits);
        for (const bool negative : {false, true})
        {
            char buffer[32]{};
            std::size_t numBytes = 0;
            REQUIRE(FormatOperationDouble(negative ? -1.2345678901234567 : 1.2345678901234567, 2, buffer, sizeof(buffer), &numBytes) == OperationStatus::Ok);
            CHECK(std::string(buffer) == (negative ? entry.negativeText : entry.positiveText));
            CHECK(std::fegetround() == entry.mode);
        }
    }
}

TEST_CASE("SlowNumericCrtErrorsPreserveCallerErrno")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const int originalErrno = errno;
    for (const char* const input : {"1.25e2", "1e309", "1e-999", "1e+0 ", "0x1p-99999"})
    {
        OperationScope scope(domain.GetProvider(), {});
        double value = 7;
        bool valid = false;
        errno = EDOM;
        const auto status = ParseOperationSlowDouble(input, std::strlen(input), &value, &valid);
        const int observedErrno = errno;
        errno = originalErrno;
        CHECK(status == OperationStatus::Ok);
        CHECK(observedErrno == EDOM);
        CHECK(valid == (std::strcmp(input, "1.25e2") == 0));
        CHECK(value == (valid ? 125 : 0));
    }
}

TEST_CASE("SlowNumericExtremeRoundingKeepsOriginalRangePolicy")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    TextRoundingRestore restore;
    struct ParseCase
    {
        const char* input;
        int mode;
        bool valid;
        std::uint64_t bits;
    };
    const ParseCase cases[] =
    {
        {"1e-340", FE_UPWARD, false, 0}, {"-1e-340", FE_DOWNWARD, false, 0},
        {"0x1p-1100", FE_UPWARD, true, 1}, {"-0x1p-1100", FE_DOWNWARD, true, 0x8000000000000001ULL},
        {"0x1p-1138", FE_UPWARD, false, 0}, {"0x1p-1137", FE_UPWARD, true, 1},
        {"0x10000000000000p-1160", FE_UPWARD, true, 1},
        {"0xffffffffffffff1p-1082", FE_TONEAREST, true, 0x0030000000000000ULL},
        {"-0xffffffffffffff1p-1082", FE_DOWNWARD, true, 0x8030000000000000ULL},
        {"0x1fffffffffffffp-1075", FE_UPWARD, true, 0},
        {"1.00000000000000001", FE_UPWARD, true, 0x3ff0000000000000ULL},
        {"-1.00000000000000001", FE_DOWNWARD, true, 0xbff0000000000000ULL},
        {"1.0000000000000001", FE_UPWARD, true, 0x3ff0000000000001ULL},
        {"-1.5", FE_DOWNWARD, true, 0xbff8000000000001ULL},
        {"0.5", FE_UPWARD, true, 0x3fe0000000000001ULL},
        {"0x1fffffffffffff8p967", FE_TOWARDZERO, true, 0x7fefffffffffffffULL},
        {"0x1fffffffffffff8p967", FE_TONEAREST, false, 0},
        {"0x1p1024", FE_TOWARDZERO, false, 0}
    };
    for (const auto& entry : cases)
    {
        CAPTURE(entry.input, entry.mode);
        REQUIRE(std::fesetround(entry.mode) == 0);
        OperationScope scope(domain.GetProvider(), {});
        double value = 7;
        bool valid = false;
        REQUIRE(ParseOperationSlowDouble(entry.input, std::strlen(entry.input), &value, &valid) == OperationStatus::Ok);
        CHECK(valid == entry.valid);
        CHECK(GetTextDoubleBits(value) == entry.bits);
        CHECK(std::fegetround() == entry.mode);
    }
}

TEST_CASE("TextFailureNeverPublishesPartialOutput")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    TextProvider provider{domain.GetProvider(), &ledger};
    provider.deny = true;
    {
        OperationScope scope(provider.GetProvider(), {});
        double value = 7;
        bool valid = true;
        CHECK(ParseOperationSlowDouble("1.25e02", 7, &value, &valid) == OperationStatus::ResourceExhausted);
        CHECK(value == 7);
        CHECK_FALSE(valid);
        CHECK(scope.GetStatus() == OperationStatus::ResourceExhausted);
    }
    provider.deny = false;
    {
        OperationScope scope(provider.GetProvider(), {});
        char buffer[4] = {'X', 'X', 'X', 'X'};
        std::size_t numBytes = 99;
        CHECK(FormatOperationDouble(12345.0, 15, buffer, sizeof(buffer), &numBytes) == OperationStatus::ResourceExhausted);
        CHECK(numBytes == 0);
        CHECK(std::all_of(buffer, buffer + sizeof(buffer), [](const char character)
        {
            return character == 'X';
        }));
    }
    TextStop baseline;
    const std::string longInput = " 0." + std::string(6000, '0') + "1e6001";
    {
        OperationScope scope(provider.GetProvider(), {&baseline, TextStop::Check});
        double value = 0;
        bool valid = false;
        REQUIRE(ParseOperationSlowDouble(longInput.data(), longInput.size(), &value, &valid) == OperationStatus::Ok);
        REQUIRE(valid);
        REQUIRE(value == 1);
    }
    for (std::size_t ordinal = 1; ordinal <= baseline.numChecks; ordinal++)
    {
        TextStop stop;
        stop.stopAt = ordinal;
        OperationScope scope(provider.GetProvider(), {&stop, TextStop::Check});
        double value = 7;
        bool valid = true;
        CHECK(ParseOperationSlowDouble(longInput.data(), longInput.size(), &value, &valid) == OperationStatus::Canceled);
        CHECK(value == 7);
        CHECK_FALSE(valid);
        CHECK(ledger.GetUsedBytes() == before);
    }
}

TEST_CASE("TextScratchCleanupStopPreventsPublication")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    TextProvider provider{domain.GetProvider(), &ledger};
    provider.stopOnFree = OperationStatus::Canceled;
    OperationScope scope(provider.GetProvider(), {});
    double value = 7;
    bool valid = true;
    CHECK(ParseOperationSlowDouble("1.25e2", 6, &value, &valid) == OperationStatus::Canceled);
    CHECK_FALSE(valid);
    CHECK(value == 7);
    CHECK(provider.numAllocations == 1);
    CHECK(provider.numFrees == 1);
    CHECK(ledger.GetUsedBytes() == before);
}

TEST_CASE("NumericComparisonChecksStopInsideBoundedWork")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    const std::string input = "1." + std::string(500, '0') + "1";
    TextRoundingRestore restore;
    REQUIRE(std::fesetround(FE_UPWARD) == 0);
    TextStop baseline;
    {
        OperationScope scope(domain.GetProvider(), {&baseline, TextStop::Check});
        double value = 7;
        bool valid = false;
        REQUIRE(ParseOperationSlowDouble(input.data(), input.size(), &value, &valid) == OperationStatus::Ok);
        REQUIRE(valid);
        REQUIRE(GetTextDoubleBits(value) == 0x3ff0000000000000ULL);
    }
    REQUIRE(baseline.numChecks > 100);
    for (std::size_t ordinal = 1; ordinal <= baseline.numChecks; ordinal++)
    {
        TextStop stop;
        stop.stopAt = ordinal;
        OperationScope scope(domain.GetProvider(), {&stop, TextStop::Check});
        double value = 7;
        bool valid = true;
        REQUIRE(ParseOperationSlowDouble(input.data(), input.size(), &value, &valid) == OperationStatus::Canceled);
        CHECK(value == 7);
        CHECK_FALSE(valid);
        CHECK(scope.GetStatus() == OperationStatus::Canceled);
        CHECK(ledger.GetUsedBytes() == before);
    }
    struct ClockStop
    {
        std::size_t numChecks = 0;
        std::size_t gateOrdinal = 0;
        std::chrono::steady_clock::time_point deadline{};
        bool crossed = false;
        static OperationStatus Check(void* userData) noexcept
        {
            auto& stop = *static_cast<ClockStop*>(userData);
            stop.numChecks++;
            if (stop.numChecks < stop.gateOrdinal)
            {
                return OperationStatus::Ok;
            }
            if (!stop.crossed)
            {
                while (std::chrono::steady_clock::now() < stop.deadline)
                {
                    std::this_thread::yield();
                }
                stop.crossed = true;
            }
            return std::chrono::steady_clock::now() >= stop.deadline ? OperationStatus::DeadlineExceeded : OperationStatus::Ok;
        }
    };
    ClockStop clock;
    clock.gateOrdinal = baseline.numChecks / 2;
    clock.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
    OperationScope scope(domain.GetProvider(), {&clock, ClockStop::Check});
    double value = 7;
    bool valid = true;
    REQUIRE(ParseOperationSlowDouble(input.data(), input.size(), &value, &valid) == OperationStatus::DeadlineExceeded);
    CHECK(clock.crossed);
    CHECK(clock.numChecks >= clock.gateOrdinal);
    CHECK(value == 7);
    CHECK_FALSE(valid);
    CHECK(ledger.GetUsedBytes() == before);
    std::printf("NUMERIC_STOP checked=%zu deadlineGate=%zu crossed=%d qualifier=NotQualified\n", baseline.numChecks, clock.gateOrdinal, clock.crossed ? 1 : 0);
}

TEST_CASE("MissingTextScopeDoesNotAllocateOrModify")
{
    double value = 7;
    bool valid = true;
    CHECK(ParseOperationSlowDouble("1e0", 3, &value, &valid) == OperationStatus::InvalidArgument);
    CHECK(value == 7);
    CHECK_FALSE(valid);
    char buffer[8] = {'X', 'X', 'X', 'X', 'X', 'X', 'X', 'X'};
    std::size_t numBytes = 99;
    CHECK(FormatOperationDouble(1.25, 15, buffer, sizeof(buffer), &numBytes) == OperationStatus::InvalidArgument);
    CHECK(numBytes == 0);
    CHECK(buffer[0] == 'X');
}

TEST_CASE("TextCapacityFailureStillObservesFinalStop")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    TextStop stop;
    stop.stopAt = 2;
    OperationScope scope(domain.GetProvider(), {&stop, TextStop::Check});
    char buffer[4] = {'X', 'X', 'X', 'X'};
    std::size_t numBytes = 99;
    CHECK(FormatOperationDouble(12345.0, 15, buffer, sizeof(buffer), &numBytes) == OperationStatus::Canceled);
    CHECK(scope.GetStatus() == OperationStatus::Canceled);
    CHECK(numBytes == 0);
    CHECK(std::all_of(buffer, buffer + sizeof(buffer), [](const char character)
    {
        return character == 'X';
    }));
}

TEST_CASE("TextScratchIsChargedWithoutHiddenCppOwningCalls")
{
    const BudgetLedger ledger(65536);
    const OperationMemoryDomain domain(ledger);
    const auto before = ledger.GetUsedBytes();
    TextProvider provider{domain.GetProvider(), &ledger};
    const std::string input = std::string(80, '0') + "1.25e+02";
    OperationScope scope(provider.GetProvider(), {});
    double value = 0;
    bool valid = false;
    char buffer[128]{};
    std::size_t numBytes = 0;
    mapweaver_kernel_test::BeginCppAllocationObservation();
    const auto parsed = ParseOperationSlowDouble(input.data(), input.size(), &value, &valid);
    const auto formatted = FormatOperationDouble(1.2345678901234567, 17, buffer, sizeof(buffer), &numBytes);
    const auto observation = mapweaver_kernel_test::EndCppAllocationObservation();
    CHECK(parsed == OperationStatus::Ok);
    CHECK(formatted == OperationStatus::Ok);
    CHECK(valid);
    CHECK(value == 125);
    CHECK(provider.numAllocations == 1);
    CHECK(provider.numFrees == 1);
    CHECK(provider.peakObserved > before);
    CHECK(ledger.GetUsedBytes() == before);
    CHECK(observation.numAllocations == 0);
}
