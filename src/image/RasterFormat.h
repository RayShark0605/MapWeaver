#pragma once

#include <string>

namespace mapweaver
{
namespace detail
{
/** @brief 只识别已接入的编码，不用 URL 后缀或本机插件推断实际格式。服务原声明用于构造请求。 */
enum class RasterEncoding
{
    Unknown,
    Png,
    Jpeg,
    Webp,
    Apng,
    Gif,
    Bmp,
    Tiff
};
inline RasterEncoding GetRasterEncoding(const std::string& format)
{
    const auto separator = format.find(';');
    auto end = separator == std::string::npos ? format.size() : separator;
    const auto first = format.find_first_not_of(" \t");
    if (first == std::string::npos || first >= end)
    {
        return RasterEncoding::Unknown;
    }
    while (end > first && (format[end - 1] == ' ' || format[end - 1] == '\t'))
    {
        end--;
    }
    const auto length = end - first;
    const auto matches = [&](const char* expected)
    {
        if (std::char_traits<char>::length(expected) != length)
        {
            return false;
        }
        for (std::size_t index = 0; index < length; index++)
        {
            const auto value = format[first + index];
            if ((value >= 'A' && value <= 'Z' ? value + 'a' - 'A' : value) != expected[index])
            {
                return false;
            }
        }
        return true;
    };
    if (matches("image/png"))
    {
        return RasterEncoding::Png;
    }
    if (matches("image/apng"))
    {
        return RasterEncoding::Apng;
    }
    if (matches("image/jpeg"))
    {
        return RasterEncoding::Jpeg;
    }
    if (matches("image/webp"))
    {
        return RasterEncoding::Webp;
    }
    if (matches("image/gif"))
    {
        return RasterEncoding::Gif;
    }
    if (matches("image/bmp"))
    {
        return RasterEncoding::Bmp;
    }
    return matches("image/tiff") || matches("image/geotiff") ? RasterEncoding::Tiff : RasterEncoding::Unknown;
}
inline bool IsPngMediaType(const std::string& format)
{
    return GetRasterEncoding(format) == RasterEncoding::Png;
}
/** @brief 普通 PNG 声明允许 PNG 第三版的有效动画容器；显式 APNG 仍须由解码后的真实结构证实。 */
inline bool IsPngFamily(const RasterEncoding encoding)
{
    return encoding == RasterEncoding::Png || encoding == RasterEncoding::Apng;
}
inline bool IsRenderedImageType(const std::string& format)
{
    return GetRasterEncoding(format) != RasterEncoding::Unknown;
}
}
}
