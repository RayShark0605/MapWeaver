#include "WmsSource.h"
#include <algorithm>
#include <array>
#include <limits>

namespace mapweaver
{
namespace detail
{
namespace
{
struct Decimal
{
    std::int64_t coefficient = 0;
    int exponent = 0;
};
std::string TrimDimension(const std::string& text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}
bool ParseDecimal(const std::string& text, Decimal& number)
{
    if (text.empty())
    {
        return false;
    }
    std::size_t index = text[0] == '+' || text[0] == '-' ? 1 : 0;
    const bool negative = text[0] == '-';
    std::string digits;
    int fractionDigits = 0;
    bool hasPoint = false;
    while (index < text.size() && text[index] != 'e' && text[index] != 'E')
    {
        const auto character = text[index];
        if (character == '.' && !hasPoint)
        {
            hasPoint = true;
        }
        else if (character >= '0' && character <= '9')
        {
            digits.push_back(character);
            fractionDigits += hasPoint ? 1 : 0;
        }
        else
        {
            return false;
        }
        index++;
    }
    if (digits.empty())
    {
        return false;
    }
    int exponent = 0;
    if (index < text.size())
    {
        index++;
        const bool negativeExponent = index < text.size() && text[index] == '-';
        if (index < text.size() && (text[index] == '+' || text[index] == '-'))
        {
            index++;
        }
        const auto firstDigit = index;
        for (; index < text.size(); index++)
        {
            if (text[index] < '0' || text[index] > '9' || exponent > 64)
            {
                return false;
            }
            exponent = exponent * 10 + text[index] - '0';
        }
        if (index == firstDigit || exponent > 64)
        {
            return false;
        }
        exponent *= negativeExponent ? -1 : 1;
    }
    const auto firstNonzero = digits.find_first_not_of('0');
    if (firstNonzero == std::string::npos)
    {
        number = {};
        return true;
    }
    const auto lastNonzero = digits.find_last_not_of('0');
    exponent += static_cast<int>(digits.size() - lastNonzero - 1) - fractionDigits;
    if (exponent < -18 || exponent > 18 || lastNonzero - firstNonzero >= 19)
    {
        return false;
    }
    std::int64_t coefficient = 0;
    for (std::size_t digit = firstNonzero; digit <= lastNonzero; digit++)
    {
        const int value = digits[digit] - '0';
        if (coefficient > (std::numeric_limits<std::int64_t>::max() - value) / 10)
        {
            return false;
        }
        coefficient = coefficient * 10 + value;
    }
    number = {negative ? -coefficient : coefficient, exponent};
    return true;
}
bool ScaleDecimal(const Decimal& number, const int exponent, std::int64_t& scaled)
{
    if (number.exponent < exponent)
    {
        return false;
    }
    scaled = number.coefficient;
    for (int scale = exponent; scale < number.exponent; scale++)
    {
        if (scaled > std::numeric_limits<std::int64_t>::max() / 10 || scaled < std::numeric_limits<std::int64_t>::min() / 10)
        {
            return false;
        }
        scaled *= 10;
    }
    return true;
}
bool IsIntervalMember(const std::array<Decimal, 4>& numbers)
{
    int exponent = numbers[0].exponent;
    for (const auto& number : numbers)
    {
        exponent = std::min(exponent, number.exponent);
    }
    std::array<std::int64_t, 4> scaled{};
    for (std::size_t index = 0; index < numbers.size(); index++)
    {
        if (!ScaleDecimal(numbers[index], exponent, scaled[index]))
        {
            return false;
        }
    }
    if (scaled[0] > scaled[1] || scaled[2] < 0 || scaled[3] < scaled[0] || scaled[3] > scaled[1])
    {
        return false;
    }
    // 无符号相减保留整个非负差值；不能先用double舍入而误接纳非网格值。
    const auto distance = static_cast<std::uint64_t>(scaled[3]) - static_cast<std::uint64_t>(scaled[0]);
    return scaled[2] == 0 || distance % static_cast<std::uint64_t>(scaled[2]) == 0;
}
int ReadDatePart(const std::string& text, const std::size_t offset, const std::size_t count)
{
    if (offset + count > text.size())
    {
        return -1;
    }
    int value = 0;
    for (std::size_t index = offset; index < offset + count; index++)
    {
        if (text[index] < '0' || text[index] > '9')
        {
            return -1;
        }
        value = value * 10 + text[index] - '0';
    }
    return value;
}
bool ParseUtcTime(const std::string& text, Decimal& number)
{
    // 只确认完整公历日期或UTC时刻（至微秒）；不猜本地时区、缩略日期或闰秒。
    if (text.size() < 10 || text[4] != '-' || text[7] != '-')
    {
        return false;
    }
    const int year = ReadDatePart(text, 0, 4);
    const int month = ReadDatePart(text, 5, 2);
    const int day = ReadDatePart(text, 8, 2);
    if (year < 1 || month < 1 || month > 12 || day < 1)
    {
        return false;
    }
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const std::array<int, 12> monthDays{{31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}};
    if (day > monthDays[static_cast<std::size_t>(month - 1)])
    {
        return false;
    }
    std::int64_t days = 365LL * (year - 1) + (year - 1) / 4 - (year - 1) / 100 + (year - 1) / 400 + day - 1;
    for (int index = 0; index < month - 1; index++)
    {
        days += monthDays[static_cast<std::size_t>(index)];
    }
    std::int64_t seconds = (days - 719162) * 86400; // 公历1970-01-01为固定零点，不读宿主时区。
    int microseconds = 0;
    if (text.size() != 10)
    {
        if (text.size() < 20 || text[10] != 'T' || text[13] != ':' || text[16] != ':' || text.back() != 'Z')
        {
            return false;
        }
        const int hour = ReadDatePart(text, 11, 2);
        const int minute = ReadDatePart(text, 14, 2);
        const int second = ReadDatePart(text, 17, 2);
        if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59)
        {
            return false;
        }
        seconds += hour * 3600 + minute * 60 + second;
        if (text.size() > 20)
        {
            const auto digits = text.size() - 21;
            if (text[19] != '.' || digits == 0 || digits > 6)
            {
                return false;
            }
            microseconds = ReadDatePart(text, 20, digits);
            if (microseconds < 0)
            {
                return false;
            }
            for (std::size_t index = digits; index < 6; index++)
            {
                microseconds *= 10;
            }
        }
    }
    number = {seconds * 1000000 + microseconds, -6};
    return true;
}
bool ParseFixedDuration(const std::string& text, Decimal& number)
{
    if (text == "0")
    {
        number = {0, -6};
        return true;
    }
    if (text.size() < 3 || text[0] != 'P')
    {
        return false;
    }
    bool timePart = false;
    int lastOrder = -1;
    std::int64_t total = 0;
    std::size_t index = 1;
    while (index < text.size())
    {
        if (text[index] == 'T' && !timePart)
        {
            timePart = true;
            index++;
            if (index == text.size())
            {
                return false;
            }
        }
        const auto begin = index;
        while (index < text.size() && ((text[index] >= '0' && text[index] <= '9') || text[index] == '.'))
        {
            index++;
        }
        if (begin == index || index == text.size())
        {
            return false;
        }
        const char unit = text[index];
        const int order = !timePart && unit == 'D' ? 0 : timePart && unit == 'H' ? 1 : timePart && unit == 'M' ? 2 : timePart && unit == 'S' ? 3 : -1;
        Decimal component;
        std::int64_t microseconds = 0;
        if (order <= lastOrder || !ParseDecimal(text.substr(begin, index - begin), component) || !ScaleDecimal(component, -6, microseconds))
        {
            return false;
        }
        // 月/年长度依历法而变；本片不以固定天数冒充完整ISO8601历法解释。
        const std::int64_t factor = order == 0 ? 86400 : order == 1 ? 3600 : order == 2 ? 60 : 1;
        if (microseconds > (std::numeric_limits<std::int64_t>::max() - total) / factor || (text.find('.', begin) < index && index + 1 != text.size()))
        {
            return false;
        }
        total += microseconds * factor;
        lastOrder = order;
        index++;
    }
    number = {total, -6};
    return lastOrder >= 0;
}
bool HasIntervalValue(const std::string& item, const WmsDimension& dimension, const std::string& value)
{
    const auto first = item.find('/');
    const auto second = first == std::string::npos ? std::string::npos : item.find('/', first + 1);
    if (second == std::string::npos || item.find('/', second + 1) != std::string::npos)
    {
        return false;
    }
    const std::array<std::string, 4> text{{item.substr(0, first), item.substr(first + 1, second - first - 1), item.substr(second + 1), value}};
    std::array<Decimal, 4> numbers{};
    for (std::size_t index = 0; index < text.size(); index++)
    {
        const bool valid = dimension.units == "ISO8601" ? (index == 2 ? ParseFixedDuration(text[index], numbers[index]) : ParseUtcTime(text[index], numbers[index])) : ParseDecimal(text[index], numbers[index]);
        if (!valid)
        {
            return false;
        }
    }
    return IsIntervalMember(numbers);
}
} // namespace

bool HasUsableDimensionDefault(const WmsDimension& dimension)
{
    return dimension.hasDefault && dimension.AcceptsSingleValue(dimension.defaultValue, false);
}
} // namespace detail

