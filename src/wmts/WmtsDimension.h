#pragma once

#include "WmtsProvider.h"
#include <mapweaver/WmsSourceSnapshot.h>
#include <algorithm>

namespace mapweaver
{
namespace detail
{
namespace wmts_dimension
{
enum class Membership
{
    Match,
    Outside,
    Unknown
};

inline bool LooksLikeDate(const std::string& text)
{
    return text.size() >= 10 && text[4] == '-' && text[7] == '-' &&
           std::all_of(text.begin(), text.begin() + 4, [](const char character) { return character >= '0' && character <= '9'; });
}

inline bool HasNumericLead(const std::string& text)
{
    return !text.empty() && ((text[0] >= '0' && text[0] <= '9') || text[0] == '+' || text[0] == '-' || text[0] == '.');
}

// 只处理固定库能够确认的真实公历日；不把月份强行近似为 30 天。
inline bool IsDateOnly(const std::string& text)
{
    if (text.size() != 10 || !LooksLikeDate(text))
    {
        return false;
    }
    WmsDimension calendar;
    calendar.units = "ISO8601";
    calendar.domain = text + "/" + text + "/P1D";
    return calendar.AcceptsSingleValue(text, false);
}

inline int DatePart(const std::string& date, const std::size_t offset, const std::size_t length)
{
    int number = 0;
    for (std::size_t index = offset; index < offset + length; index++)
    {
        number = 10 * number + date[index] - '0';
    }
    return number;
}

inline unsigned CalendarMonths(const std::string& step)
{
    if (step.size() < 3 || step.size() > 8 || step.front() != 'P' || (step.back() != 'M' && step.back() != 'Y'))
    {
        return 0;
    }
    unsigned count = 0;
    for (std::size_t index = 1; index + 1 < step.size(); index++)
    {
        if (step[index] < '0' || step[index] > '9')
        {
            return 0;
        }
        count = count * 10 + static_cast<unsigned>(step[index] - '0');
    }
    return step.back() == 'Y' ? count * 12 : count;
}

inline Membership CalendarMember(const std::string& start, const std::string& end, const std::string& step, const std::string& value)
{
    const unsigned months = CalendarMonths(step);
    if (!months || !IsDateOnly(start) || !IsDateOnly(end) || start > end)
    {
        return Membership::Unknown;
    }
    if (!IsDateOnly(value))
    {
        return Membership::Unknown;
    }
    if (value < start || value > end)
    {
        return Membership::Outside;
    }
    if (value == start)
    {
        return Membership::Match;
    }
    const int day = DatePart(start, 8, 2);
    if (day > 28)
    {
        return Membership::Unknown;
    }
    const int elapsedMonths = (DatePart(value, 0, 4) - DatePart(start, 0, 4)) * 12 + DatePart(value, 5, 2) - DatePart(start, 5, 2);
    return DatePart(value, 8, 2) == day && static_cast<unsigned>(elapsedMonths) % months == 0 ? Membership::Match : Membership::Outside;
}

inline bool IsSingleText(const std::string& value)
{
    return !value.empty() && value.size() <= 65536 && std::none_of(value.begin(), value.end(), [](const unsigned char character) { return character < 32 || character == 127; });
}

// 值元素是一个独立的字符值，不将整个 WMTS 域传入 WMS 逗号分词。
// 只有类型和两个端点能确认的区间，才复用 WMS 已有的精确十进制/固定时距算法。
inline Membership MatchItem(const std::string& item, const WmtsDomainKind kind, const std::string& value, bool& interval)
{
    interval = false;
    if (!IsSingleText(item))
    {
        return Membership::Unknown;
    }
    const auto first = item.find('/');
    if (kind == WmtsDomainKind::Literal || first == std::string::npos)
    {
        return item == value ? Membership::Match : Membership::Outside;
    }
    const auto second = item.find('/', first + 1);
    const auto start = item.substr(0, first);
    const auto end = item.substr(first + 1, second == std::string::npos ? std::string::npos : second - first - 1);
    const bool date = kind == WmtsDomainKind::Time;
    if (!(date ? (LooksLikeDate(start) && LooksLikeDate(end)) : (HasNumericLead(start) && HasNumericLead(end))))
    {
        return item == value ? Membership::Match : Membership::Outside;
    }
    interval = true;
    if (second == std::string::npos || item.find('/', second + 1) != std::string::npos || item.find(',') != std::string::npos)
    {
        return Membership::Unknown;
    }
    const auto step = item.substr(second + 1);
    if (date && CalendarMonths(step) != 0)
    {
        return CalendarMember(start, end, step, value);
    }
    WmsDimension measure;
    measure.units = date ? "ISO8601" : "";
    measure.domain = item;
    if (!measure.AcceptsSingleValue(start, false))
    {
        return Membership::Unknown;
    }
    return measure.AcceptsSingleValue(value, false) ? Membership::Match : Membership::Outside;
}

inline Membership CheckExplicit(const WmtsDimensionInfo& dimension, const WmtsDimensionRules& rules, const std::string& value)
{
    if (!IsSingleText(value))
    {
        return Membership::Outside;
    }
    if (value == "current")
    {
        return rules.current ? Membership::Match : Membership::Outside;
    }
    if (value == "default")
    {
        return dimension.hasDefault && IsSingleText(dimension.defaultValue) && dimension.defaultValue != "default" && dimension.defaultValue != "current" ? Membership::Match : Membership::Outside;
    }
    bool undetermined = dimension.values.empty();
    bool selectedInterval = false;
    bool explicitlyNamed = false;
    for (const auto& item : dimension.values)
    {
        bool interval = false;
        const auto membership = MatchItem(item, rules.kind, value, interval);
        if (interval && item == value)
        {
            selectedInterval = true;
        }
        if (membership == Membership::Match)
        {
            explicitlyNamed = true;
        }
        undetermined = undetermined || membership == Membership::Unknown;
    }
    if (selectedInterval)
    {
        return Membership::Outside;
    }
    if (explicitlyNamed || (dimension.hasDefault && value == dimension.defaultValue))
    {
        return Membership::Match;
    }
    return undetermined ? Membership::Unknown : Membership::Outside;
}
}
}
}
