#include "OperationNumeric.h"
#include <cfenv>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <limits>

static_assert(__cplusplus == 201703L, "The private numeric conversion requires C++17");
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559 && std::numeric_limits<double>::digits == 53, "The numeric conversion requires binary64");

namespace mapweaver
{
namespace detail
{
namespace
{
// 纯整数恒等式：2^1024，以及5^1084 * 10^-1084；不是运行库表或动态缓存。
constexpr char overflowDigits[] = "179769313486231590772930519078902473361797697894230657273430081157732675805500963132708477322407536021120113879871393357658789768814416622492847430639474124377767893424865485276302219601246094119453082952085005768838150682342462881473913110540827237163350510684586298239947245938479716304835356329624224137216";
constexpr char underflowDigits[] = "48248598226684232829743046178537243395025371349055152775936101806706592506856323424345687144691014880839508271039620872160806319370697245742067851172927917785771554022491348098422443082797752158563351429302441282297172852186270425152830506573483730202457970228518722205605280676390484921012795572124676442205765582061584466010280428856685090752485990664172605481416992142766795840730509430012160620815221583469412124937035020659192851906884128126892483086983471598665353777780794294148754218125902176693929375586972768614939548369905686301936809061572094968073988046164530025938327912145844430659508271659889430835792242778820304018602452162607791628302414560115599509117177672507909581681696314815334758230151802394815307994946351755061186850070953369140625";
constexpr std::uint64_t largestFiniteBits = 0x7fefffffffffffffULL;

struct NumberField
{
    const char* digits = nullptr;
    const char* end = nullptr;
    std::size_t numDigits = 0;
    std::size_t numMeaningfulDigits = 0;
    int exponent = 0;
    bool hexadecimal = false;
    bool negative = false;
};

struct DecimalView
{
    const char* digits;
    const char* end;
    int firstExponent;
};

unsigned GetHexDigit(const char character) noexcept
{
    return character >= '0' && character <= '9' ? static_cast<unsigned>(character - '0') : static_cast<unsigned>((character | 32) - 'a' + 10);
}

int GetBitWidth(std::uint64_t value) noexcept
{
    int width = 0;
    while (value != 0)
    {
        width++;
        value >>= 1;
    }
    return width;
}

OperationStatus ReadField(const char* normalized, NumberField& field) noexcept
{
    field.negative = *normalized == '-';
    if (*normalized == '-' || *normalized == '+')
    {
        normalized++;
    }
    field.hexadecimal = normalized[0] == '0' && normalized[1] == 'x';
    if (field.hexadecimal)
    {
        normalized += 2;
    }
    field.digits = normalized;
    const char marker = field.hexadecimal ? 'p' : 'e';
    while (*normalized != '\0' && *normalized != marker)
    {
        if (field.numDigits % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return MapWeaverOperationCheckStop();
        }
        field.numDigits++;
        if (*normalized != '0')
        {
            field.numMeaningfulDigits = field.numDigits;
        }
        normalized++;
    }
    field.end = normalized;
    if (*normalized != '\0')
    {
        normalized++;
        const bool exponentNegative = *normalized == '-';
        if (*normalized == '-' || *normalized == '+')
        {
            normalized++;
        }
        while (*normalized != '\0')
        {
            field.exponent = field.exponent * 10 + (*normalized - '0');
            normalized++;
        }
        if (exponentNegative)
        {
            field.exponent = -field.exponent;
        }
    }
    return MapWeaverOperationCheckStop();
}

OperationStatus ReadExactDecimal(const char* text, const char* end, DecimalView& view) noexcept
{
    const char* first = nullptr;
    const char* coefficientEnd = end;
    int numWholeDigits = 0;
    int numLeadingZeros = 0;
    int exponent = 0;
    bool afterPoint = false;
    for (const char* position = text; position != end; position++)
    {
        if (static_cast<std::size_t>(position - text) % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return MapWeaverOperationCheckStop();
        }
        if (*position == 'e')
        {
            coefficientEnd = position;
            position++;
            const bool negative = *position == '-';
            if (*position == '+' || *position == '-')
            {
                position++;
            }
            for (; position != end; position++)
            {
                exponent = exponent * 10 + (*position - '0');
            }
            exponent = negative ? -exponent : exponent;
            break;
        }
        if (*position == '.')
        {
            afterPoint = true;
            continue;
        }
        numWholeDigits += afterPoint ? 0 : 1;
        if (first == nullptr && *position == '0')
        {
            numLeadingZeros++;
        }
        else if (first == nullptr)
        {
            first = position;
        }
    }
    view = {first, coefficientEnd, exponent + numWholeDigits - numLeadingZeros - 1};
    return MapWeaverOperationCheckStop();
}

OperationStatus CompareDecimal(DecimalView left, DecimalView right, int& comparison) noexcept
{
    comparison = 0;
    if (left.firstExponent != right.firstExponent)
    {
        comparison = left.firstExponent < right.firstExponent ? -1 : 1;
        return MapWeaverOperationCheckStop();
    }
    std::size_t numCompared = 0;
    while (left.digits != left.end || right.digits != right.end)
    {
        if (numCompared % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return MapWeaverOperationCheckStop();
        }
        if (left.digits != left.end && *left.digits == '.')
        {
            left.digits++;
        }
        if (right.digits != right.end && *right.digits == '.')
        {
            right.digits++;
        }
        const char leftDigit = left.digits == left.end ? '0' : *left.digits++;
        const char rightDigit = right.digits == right.end ? '0' : *right.digits++;
        if (leftDigit != rightDigit)
        {
            comparison = leftDigit < rightDigit ? -1 : 1;
            return MapWeaverOperationCheckStop();
        }
        numCompared++;
    }
    return MapWeaverOperationCheckStop();
}

OperationStatus CompareHexadecimal(const NumberField& field, const std::uint64_t candidateBits, const int highExponent, int& comparison) noexcept
{
    const auto storedExponent = static_cast<int>(candidateBits >> 52);
    const auto significand = (candidateBits & 0x000fffffffffffffULL) | (storedExponent == 0 ? 0 : 0x0010000000000000ULL);
    const int candidateWidth = GetBitWidth(significand);
    const int candidateExponent = (storedExponent == 0 ? -1074 : storedExponent - 1023 - 52) + candidateWidth - 1;
    if (highExponent != candidateExponent)
    {
        comparison = highExponent < candidateExponent ? -1 : 1;
        return MapWeaverOperationCheckStop();
    }
    std::uint64_t leading = 0;
    int numCollected = 0;
    bool nonzeroTail = false;
    for (std::size_t index = 0; index < field.numDigits; index++)
    {
        if (index % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return MapWeaverOperationCheckStop();
        }
        const unsigned digit = GetHexDigit(field.digits[index]);
        const int width = index == 0 ? GetBitWidth(digit) : 4;
        for (int bit = width - 1; bit >= 0; bit--)
        {
            const auto value = (digit >> bit) & 1U;
            if (numCollected < 53)
            {
                leading = (leading << 1) | value;
                numCollected++;
            }
            else
            {
                nonzeroTail = nonzeroTail || value != 0;
            }
        }
    }
    leading <<= 53 - numCollected;
    const auto candidateLeading = significand << (53 - candidateWidth);
    comparison = leading < candidateLeading ? -1 : leading > candidateLeading || nonzeroTail ? 1 : 0;
    return MapWeaverOperationCheckStop();
}

OperationStatus GetDecimalIntegerWidth(const char* digits, const std::size_t numDigits, int& width) noexcept
{
    // 仅求最多768位系数或10^1100的位数；115个固定32位字足够，不提供通用大整数接口。
    std::uint32_t words[115]{};
    std::size_t numWords = 1;
    words[0] = digits == nullptr ? 1 : 0;
    std::size_t numSteps = 0;
    for (std::size_t index = 0; index < numDigits; index++)
    {
        std::uint64_t carry = digits == nullptr ? 0 : static_cast<unsigned>(digits[index] - '0');
        for (std::size_t word = 0; word < numWords; word++)
        {
            if (numSteps % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
            {
                return MapWeaverOperationCheckStop();
            }
            const auto expanded = static_cast<std::uint64_t>(words[word]) * 10 + carry;
            words[word] = static_cast<std::uint32_t>(expanded);
            carry = expanded >> 32;
            numSteps++;
        }
        if (carry != 0)
        {
            if (numWords == sizeof(words) / sizeof(words[0]))
            {
                return MapWeaverOperationFail(OperationStatus::NativeFailure);
            }
            words[numWords++] = static_cast<std::uint32_t>(carry);
        }
    }
    width = static_cast<int>((numWords - 1) * 32) + GetBitWidth(words[numWords - 1]);
    return MapWeaverOperationCheckStop();
}

OperationStatus IsOriginalDecimalTailIgnored(const NumberField& field, bool& ignored) noexcept
{
    ignored = false;
    const int numWholeDigits = static_cast<int>(field.numDigits) + field.exponent;
    if (field.exponent >= 0 || numWholeDigits <= 0 || numWholeDigits > 16 || field.numMeaningfulDigits <= static_cast<std::size_t>(numWholeDigits))
    {
        return MapWeaverOperationCheckStop();
    }
    std::uint64_t integer = 0;
    for (int index = 0; index < numWholeDigits; index++)
    {
        integer = integer * 10 + static_cast<unsigned>(field.digits[index] - '0');
    }
    const int integerWidth = GetBitWidth(integer);
    if (integerWidth >= 54)
    {
        return MapWeaverOperationCheckStop();
    }
    const auto numTrimmedDigits = field.numMeaningfulDigits;
    int numeratorWidth = 0;
    int denominatorWidth = 0;
    auto status = GetDecimalIntegerWidth(field.digits + numWholeDigits, numTrimmedDigits - numWholeDigits, numeratorWidth);
    if (status == OperationStatus::Ok)
    {
        status = GetDecimalIntegerWidth(nullptr, numTrimmedDigits - numWholeDigits, denominatorWidth);
    }
    if (status == OperationStatus::Ok)
    {
        ignored = denominatorWidth - numeratorWidth > 54 - integerWidth;
    }
    return status;
}

bool HasOriginalScalarTail(const NumberField& field, bool& midpoint) noexcept
{
    midpoint = false;
    const int numWholeDigits = static_cast<int>(field.numDigits) + field.exponent;
    const int numFractionDigits = static_cast<int>(field.numMeaningfulDigits) - numWholeDigits;
    if (numFractionDigits <= 0 || numFractionDigits > 9 || numWholeDigits > 16)
    {
        return false;
    }
    std::uint64_t integer = 0;
    std::uint64_t numerator = 0;
    for (int index = 0; index < numWholeDigits; index++)
    {
        integer = integer * 10 + static_cast<unsigned>(field.digits[index] - '0');
    }
    for (std::size_t index = numWholeDigits > 0 ? static_cast<std::size_t>(numWholeDigits) : 0; index < field.numMeaningfulDigits; index++)
    {
        numerator = numerator * 10 + static_cast<unsigned>(field.digits[index] - '0');
    }
    if (numerator == 0)
    {
        return false;
    }
    std::uint64_t denominator = 1;
    std::uint64_t powerOfFive = 1;
    for (int index = 0; index < numFractionDigits; index++)
    {
        denominator *= 10;
        powerOfFive *= 5;
    }
    const int integerWidth = GetBitWidth(integer);
    const int numeratorWidth = GetBitWidth(numerator);
    const int denominatorWidth = GetBitWidth(denominator);
    if (integerWidth >= 54 || (integerWidth > 0 && denominatorWidth - numeratorWidth > 54 - integerWidth))
    {
        return false;
    }
    // 固定原库单字除数/多字被除数的零余数标记；只保留可观察舍入判定，不复制其除法。
    const int dividendWidth = integerWidth == 0 ? denominatorWidth + 54 : numeratorWidth + 54 - integerWidth;
    const int midpointPower = 54 - integerWidth;
    if (integerWidth > 0 && midpointPower <= numFractionDigits && numerator % powerOfFive == 0)
    {
        const auto reduced = numerator / powerOfFive;
        const int shift = numFractionDigits - midpointPower;
        midpoint = (reduced & ((1ULL << shift) - 1)) == 0 && ((reduced >> shift) & 1) != 0;
    }
    return dividendWidth > 32;
}

OperationStatus ConvertMagnitude(const NumberField& field, const int mode, std::uint64_t& bits, bool& valid) noexcept
{
    const int numHexBits = field.hexadecimal ? GetBitWidth(GetHexDigit(field.digits[0])) + static_cast<int>(field.numDigits - 1) * 4 : 0;
    const int highExponent = field.hexadecimal ? numHexBits - 1 + field.exponent : static_cast<int>(field.numDigits) - 1 + field.exponent;
    int numOriginalBits = 0;
    if (field.hexadecimal)
    {
        const auto numTrimmedDigits = field.numMeaningfulDigits;
        const int numTrimmedBits = numHexBits - static_cast<int>(field.numDigits - numTrimmedDigits) * 4;
        numOriginalBits = GetBitWidth(GetHexDigit(field.digits[0]));
        while (numOriginalBits <= 53 && numOriginalBits + 4 <= numTrimmedBits)
        {
            numOriginalBits += 4;
        }
    }
    const auto preserveNormalBoundary = [&]()
    {
        // 固定原库的十六进制次正规进位规则；保持其结果，不按新数学真值修正。
        if (field.hexadecimal && highExponent < -1022 && numOriginalBits >= 53 && bits == 0x0010000000000000ULL)
        {
            bits = static_cast<std::uint64_t>(numOriginalBits - 53) << 52;
        }
    };
    bool scalarMidpoint = false;
    const bool scalarTail = !field.hexadecimal && HasOriginalScalarTail(field, scalarMidpoint);
    double nearest = 0;
    const char* end = field.end;
    while (*end != '\0')
    {
        end++;
    }
    const auto converted = std::from_chars(field.digits, end, nearest, field.hexadecimal ? std::chars_format::hex : std::chars_format::general);
    if (converted.ptr != end || (converted.ec != std::errc() && converted.ec != std::errc::result_out_of_range))
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    if (mode == FE_TONEAREST && !scalarTail)
    {
        valid = converted.ec == std::errc();
        if (valid)
        {
            std::memcpy(&bits, &nearest, sizeof(bits));
            preserveNormalBoundary();
        }
        return MapWeaverOperationCheckStop();
    }
    int comparison = 0;
    const DecimalView decimal{field.digits, field.end, highExponent};
    if (field.hexadecimal)
    {
        if (highExponent >= 1024 || numOriginalBits - highExponent - 1075 >= 64)
        {
            return MapWeaverOperationCheckStop();
        }
    }
    else
    {
        auto status = CompareDecimal(decimal, {overflowDigits, overflowDigits + sizeof(overflowDigits) - 1, 308}, comparison);
        if (status != OperationStatus::Ok || comparison >= 0)
        {
            return status;
        }
        status = CompareDecimal(decimal, {underflowDigits, underflowDigits + sizeof(underflowDigits) - 1, -327}, comparison);
        if (status != OperationStatus::Ok || comparison < 0)
        {
            return status;
        }
    }
    if (converted.ec == std::errc::result_out_of_range)
    {
        bits = highExponent >= 0 ? largestFiniteBits : 0;
    }
    else
    {
        std::memcpy(&bits, &nearest, sizeof(bits));
    }
    if (bits == 0)
    {
        comparison = 1;
    }
    else if (field.hexadecimal)
    {
        const auto status = CompareHexadecimal(field, bits, highExponent, comparison);
        if (status != OperationStatus::Ok)
        {
            return status;
        }
    }
    else
    {
        double candidate = 0;
        std::memcpy(&candidate, &bits, sizeof(candidate));
        char exact[1088]{};
        const auto formatted = std::to_chars(exact, exact + sizeof(exact), candidate, std::chars_format::general, 1074);
        if (formatted.ec != std::errc())
        {
            return MapWeaverOperationFail(OperationStatus::NativeFailure);
        }
        DecimalView exactView{};
        auto status = ReadExactDecimal(exact, formatted.ptr, exactView);
        if (status == OperationStatus::Ok)
        {
            status = CompareDecimal(decimal, exactView, comparison);
        }
        if (status != OperationStatus::Ok)
        {
            return status;
        }
    }
    const bool awayFromZero = (mode == FE_UPWARD && !field.negative) || (mode == FE_DOWNWARD && field.negative);
    if (!field.hexadecimal && awayFromZero && comparison > 0)
    {
        bool ignored = false;
        const auto status = IsOriginalDecimalTailIgnored(field, ignored);
        if (status != OperationStatus::Ok)
        {
            return status;
        }
        if (ignored)
        {
            comparison = 0;
        }
    }
    if (mode == FE_TONEAREST)
    {
        if (scalarMidpoint && comparison > 0)
        {
            bits++;
        }
    }
    else if (awayFromZero && (comparison > 0 || (comparison == 0 && scalarTail)))
    {
        bits++;
    }
    else if (!awayFromZero && comparison < 0)
    {
        bits--;
    }
    valid = bits != 0 && bits <= largestFiniteBits;
    preserveNormalBoundary();
    return MapWeaverOperationCheckStop();
}
} // namespace

OperationStatus ConvertOperationSlowField(const char* normalized, double& value, bool& valid) noexcept
{
    const auto initialStatus = MapWeaverOperationCheckStop();
    if (initialStatus != OperationStatus::Ok)
    {
        return initialStatus;
    }
    NumberField field;
    const auto fieldStatus = ReadField(normalized, field);
    if (fieldStatus != OperationStatus::Ok)
    {
        return fieldStatus;
    }
    const int mode = std::fegetround();
    if (mode != FE_TONEAREST && mode != FE_DOWNWARD && mode != FE_UPWARD && mode != FE_TOWARDZERO)
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    bool candidateValid = field.numDigits == 1 && field.digits[0] == '0';
    std::uint64_t bits = 0;
    if (!candidateValid)
    {
        const auto status = ConvertMagnitude(field, mode, bits, candidateValid);
        if (status != OperationStatus::Ok)
        {
            return status;
        }
    }
    const auto finalStatus = MapWeaverOperationCheckStop();
    if (finalStatus != OperationStatus::Ok)
    {
        return finalStatus;
    }
    if (candidateValid && field.negative)
    {
        bits |= 0x8000000000000000ULL;
    }
    double candidate = 0;
    if (candidateValid)
    {
        std::memcpy(&candidate, &bits, sizeof(candidate));
    }
    value = candidate;
    valid = candidateValid;
    return OperationStatus::Ok;
}
} // namespace detail
} // namespace mapweaver
