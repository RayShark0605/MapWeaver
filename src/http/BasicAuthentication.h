#pragma once

#include <mapweaver/ConnectionAuthentication.h>

namespace mapweaver
{
namespace detail
{
/** @brief 一次实际 401 Basic challenge；不将代理的 407 当作源站挑战。 */
struct BasicOffer
{
    std::string realm;
    bool utf8 = false;
};
bool SelectBasicOffer(const std::vector<std::string>& headers, const std::string& expectedRealm, BasicOffer& selected);
bool IsBasicUtf8(const std::string& input);
/** @brief 用户提供的 UTF-8 转为单次挑战要求的字节；不能表示为 Latin-1 时失败，不替换字符。 */
bool EncodeBasicInput(const std::string& input, bool utf8, bool normalize, std::string& output);
}
}
