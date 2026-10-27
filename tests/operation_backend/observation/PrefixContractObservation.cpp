#include <proj.h>
#include <atomic>
#include <cerrno>
#include <cfenv>
#include <clocale>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

double pj_strtod(const char* input, char** end);
double dmstor_ctx(PJ_CONTEXT* context, const char* input, char** end);
void proj_context_errno_set(PJ_CONTEXT* context, int error);

static_assert(__cplusplus == 201402L, "The observation caller must remain C++14");
static_assert(sizeof(double) == sizeof(std::uint64_t), "The observation requires binary64 storage");

namespace
{
constexpr int errorSentinel = 1234;
constexpr std::uint64_t degreeTwelveBits = 0x3fcacee9f37bebd6ULL;
constexpr std::uint64_t degreeTwelveHalfBits = 0x3fcbecde5da115a9ULL;

std::uint64_t GetBits(const double value)
{
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

bool SetNumericLocale(const char* locale)
{
    return _configthreadlocale(_ENABLE_PER_THREAD_LOCALE) != -1 && std::setlocale(LC_NUMERIC, locale) != nullptr;
}

bool CheckPrefix(const char* input, const std::uint64_t expectedBits, const std::ptrdiff_t expectedEnd, const int expectedError = errorSentinel)
{
    char* end = nullptr;
    errno = errorSentinel;
    const double value = pj_strtod(input, &end);
    const int observedError = errno;
    const std::uint64_t bits = GetBits(value);
    const bool correct = bits == expectedBits && end == input + expectedEnd && observedError == expectedError;
    std::printf("PREFIX bits=%016llx end=%lld errno=%d correct=%d\n", static_cast<unsigned long long>(bits), static_cast<long long>(end - input), observedError, correct);
    return correct;
}

bool CheckAngle(PJ_CONTEXT* context, const char* input, const std::uint64_t expectedBits, const std::ptrdiff_t expectedEnd, const int expectedContext = 0)
{
    proj_context_errno_set(context, 0);
    char* end = nullptr;
    errno = errorSentinel;
    const double value = dmstor_ctx(context, input, &end);
    const int observedError = errno;
    const int contextError = proj_context_errno(context);
    const std::uint64_t bits = GetBits(value);
    const bool correct = bits == expectedBits && end == input + expectedEnd && contextError == expectedContext && observedError == (expectedContext ? expectedContext : errorSentinel);
    std::printf("ANGLE bits=%016llx end=%lld errno=%d context=%d correct=%d\n", static_cast<unsigned long long>(bits), static_cast<long long>(end - input), observedError, contextError, correct);
    return correct;
}

bool CheckPrefixEdges()
{
    bool correct = true;
    correct &= CheckPrefix("1.25/2", 0x3ff4000000000000ULL, 4);
    correct &= CheckPrefix(" \t+1.25e2tail", 0x405f400000000000ULL, 9);
    correct &= CheckPrefix("\r\n\v\f1", 0x3ff0000000000000ULL, 5);
    correct &= CheckPrefix("", 0, 0);
    correct &= CheckPrefix(" +", 0, 0);
    correct &= CheckPrefix(".", 0, 0);
    correct &= CheckPrefix("1e+", 0x3ff0000000000000ULL, 1);
    correct &= CheckPrefix("0x", 0, 1);
    correct &= CheckPrefix("0x1p+", 0x3ff0000000000000ULL, 3);
    correct &= CheckPrefix("0x.8p+1tail", 0x3ff0000000000000ULL, 7);
    correct &= CheckPrefix("-0tail", 0x8000000000000000ULL, 2);
    correct &= CheckPrefix("nan(payload)", 0x7fffffffffffffffULL, 12);
    correct &= CheckPrefix("nan(snan)", 0x7ff0000000000001ULL, 9);
    correct &= CheckPrefix("nan(ind)", 0xfff8000000000000ULL, 8);
    correct &= CheckPrefix("-infinitytail", 0xfff0000000000000ULL, 9);
    correct &= CheckPrefix("1.25\0unused", 0x3ff4000000000000ULL, 4);
    return correct;
}

bool CheckRangeModes()
{
    const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    const std::uint64_t tenthBits[] = {0x3fb999999999999aULL, 0x3fb9999999999999ULL, 0x3fb999999999999aULL, 0x3fb9999999999999ULL};
    bool correct = true;
    for (std::size_t index = 0; index < 4; index++)
    {
        if (std::fesetround(modes[index]) != 0)
        {
            return false;
        }
        std::printf("ROUNDING index=%zu\n", index);
        correct &= CheckPrefix("0.1", tenthBits[index], 3);
        correct &= CheckPrefix("5e-324", index == 2 ? 2 : 1, 6);
        correct &= CheckPrefix("1e-323", index == 2 ? 3 : 2, 6);
        correct &= CheckPrefix("0x1p-1075", index == 2 ? 1 : 0, 9, index == 2 ? errorSentinel : ERANGE);
        correct &= CheckPrefix("1e-9999", 0, 7, ERANGE);
        correct &= CheckPrefix("1e9999", 0x7ff0000000000000ULL, 6, ERANGE);
        correct &= CheckPrefix("-1e9999", 0xfff0000000000000ULL, 7, ERANGE);
        correct &= CheckPrefix("-0", 0x8000000000000000ULL, 2);
        correct &= std::fegetround() == modes[index];
    }
    return correct;
}

bool CheckAsciiAngles(PJ_CONTEXT* context)
{
    bool correct = true;
    correct &= CheckAngle(context, "12.5d", degreeTwelveHalfBits, 5);
    correct &= CheckAngle(context, "12,5d", degreeTwelveBits, 2);
    correct &= CheckAngle(context, "12.5D", degreeTwelveHalfBits, 5);
    correct &= CheckAngle(context, "12.5r", 0x4029000000000000ULL, 5);
    correct &= CheckPrefix("12.5d", 0x4029000000000000ULL, 4);
    correct &= CheckPrefix("12,5d", 0x4028000000000000ULL, 2);
    return correct;
}

bool CheckAngleEdges(PJ_CONTEXT* context)
{
    bool correct = true;
    correct &= CheckAngle(context, "12d30'15\"", 0x3fcbef40670c0f9dULL, 9);
    correct &= CheckAngle(context, "-12.5dN", degreeTwelveHalfBits, 7);
    correct &= CheckAngle(context, "12.5dS", degreeTwelveHalfBits | 0x8000000000000000ULL, 6);
    correct &= CheckAngle(context, "12.5\xc2\xb0", degreeTwelveHalfBits, 6);
    correct &= CheckAngle(context, "12.5\xb0", degreeTwelveHalfBits, 5);
    correct &= CheckAngle(context, "12d1r", 0x7ff0000000000000ULL, 0, PROJ_ERR_INVALID_OP_ILLEGAL_ARG_VALUE);
    correct &= CheckAngle(context, "12d1d", 0x7ff0000000000000ULL, 0, PROJ_ERR_INVALID_OP_ILLEGAL_ARG_VALUE);
    correct &= CheckAngle(context, "+", 0, 1);
    correct &= CheckAngle(context, "-0", 0x8000000000000000ULL, 2);
    correct &= CheckAngle(context, "nan", 0, 1);
    correct &= CheckAngle(context, "1e", 0x3f91df46a2529d39ULL, 2);
    correct &= CheckAngle(context, "0x1dp0d", 0x3f91df46a2529d39ULL, 4);
    correct &= CheckAngle(context, "12d\n30'", degreeTwelveBits, 3);
    const std::string clipped = std::string(64, '0') + "1d";
    correct &= CheckAngle(context, clipped.c_str(), 0, 63);
    return correct;
}

bool CheckPipeline(PJ_CONTEXT* context)
{
    const char* const definitions[] = {"+proj=merc +ellps=WGS84 +lon_0=12.5d", "+proj=merc +ellps=WGS84 +lon_0=12.5", "+proj=merc +ellps=WGS84 +lon_0=12,5d"};
    const std::uint64_t expectedBits[] = {0x4107c7c8df00caaeULL, 0x4107c7c8df00caaeULL, 0x410e9326d5934db7ULL};
    bool correct = true;
    for (std::size_t index = 0; index < 3; index++)
    {
        PJ* const operation = proj_create(context, definitions[index]);
        if (!operation)
        {
            return false;
        }
        const PJ_COORD input = proj_coord(14.25 * 0.017453292519943295, 34.125 * 0.017453292519943295, 0, 0);
        const PJ_COORD output = proj_trans(operation, PJ_FWD, input);
        const std::uint64_t bits = GetBits(output.xy.x);
        correct &= bits == expectedBits[index] && proj_errno(operation) == 0;
        std::printf("PIPELINE index=%zu xbits=%016llx correct=%d\n", index, static_cast<unsigned long long>(bits), bits == expectedBits[index]);
        proj_destroy(operation);
    }
    return correct;
}

bool CheckThreadIsolation()
{
    std::atomic<int> ready{0};
    std::atomic<bool> start{false};
    std::uint64_t results[2]{};
    bool configured[2]{};
    const auto work = [&](const std::size_t index, const char* locale)
    {
        configured[index] = SetNumericLocale(locale);
        ready.fetch_add(1);
        while (!start.load())
        {
            std::this_thread::yield();
        }
        PJ_CONTEXT* const context = proj_context_create();
        if (context && configured[index])
        {
            results[index] = GetBits(dmstor_ctx(context, "12.5d", nullptr));
        }
        proj_context_destroy(context);
    };
    std::thread first(work, 0, "C");
    std::thread second(work, 1, "French_France.1252");
    while (ready.load() != 2)
    {
        std::this_thread::yield();
    }
    start.store(true);
    first.join();
    second.join();
    const bool correct = configured[0] && configured[1] && results[0] == degreeTwelveHalfBits && results[1] == degreeTwelveHalfBits && std::strcmp(std::localeconv()->decimal_point, ".") == 0;
    std::printf("THREADS first=%016llx second=%016llx correct=%d\n", static_cast<unsigned long long>(results[0]), static_cast<unsigned long long>(results[1]), correct);
    return correct;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc != 2 || !SetNumericLocale("C") || std::fesetround(FE_TONEAREST) != 0)
    {
        return 3;
    }
    const char* const mode = argv[1];
    const bool comma = std::strcmp(mode, "ascii-comma") == 0 || std::strcmp(mode, "pipeline-comma") == 0;
    if (comma && !SetNumericLocale("French_France.1252"))
    {
        return 3;
    }
    PJ_CONTEXT* const context = proj_context_create();
    if (!context)
    {
        return 3;
    }
    bool correct = false;
    if (std::strcmp(mode, "prefix-edges") == 0)
    {
        correct = CheckPrefixEdges();
    }
    else if (std::strcmp(mode, "range-modes") == 0)
    {
        correct = CheckRangeModes();
    }
    else if (std::strcmp(mode, "ascii-c") == 0 || std::strcmp(mode, "ascii-comma") == 0)
    {
        correct = CheckAsciiAngles(context);
    }
    else if (std::strcmp(mode, "angle-edges") == 0)
    {
        correct = CheckAngleEdges(context);
    }
    else if (std::strcmp(mode, "pipeline-c") == 0 || std::strcmp(mode, "pipeline-comma") == 0)
    {
        correct = CheckPipeline(context);
    }
    else if (std::strcmp(mode, "thread-isolation") == 0)
    {
        correct = CheckThreadIsolation();
    }
    proj_context_destroy(context);
    std::printf("PREFIX_CONTRACT correct=%d qualifier=NotQualified\n", correct);
    return correct ? 0 : 2;
}
