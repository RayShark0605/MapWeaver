#pragma once

#include "../image/RasterFormat.h"

namespace mapweaver
{
namespace detail
{
/** @brief WMS GetMap 的实际响应编码约定。原格式字符串仍由来源持有并传给 GetMap/GetFeatureInfo。 */
struct WmsRasterFormat
{
    RasterEncoding primary = RasterEncoding::Unknown;
    RasterEncoding alternative = RasterEncoding::Unknown;
    bool mayReturnPngFamily = false;

    /** @return 服务返回的已识别媒体编码是否属于该次选择，未知类型和其他格式不能靠试解码成功。 */
    bool Accepts(const RasterEncoding actual) const
    {
        return actual != RasterEncoding::Unknown && (actual == primary || actual == alternative || (mayReturnPngFamily && IsPngFamily(actual)));
    }
};

/** @brief 只比较已列的厂商选择名，不将带未知参数的厂商名、实际 Content-Type 或其他协议的 FORMAT 加入白名单。 */
inline bool IsWmsFormatToken(const std::string& format, const char* token)
{
    const auto first = format.find_first_not_of(" \t");
    const auto last = format.find_last_not_of(" \t");
    const auto length = std::char_traits<char>::length(token);
    if (first == std::string::npos || last - first + 1 != length)
    {
        return false;
    }
    for (std::size_t index = 0; index < length; index++)
    {
        const auto character = format[first + index];
        if ((character >= 'A' && character <= 'Z' ? character + 'a' - 'A' : character) != token[index])
        {
            return false;
        }
    }
    return true;
}

/** @brief 将已声明的 WMS GetMap 选择映射到实际编码；厂商组合只扩展请求名，不是新的解码器或响应 MIME 别名。 */
inline WmsRasterFormat GetWmsRasterFormat(const std::string& format)
{
    const auto encoding = GetRasterEncoding(format);
    if (encoding != RasterEncoding::Unknown)
    {
        return {encoding, RasterEncoding::Unknown, IsPngFamily(encoding)};
    }
    if (IsWmsFormatToken(format, "image/png8"))
    {
        return {RasterEncoding::Png, RasterEncoding::Unknown, false};
    }
    if (IsWmsFormatToken(format, "image/vnd.jpeg-png") || IsWmsFormatToken(format, "image/vnd.jpeg-png8"))
    {
        return {RasterEncoding::Png, RasterEncoding::Jpeg, false};
    }
    return {};
}

/** @return WMS 能否使用服务实际声明的这个 GetMap FORMAT。 */
inline bool IsSupportedWmsRasterFormat(const std::string& format)
{
    return GetWmsRasterFormat(format).primary != RasterEncoding::Unknown;
}
}
}
