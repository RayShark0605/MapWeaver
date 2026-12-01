#include "BasicAuthentication.h"
#include <algorithm>
#include <cstdint>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace mapweaver
{
namespace detail
{
namespace
{
bool Token(const char character)
{
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || (character != 0 && std::string("!#$%&'*+-.^_`|~").find(character) != std::string::npos);
}
std::string Lower(std::string text)
{
    for (auto& character : text)
    {
        if (character >= 'A' && character <= 'Z')
        {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return text;
}
void Space(const std::string& text, std::size_t& cursor)
{
    while (cursor < text.size() && (text[cursor] == ' ' || text[cursor] == '\t'))
    {
        cursor++;
    }
}
std::string Word(const std::string& text, std::size_t& cursor)
{
    const auto begin = cursor;
    while (cursor < text.size() && Token(text[cursor]))
    {
        cursor++;
    }
    return text.substr(begin, cursor - begin);
}
bool Parameter(const std::string& text, std::size_t& cursor, std::string& value)
{
    Space(text, cursor);
    if (cursor == text.size() || text[cursor++] != '=')
    {
        return false;
    }
    Space(text, cursor);
    if (cursor == text.size() || text[cursor] != '"')
    {
        value = Word(text, cursor);
        return !value.empty();
    }
    cursor++;
    while (cursor < text.size())
    {
        char character = text[cursor++];
        if (character == '"')
        {
            return true;
        }
        if (character == '\\')
        {
            if (cursor == text.size())
            {
                return false;
            }
            character = text[cursor++];
        }
        if (static_cast<unsigned char>(character) < 32 || character == 127)
        {
            return false;
        }
        value.push_back(character);
    }
    return false;
}
bool NextScalar(const std::string& input, std::size_t& cursor, std::uint32_t& value)
{
    const auto first = static_cast<unsigned char>(input[cursor++]);
    if (first < 128)
    {
        value = first;
        return value >= 32 && value != 127;
    }
    const unsigned size = first >= 0xc2 && first <= 0xdf ? 1 : first >= 0xe0 && first <= 0xef ? 2 : first >= 0xf0 && first <= 0xf4 ? 3 : 0;
    if (!size || size > input.size() - cursor)
    {
        return false;
    }
    value = first & (size == 1 ? 0x1f : size == 2 ? 0xf : 7);
    for (unsigned index = 0; index < size; index++)
    {
        const auto byte = static_cast<unsigned char>(input[cursor++]);
        if ((byte & 0xc0) != 0x80)
        {
            return false;
        }
        value = (value << 6) | (byte & 0x3f);
    }
    return value >= (size == 1 ? 0x80u : size == 2 ? 0x800u : 0x10000u) && value <= 0x10ffffu && !(value >= 0xd800 && value <= 0xdfff);
}
}
bool SelectBasicOffer(const std::vector<std::string>& headers, const std::string& expected, BasicOffer& selected)
{
    std::vector<BasicOffer> offers;
    for (const auto& text : headers)
    {
        bool basic = false, hasRealm = false, hasCharset = false;
        BasicOffer offer;
        const auto finish = [&]
        {
            if (basic && hasRealm && (expected.empty() || offer.realm == expected))
            {
                offers.push_back(offer);
            }
            basic = hasRealm = hasCharset = false;
            offer = {};
        };
        for (std::size_t cursor = 0; cursor < text.size();)
        {
            Space(text, cursor);
            if (cursor == text.size()) { break; }
            if (text[cursor] == ',') { cursor++; continue; }
            auto word = Word(text, cursor);
            if (word.empty()) { return false; }
            Space(text, cursor);
            if (cursor == text.size() || text[cursor] != '=')
            {
                finish();
                basic = Lower(word) == "basic";
                if (!basic)
                {
                    // 其他机制可使用 token68；跳到此挑战第一个未被引号包住的逗号。
                    bool quoted = false;
                    while (cursor < text.size() && (quoted || text[cursor] != ','))
                    {
                        const char character = text[cursor++];
                        if (quoted && character == '\\' && cursor < text.size()) { cursor++; }
                        else if (character == '"') { quoted = !quoted; }
                    }
                    if (quoted) { return false; }
                    continue;
                }
                word = Word(text, cursor);
                if (word.empty()) { return false; }
            }
            std::string value;
            if (!Parameter(text, cursor, value)) { return false; }
            Space(text, cursor);
            if (cursor < text.size() && text[cursor] != ',') { return false; }
            const auto name = Lower(word);
            if (basic && name == "realm")
            {
                if (hasRealm) { return false; }
                hasRealm = true;
                offer.realm = std::move(value);
            }
            else if (basic && name == "charset")
            {
                if (hasCharset || Lower(value) != "utf-8") { return false; }
                hasCharset = true;
                offer.utf8 = true;
            }
        }
        finish();
    }
    if (offers.empty() || std::any_of(offers.begin(), offers.end(), [&](const BasicOffer& item) { return item.realm != offers.front().realm || item.utf8 != offers.front().utf8; }))
    {
        return false;
    }
    selected = offers.front();
    return true;
}
bool IsBasicUtf8(const std::string& input)
{
    std::uint32_t scalar;
    for (std::size_t cursor = 0; cursor < input.size();)
    {
        if (!NextScalar(input, cursor, scalar)) { return false; }
    }
    return true;
}
bool EncodeBasicInput(const std::string& input, const bool utf8, const bool normalize, std::string& output)
{
    if (utf8)
    {
#ifdef _WIN32
        if (normalize && std::any_of(input.begin(), input.end(), [](const unsigned char value) { return value >= 128; }))
        {
            const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()), nullptr, 0);
            if (count <= 0) { return false; }
            std::wstring wide(static_cast<std::size_t>(count), L'\0');
            if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()), &wide[0], count) != count) { return false; }
            const auto required = NormalizeString(NormalizationC, wide.data(), count, nullptr, 0);
            if (required <= 0) { SecureZeroMemory(&wide[0], wide.size() * sizeof(wchar_t)); return false; }
            std::wstring normalized(static_cast<std::size_t>(required), L'\0');
            const auto length = NormalizeString(NormalizationC, wide.data(), count, &normalized[0], required);
            SecureZeroMemory(&wide[0], wide.size() * sizeof(wchar_t));
            const auto bytes = length <= 0 ? 0 : WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, normalized.data(), length, nullptr, 0, nullptr, nullptr);
            if (bytes > 0)
            {
                output.resize(static_cast<std::size_t>(bytes));
            }
            const bool ok = bytes > 0 && WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, normalized.data(), length, &output[0], bytes, nullptr, nullptr) == bytes;
            SecureZeroMemory(&normalized[0], normalized.size() * sizeof(wchar_t));
            return ok;
        }
#else
        // 独立 SDK 输入契约为 NFC；正式 Qt 入口会规范化。Linux 还未作本批平台验收。
        static_cast<void>(normalize);
#endif
        output = input;
        return true;
    }
    output.clear();
    output.reserve(input.size());
    for (std::size_t cursor = 0; cursor < input.size();)
    {
        std::uint32_t value;
        if (!NextScalar(input, cursor, value) || value > 255) { return false; }
        output.push_back(static_cast<char>(value));
    }
    return true;
}
}
}
