#pragma once

#include <string>

namespace mapweaver
{
namespace detail
{
/**
 * @brief 识别PNG媒体类型，包括服务声明的mode等参数；不改变原格式字符串或请求值。
 * @details 只决定编码入口。实际尺寸、样本布局、颜色声明及资源仍由解码器验证，
 * 不能据此把16位/未知颜色配置等输入伪装成已支持。
 */
inline bool IsPngMediaType(const std::string& format)
{
    const auto separator = format.find(';');
    const auto end = separator == std::string::npos ? format.size() : separator;
    const auto first = format.find_first_not_of(" \t");
    if (first == std::string::npos || first >= end)
    {
        return false;
    }
    auto last = end;
    while (last > first && (format[last - 1] == ' ' || format[last - 1] == '\t'))
    {
        last--;
    }
    const std::string expected = "image/png";
    if (last - first != expected.size())
    {
        return false;
    }
    for (std::size_t index = 0; index < expected.size(); index++)
    {
        const auto value = format[first + index];
        if ((value >= 'A' && value <= 'Z' ? value + 'a' - 'A' : value) != expected[index])
        {
            return false;
        }
    }
    return true;
}
} // namespace detail
} // namespace mapweaver