bool WmsDimension::AcceptsSingleValue(const std::string& value, const bool allowServerNearest) const
{
    if (value.empty() || value.size() > 65536 || value.find_first_of(",/") != std::string::npos || std::any_of(value.begin(), value.end(), [](const unsigned char character) { return character < 32 || character == 127; }))
    {
        return false;
    }
    if (value == "current")
    {
        return current;
    }
    detail::Decimal number;
    const auto parseScalar = [&](const std::string& text) { return units == "ISO8601" ? detail::ParseUtcTime(text, number) : detail::ParseDecimal(text, number); };
    const bool delegateNearest = allowServerNearest && nearestValue && parseScalar(value);
    std::size_t offset = 0;
    while (offset <= domain.size())
    {
        const auto end = domain.find(',', offset);
        const auto item = detail::TrimDimension(domain.substr(offset, end == std::string::npos ? std::string::npos : end - offset));
        const auto slash = item.find('/');
        if (item == value || detail::HasIntervalValue(item, *this, value) || (delegateNearest && (slash == std::string::npos ? parseScalar(item) : detail::HasIntervalValue(item, *this, item.substr(0, slash)))))
        {
            return true;
        }
        if (end == std::string::npos)
        {
            break;
        }
        offset = end + 1;
    }
    return false;
}
} // namespace mapweaver
