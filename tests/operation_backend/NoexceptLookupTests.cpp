#include <proj/coordinatesystem.hpp>
#include <proj/io.hpp>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <windows.h>

static_assert(__cplusplus == 201703L, "This isolated PROJ observation uses the private C++17 language only");

namespace
{
std::atomic<bool> observing{false};
std::size_t numAllocations = 0;
std::size_t failureOrdinal = 0;
bool rejectAll = false;
bool logFrames = false;
bool inObserver = false;

void* Allocate(const std::size_t numBytes)
{
    if (observing.load() && !inObserver)
    {
        inObserver = true;
        numAllocations++;
        const bool rejected = rejectAll || numAllocations == failureOrdinal;
        if (logFrames && (numBytes == 32 || rejected))
        {
            void* frames[24]{};
            const auto numFrames = CaptureStackBackTrace(0, 24, frames, nullptr);
            std::fprintf(stderr, "ALLOC ordinal=%zu bytes=%zu frames=", numAllocations, numBytes);
            for (unsigned short index = 0; index < numFrames; index++)
            {
                std::fprintf(stderr, "%s%p", index == 0 ? "" : ",", frames[index]);
            }
            std::fprintf(stderr, "\n");
            std::fflush(stderr);
        }
        inObserver = false;
        if (rejected)
        {
            std::fprintf(stderr, "DENIED ordinal=%zu bytes=%zu\n", numAllocations, numBytes);
            std::fflush(stderr);
            throw std::bad_alloc();
        }
    }
    void* const result = std::malloc(numBytes == 0 ? 1 : numBytes);
    if (result == nullptr)
    {
        throw std::bad_alloc();
    }
    return result;
}

using osgeo::proj::cs::AxisDirection;
using osgeo::proj::cs::RangeMeaning;

struct AxisCase
{
    const char* name;
    const AxisDirection* expected;
};

// 独立字面量与原常量身份；不从待测registry或候选helper生成预期。
const AxisCase axisCases[] =
{
    {"north", &AxisDirection::NORTH}, {"northNorthEast", &AxisDirection::NORTH_NORTH_EAST},
    {"northEast", &AxisDirection::NORTH_EAST}, {"eastNorthEast", &AxisDirection::EAST_NORTH_EAST},
    {"east", &AxisDirection::EAST}, {"eastSouthEast", &AxisDirection::EAST_SOUTH_EAST},
    {"southEast", &AxisDirection::SOUTH_EAST}, {"southSouthEast", &AxisDirection::SOUTH_SOUTH_EAST},
    {"south", &AxisDirection::SOUTH}, {"southSouthWest", &AxisDirection::SOUTH_SOUTH_WEST},
    {"southWest", &AxisDirection::SOUTH_WEST}, {"westSouthWest", &AxisDirection::WEST_SOUTH_WEST},
    {"west", &AxisDirection::WEST}, {"westNorthWest", &AxisDirection::WEST_NORTH_WEST},
    {"northWest", &AxisDirection::NORTH_WEST}, {"northNorthWest", &AxisDirection::NORTH_NORTH_WEST},
    {"up", &AxisDirection::UP}, {"down", &AxisDirection::DOWN},
    {"geocentricX", &AxisDirection::GEOCENTRIC_X}, {"geocentricY", &AxisDirection::GEOCENTRIC_Y},
    {"geocentricZ", &AxisDirection::GEOCENTRIC_Z}, {"columnPositive", &AxisDirection::COLUMN_POSITIVE},
    {"columnNegative", &AxisDirection::COLUMN_NEGATIVE}, {"rowPositive", &AxisDirection::ROW_POSITIVE},
    {"rowNegative", &AxisDirection::ROW_NEGATIVE}, {"displayRight", &AxisDirection::DISPLAY_RIGHT},
    {"displayLeft", &AxisDirection::DISPLAY_LEFT}, {"displayUp", &AxisDirection::DISPLAY_UP},
    {"displayDown", &AxisDirection::DISPLAY_DOWN}, {"forward", &AxisDirection::FORWARD},
    {"aft", &AxisDirection::AFT}, {"port", &AxisDirection::PORT}, {"starboard", &AxisDirection::STARBOARD},
    {"clockwise", &AxisDirection::CLOCKWISE}, {"counterClockwise", &AxisDirection::COUNTER_CLOCKWISE},
    {"towards", &AxisDirection::TOWARDS}, {"awayFrom", &AxisDirection::AWAY_FROM},
    {"future", &AxisDirection::FUTURE}, {"past", &AxisDirection::PAST}, {"unspecified", &AxisDirection::UNSPECIFIED}
};

template<class Value, class Query>
bool CheckQuery(const std::string& input, const Value* expected, Query query, const bool requireNoHeap)
{
    numAllocations = 0;
    observing.store(true);
    const auto* const actual = query(input);
    observing.store(false);
    if (actual != expected || (requireNoHeap && numAllocations != 0))
    {
        std::fprintf(stderr, "MISMATCH identity=%d allocations=%zu inputBytes=%zu\n", actual == expected ? 1 : 0, numAllocations, input.size());
        return false;
    }
    return true;
}

template<class Value, class Query>
bool CheckAllCases(const char* text, const Value* expected, Query query, const bool requireNoHeap, std::size_t& numCases)
{
    std::string input(text);
    const auto numLetters = input.size();
    if (numLetters > 20)
    {
        return false;
    }
    const auto numMasks = std::size_t(1) << numLetters;
    for (std::size_t mask = 0; mask < numMasks; mask++)
    {
        for (std::size_t index = 0; index < numLetters; index++)
        {
            const auto original = static_cast<unsigned char>(text[index]);
            const auto lower = original >= 'A' && original <= 'Z' ? static_cast<unsigned char>(original + ('a' - 'A')) : original;
            input[index] = static_cast<char>((mask & (std::size_t(1) << index)) != 0 ? lower - ('a' - 'A') : lower);
        }
        if (!CheckQuery(input, expected, query, requireNoHeap))
        {
            return false;
        }
        numCases++;
    }
    return true;
}

bool CheckSemantics(const bool requireNoHeap)
{
    std::size_t numCases = 0;
    for (const auto& entry : axisCases)
    {
        if (!CheckAllCases(entry.name, entry.expected, AxisDirection::valueOf, requireNoHeap, numCases))
        {
            return false;
        }
    }
    if (!CheckAllCases("exact", &RangeMeaning::EXACT, RangeMeaning::valueOf, requireNoHeap, numCases) || !CheckAllCases("wraparound", &RangeMeaning::WRAPAROUND, RangeMeaning::valueOf, requireNoHeap, numCases))
    {
        return false;
    }
    for (const auto& input : {std::string(), std::string(65536, 'X'), std::string("north\0trailer", 13), std::string("counterClockwise\0", 17), std::string("north\xff", 6), std::string("EXACT\0", 6)})
    {
        if (!CheckQuery(input, static_cast<const AxisDirection*>(nullptr), AxisDirection::valueOf, requireNoHeap) || !CheckQuery(input, static_cast<const RangeMeaning*>(nullptr), RangeMeaning::valueOf, requireNoHeap))
        {
            return false;
        }
        numCases += 2;
    }
    std::fprintf(stderr, "SEMANTICS cases=%zu axisConstants=%zu rangeConstants=2\n", numCases, sizeof(axisCases) / sizeof(axisCases[0]));
    return true;
}
}

