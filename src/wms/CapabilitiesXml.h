#pragma once

#include "../http/NativeMemory.h"
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace mapweaver
{
namespace detail
{
/** @brief 仅供同步XML临时树使用；每次分配归属当前原生域，释放跟随原拥有者。 */
template <class Value>
class XmlAllocator
{
public:
    using value_type = Value;
    XmlAllocator() noexcept = default;
    template <class Other>
    XmlAllocator(const XmlAllocator<Other>&) noexcept
    {
    }
    Value* allocate(const std::size_t count)
    {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(Value))
        {
            throw std::bad_alloc();
        }
        auto* const memory = static_cast<Value*>(AllocateNativeBytes(count * sizeof(Value)));
        if (!memory)
        {
            throw std::bad_alloc();
        }
        return memory;
    }
    void deallocate(Value* memory, std::size_t) noexcept
    {
        FreeNativeBytes(memory);
    }
};
template <class First, class Second>
bool operator==(const XmlAllocator<First>&, const XmlAllocator<Second>&) noexcept
{
    return true;
}
template <class First, class Second>
bool operator!=(const XmlAllocator<First>&, const XmlAllocator<Second>&) noexcept
{
    return false;
}
using XmlString = std::basic_string<char, std::char_traits<char>, XmlAllocator<char>>;
template <class Value>
using XmlVector = std::vector<Value, XmlAllocator<Value>>;

struct XmlNode
{
    XmlString name;
    XmlString text;
    XmlVector<std::pair<XmlString, XmlString>> attributes;
    XmlVector<std::size_t> children;
};
struct CapabilitiesXmlDocument
{
    XmlVector<XmlNode> nodes;
    XmlString doctype;
    bool safeVendorDoctype = false;
};
} // namespace detail
} // namespace mapweaver
