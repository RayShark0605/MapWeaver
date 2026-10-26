#include "OperationText.h"
#include <algorithm>
#include <cerrno>
#include <cfenv>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>

static_assert(__cplusplus >= 201703L, "The private text primitive requires C++17 only internally");
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559 && std::numeric_limits<double>::digits == 53, "This primitive requires an actual binary64 double");

namespace mapweaver
{
namespace detail
{
namespace
{
// binary64精确十进制有效位少于1074；另留符号、点、指数及终止符，非堆预留。
constexpr std::size_t textCapacity = 1088;
constexpr int exactPrecision = 1074;
constexpr std::size_t numSlowSignificantDigits = 768;
constexpr std::size_t normalizedFieldCapacity = 1 + 2 + numSlowSignificantDigits + 1 + 1 + 4 + 1;

bool IsClassicSpace(const char character) noexcept
{
    return character == ' ' || character == '\t' || character == '\n' || character == '\r' || character == '\f' || character == '\v';
}

bool IsDigit(const char character, const bool hexadecimal) noexcept
{
    return (character >= '0' && character <= '9') || (hexadecimal && ((character >= 'a' && character <= 'f') || (character >= 'A' && character <= 'F')));
}

OperationStatus CheckSlowSyntax(const char* data, const std::size_t numBytes, bool& valid) noexcept
{
    valid = false;
    std::size_t first = 0;
    while (first < numBytes && IsClassicSpace(data[first]))
    {
        if (first % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return MapWeaverOperationCheckStop();
        }
        first++;
    }
    if (first < numBytes && (data[first] == '+' || data[first] == '-'))
    {
        first++;
    }
    const bool hexadecimal = numBytes - first >= 2 && data[first] == '0' && (data[first + 1] == 'x' || data[first + 1] == 'X');
    if (hexadecimal)
    {
        first += 2;
    }
    if (first == numBytes || (!IsDigit(data[first], hexadecimal) && data[first] != '.'))
    {
        return OperationStatus::Ok;
    }
    double ignoredValue = 0;
    const auto result = std::from_chars(data + first, data + numBytes, ignoredValue, hexadecimal ? std::chars_format::hex : std::chars_format::general);
    valid = result.ptr == data + numBytes && (result.ec == std::errc() || result.ec == std::errc::result_out_of_range);
    return MapWeaverOperationCheckStop();
}

int CombineSlowExponent(const std::size_t scaleMagnitude, const bool scaleNegative, const std::uint64_t exponentMagnitude, const bool exponentNegative, const bool hexadecimal) noexcept
{
    const std::uint64_t factor = hexadecimal ? 4 : 1;
    const std::uint64_t bound = hexadecimal ? 4200 : 1100;
    std::uint64_t magnitude = 0;
    bool negative = scaleNegative;
    if (scaleNegative == exponentNegative)
    {
        magnitude = scaleMagnitude > bound / factor || exponentMagnitude > bound ? bound : std::min(bound, scaleMagnitude * factor + exponentMagnitude);
    }
    else
    {
        // 先抵消完整单位，再处理余数，任意合法输入长度都不产生中间乘加溢出。
        const auto quotient = exponentMagnitude / factor;
        const auto remainder = exponentMagnitude % factor;
        if (scaleMagnitude > quotient)
        {
            const auto remaining = scaleMagnitude - quotient;
            magnitude = remaining > (bound + remainder) / factor ? bound : remaining * factor - remainder;
        }
        else
        {
            const auto remaining = quotient - scaleMagnitude;
            magnitude = remaining > bound / factor ? bound : std::min(bound, remaining * factor + remainder);
            negative = exponentNegative;
        }
    }
    const int result = static_cast<int>(magnitude);
    return negative ? -result : result;
}

// 只接收已完整通过语法门的double慢字段，不解释通用流、格式串或其它数值类型。
OperationStatus NormalizeSlowField(const char* data, const std::size_t numBytes, char* normalized) noexcept
{
    std::size_t position = 0;
    while (position < numBytes && IsClassicSpace(data[position]))
    {
        if (position % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return MapWeaverOperationCheckStop();
        }
        position++;
    }
    std::size_t written = 0;
    if (data[position] == '+' || data[position] == '-')
    {
        normalized[written++] = data[position++];
    }
    const bool hexadecimal = numBytes - position >= 2 && data[position] == '0' && (data[position + 1] == 'x' || data[position + 1] == 'X');
    if (hexadecimal)
    {
        position += 2;
        normalized[written++] = '0';
        normalized[written++] = 'x';
    }
    const auto digitsBegin = written;
    std::size_t numIntegerDigits = 0;
    std::size_t numLeadingZeros = 0;
    std::size_t numRetained = 0;
    bool afterPoint = false;
    bool hasDiscardedNonzero = false;
    for (; position < numBytes; position++)
    {
        if (position % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
        {
            return MapWeaverOperationCheckStop();
        }
        const char character = data[position];
        if (character == '.')
        {
            afterPoint = true;
            continue;
        }
        if (!IsDigit(character, hexadecimal))
        {
            break;
        }
        if (!afterPoint)
        {
            numIntegerDigits++;
        }
        if (numRetained == 0 && character == '0')
        {
            numLeadingZeros++;
        }
        else if (numRetained < numSlowSignificantDigits)
        {
            normalized[written++] = character;
            numRetained++;
        }
        else
        {
            hasDiscardedNonzero = hasDiscardedNonzero || character != '0';
        }
    }
    if (numRetained == 0)
    {
        normalized[digitsBegin] = '0';
        normalized[digitsBegin + 1] = '\0';
        return MapWeaverOperationCheckStop();
    }
    char& lastDigit = normalized[written - 1];
    if (hasDiscardedNonzero && (lastDigit == '0' || lastDigit == (hexadecimal ? '8' : '5')))
    {
        lastDigit++;
    }
    std::uint64_t exponentMagnitude = 0;
    bool exponentNegative = false;
    if (position < numBytes)
    {
        position++;
        if (data[position] == '+' || data[position] == '-')
        {
            exponentNegative = data[position] == '-';
            position++;
        }
        const auto exponentLimit = static_cast<std::uint64_t>((std::numeric_limits<std::ptrdiff_t>::max)());
        for (; position < numBytes; position++)
        {
            if (position % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
            {
                return MapWeaverOperationCheckStop();
            }
            const auto digit = static_cast<unsigned int>(data[position] - '0');
            exponentMagnitude = exponentMagnitude > (exponentLimit - digit) / 10 ? exponentLimit : exponentMagnitude * 10 + digit;
        }
    }
    const auto numOffsetDigits = numLeadingZeros + numRetained;
    const bool scaleNegative = numIntegerDigits < numOffsetDigits;
    const auto scaleMagnitude = scaleNegative ? numOffsetDigits - numIntegerDigits : numIntegerDigits - numOffsetDigits;
    const int exponent = CombineSlowExponent(scaleMagnitude, scaleNegative, exponentMagnitude, exponentNegative, hexadecimal);
    normalized[written++] = hexadecimal ? 'p' : 'e';
    const auto converted = std::to_chars(normalized + written, normalized + normalizedFieldCapacity - 1, exponent);
    if (converted.ec != std::errc())
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    *converted.ptr = '\0';
    return MapWeaverOperationCheckStop();
}

struct TextBlock
{
    explicit TextBlock(void* memoryPointer) noexcept : memory(memoryPointer)
    {
    }
    TextBlock(const TextBlock&) = delete;
    TextBlock& operator=(const TextBlock&) = delete;
    void* const memory;
    ~TextBlock() noexcept
    {
        MapWeaverOperationFree(memory);
    }
};

bool FormatChars(const double value, const int precision, char* buffer, std::size_t& numBytes) noexcept
{
    const auto converted = std::to_chars(buffer, buffer + textCapacity - 1, value, std::chars_format::general, precision);
    if (converted.ec != std::errc())
    {
        return false;
    }
    numBytes = static_cast<std::size_t>(converted.ptr - buffer);
    buffer[numBytes] = '\0';
    return true;
}

bool FormatDirected(const double value, const int precision, const int mode, char* output, std::size_t& numBytes) noexcept
{
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const bool negative = (bits >> 63) != 0;
    if ((bits & 0x7ff0000000000000ULL) == 0x7ff0000000000000ULL || mode == FE_TONEAREST)
    {
        return FormatChars(value, precision, output, numBytes);
    }
    bits &= 0x7fffffffffffffffULL;
    double magnitude = 0;
    std::memcpy(&magnitude, &bits, sizeof(magnitude));
    char exact[textCapacity]{};
    std::size_t numExactBytes = 0;
    if (!FormatChars(magnitude, exactPrecision, exact, numExactBytes))
    {
        return false;
    }
    char digits[textCapacity]{};
    std::size_t numDigits = 0;
    std::size_t numBeforePoint = 0;
    bool afterPoint = false;
    std::size_t position = 0;
    while (position < numExactBytes && exact[position] != 'e')
    {
        if (exact[position] == '.')
        {
            afterPoint = true;
        }
        else
        {
            digits[numDigits++] = exact[position];
            if (!afterPoint)
            {
                numBeforePoint++;
            }
        }
        position++;
    }
    int exponent = 0;
    if (position < numExactBytes)
    {
        position++;
        if (exact[position] == '+')
        {
            position++;
        }
        const auto converted = std::from_chars(exact + position, exact + numExactBytes, exponent);
        if (converted.ec != std::errc() || converted.ptr != exact + numExactBytes)
        {
            return false;
        }
    }
    std::size_t firstNonzero = 0;
    while (firstNonzero < numDigits && digits[firstNonzero] == '0')
    {
        firstNonzero++;
    }
    if (firstNonzero == numDigits)
    {
        digits[0] = '0';
        numDigits = 1;
        exponent = 0;
    }
    else
    {
        exponent += static_cast<int>(numBeforePoint) - static_cast<int>(firstNonzero) - 1;
        numDigits -= firstNonzero;
        std::memmove(digits, digits + firstNonzero, numDigits);
        while (numDigits > 1 && digits[numDigits - 1] == '0')
        {
            numDigits--;
        }
        if (numDigits > static_cast<std::size_t>(precision))
        {
            numDigits = static_cast<std::size_t>(precision);
            const bool increment = (mode == FE_UPWARD && !negative) || (mode == FE_DOWNWARD && negative);
            if (increment)
            {
                std::size_t index = numDigits;
                while (index > 0 && digits[index - 1] == '9')
                {
                    index--;
                    digits[index] = '0';
                }
                if (index == 0)
                {
                    digits[0] = '1';
                    numDigits = 1;
                    exponent++;
                }
                else
                {
                    digits[index - 1]++;
                }
            }
            while (numDigits > 1 && digits[numDigits - 1] == '0')
            {
                numDigits--;
            }
        }
    }
    std::size_t written = 0;
    const auto append = [&](const char character)
    {
        if (written >= textCapacity - 1)
        {
            return false;
        }
        output[written++] = character;
        return true;
    };
    if (negative && !append('-'))
    {
        return false;
    }
    if (exponent < -4 || exponent >= precision)
    {
        if (!append(digits[0]) || (numDigits > 1 && !append('.')))
        {
            return false;
        }
        for (std::size_t index = 1; index < numDigits; index++)
        {
            if (!append(digits[index]))
            {
                return false;
            }
        }
        if (!append('e') || !append(exponent < 0 ? '-' : '+'))
        {
            return false;
        }
        char exponentText[16]{};
        const int magnitudeExponent = exponent < 0 ? -exponent : exponent;
        const auto converted = std::to_chars(exponentText, exponentText + sizeof(exponentText), magnitudeExponent);
        const auto numExponentBytes = static_cast<std::size_t>(converted.ptr - exponentText);
        if (converted.ec != std::errc() || (numExponentBytes < 2 && !append('0')))
        {
            return false;
        }
        for (std::size_t index = 0; index < numExponentBytes; index++)
        {
            if (!append(exponentText[index]))
            {
                return false;
            }
        }
    }
    else
    {
        const int point = exponent + 1;
        if (point <= 0)
        {
            if (!append('0') || !append('.'))
            {
                return false;
            }
            for (int index = 0; index < -point; index++)
            {
                if (!append('0'))
                {
                    return false;
                }
            }
        }
        const auto numIntegerBytes = point > 0 ? static_cast<std::size_t>(point) : 0;
        const auto limit = std::max(numDigits, numIntegerBytes);
        for (std::size_t index = 0; index < limit; index++)
        {
            if (point > 0 && index == numIntegerBytes && !append('.'))
            {
                return false;
            }
            if (!append(index < numDigits ? digits[index] : '0'))
            {
                return false;
            }
        }
    }
    output[written] = '\0';
    numBytes = written;
    return true;
}

OperationStatus PublishText(const char* source, const std::size_t numBytes, char* output, const std::size_t capacity, std::size_t* numBytesOut) noexcept
{
    const auto status = MapWeaverOperationCheckStop();
    if (status != OperationStatus::Ok)
    {
        return status;
    }
    if (capacity <= numBytes)
    {
        return MapWeaverOperationFail(OperationStatus::ResourceExhausted);
    }
    std::memcpy(output, source, numBytes + 1);
    *numBytesOut = numBytes;
    return OperationStatus::Ok;
}
} // namespace

OperationStatus ParseOperationSlowDouble(const char* data, const std::size_t numBytes, double* valueOut, bool* validOut) noexcept
{
    if (validOut != nullptr)
    {
        *validOut = false;
    }
    const auto initialStatus = MapWeaverOperationCheckStop();
    if (initialStatus != OperationStatus::Ok)
    {
        return initialStatus;
    }
    if (valueOut == nullptr || validOut == nullptr || (data == nullptr && numBytes != 0))
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    if (numBytes > static_cast<std::size_t>((std::numeric_limits<std::ptrdiff_t>::max)()))
    {
        return MapWeaverOperationFail(OperationStatus::ResourceExhausted);
    }
    bool syntaxValid = false;
    const auto syntaxStatus = CheckSlowSyntax(data, numBytes, syntaxValid);
    if (syntaxStatus != OperationStatus::Ok)
    {
        return syntaxStatus;
    }
    double candidate = 0;
    bool candidateValid = false;
    if (syntaxValid)
    {
        TextBlock block{MapWeaverOperationMalloc(numBytes + 1)};
        if (block.memory == nullptr)
        {
            return MapWeaverOperationCheckStop();
        }
        auto* const copy = static_cast<char*>(block.memory);
        for (std::size_t index = 0; index < numBytes; index++)
        {
            if (index % 64 == 0 && MapWeaverOperationCheckStop() != OperationStatus::Ok)
            {
                return MapWeaverOperationCheckStop();
            }
            copy[index] = data[index];
        }
        copy[numBytes] = '\0';
        char normalized[normalizedFieldCapacity]{};
        const auto normalizedStatus = NormalizeSlowField(copy, numBytes, normalized);
        if (normalizedStatus != OperationStatus::Ok)
        {
            return normalizedStatus;
        }
        const int originalErrno = errno;
        errno = 0;
        char* end = nullptr;
        candidate = std::strtod(normalized, &end);
        const int conversionError = errno;
        errno = originalErrno;
        candidateValid = conversionError == 0 && end != normalized && *end == '\0';
    }
    const auto finalStatus = MapWeaverOperationCheckStop();
    if (finalStatus != OperationStatus::Ok)
    {
        return finalStatus;
    }
    *valueOut = candidateValid ? candidate : 0;
    *validOut = candidateValid;
    return OperationStatus::Ok;
}

OperationStatus FormatOperationInteger(const int value, char* output, const std::size_t capacity, std::size_t* numBytesOut) noexcept
{
    if (numBytesOut != nullptr)
    {
        *numBytesOut = 0;
    }
    const auto status = MapWeaverOperationCheckStop();
    if (status != OperationStatus::Ok)
    {
        return status;
    }
    if (output == nullptr || numBytesOut == nullptr)
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    char buffer[32]{};
    const auto converted = std::to_chars(buffer, buffer + sizeof(buffer) - 1, value);
    if (converted.ec != std::errc())
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    return PublishText(buffer, static_cast<std::size_t>(converted.ptr - buffer), output, capacity, numBytesOut);
}

OperationStatus FormatOperationDouble(const double value, const int precision, char* output, const std::size_t capacity, std::size_t* numBytesOut) noexcept
{
    if (numBytesOut != nullptr)
    {
        *numBytesOut = 0;
    }
    const auto status = MapWeaverOperationCheckStop();
    if (status != OperationStatus::Ok)
    {
        return status;
    }
    if (output == nullptr || numBytesOut == nullptr)
    {
        return MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    const int mode = std::fegetround();
    if (mode != FE_TONEAREST && mode != FE_DOWNWARD && mode != FE_UPWARD && mode != FE_TOWARDZERO)
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    const int boundedPrecision = precision < 0 ? 6 : std::min(exactPrecision, std::max(1, precision));
    char buffer[textCapacity]{};
    std::size_t numBytes = 0;
    if (!FormatDirected(value, boundedPrecision, mode, buffer, numBytes))
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    if (precision == 15 && std::strstr(buffer, "9999999999") != nullptr && !FormatDirected(value, 14, mode, buffer, numBytes))
    {
        return MapWeaverOperationFail(OperationStatus::NativeFailure);
    }
    return PublishText(buffer, numBytes, output, capacity, numBytesOut);
}
} // namespace detail
} // namespace mapweaver