void* operator new(const std::size_t numBytes)
{
    return Allocate(numBytes);
}
void* operator new[](const std::size_t numBytes)
{
    return Allocate(numBytes);
}
void operator delete(void* const memory) noexcept
{
    std::free(memory);
}
void operator delete[](void* const memory) noexcept
{
    std::free(memory);
}
void operator delete(void* const memory, const std::size_t) noexcept
{
    std::free(memory);
}
void operator delete[](void* const memory, const std::size_t) noexcept
{
    std::free(memory);
}

int main(const int numArguments, char** const arguments)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (numArguments < 2 || numArguments > 3)
    {
        return 9;
    }
    const std::string mode(arguments[1]);
    failureOrdinal = numArguments == 3 ? static_cast<std::size_t>(std::strtoull(arguments[2], nullptr, 10)) : 0;
    rejectAll = mode == "axis-reject" || mode == "range-reject";
    logFrames = mode == "wkt";
    const std::string axis("counterClockwise");
    const std::string unknownRange("invalidLongRangeName");
    const std::string wkt("ENGCRS[\"Local Cartesian\",EDATUM[\"Local datum\"],CS[Cartesian,2],AXIS[\"Angle\",counterClockwise,ORDER[1],LENGTHUNIT[\"metre\",1]],AXIS[\"Distance\",awayFrom,ORDER[2],LENGTHUNIT[\"metre\",1]]]");
    std::fprintf(stderr, "BEGIN mode=%s fail=%zu module=%p\n", mode.c_str(), failureOrdinal, GetModuleHandleW(nullptr));
    std::fflush(stderr);
    try
    {
        bool passed = false;
        if (mode == "semantics" || mode == "semantics-noheap")
        {
            passed = CheckSemantics(mode == "semantics-noheap");
        }
        else if (mode == "axis-noheap" || mode == "axis-reject")
        {
            passed = CheckQuery(axis, &AxisDirection::COUNTER_CLOCKWISE, AxisDirection::valueOf, true);
        }
        else if (mode == "range-noheap" || mode == "range-reject")
        {
            passed = CheckQuery(unknownRange, static_cast<const RangeMeaning*>(nullptr), RangeMeaning::valueOf, true);
        }
        else if (mode == "wkt")
        {
            observing.store(true);
            const auto object = osgeo::proj::io::WKTParser().createFromWKT(wkt);
            observing.store(false);
            passed = object.as_nullable() != nullptr;
        }
        else
        {
            return 9;
        }
        std::fprintf(stderr, "RETURN passed=%d allocations=%zu\n", passed ? 1 : 0, numAllocations);
        return passed ? 0 : 2;
    }
    catch (const std::exception&)
    {
        observing.store(false);
        std::fprintf(stderr, "CAUGHT allocations=%zu\n", numAllocations);
        return 3;
    }
}
