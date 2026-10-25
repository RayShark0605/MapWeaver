#include "NativeFixture.h"
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
struct NativeValue
{
    std::string text = std::string(4096, 'a');
    std::vector<int> numbers = std::vector<int>(257, 31);
    std::shared_ptr<int> shared = std::make_shared<int>(73);
};

struct ThrowingValue
{
    ThrowingValue()
    {
        throw std::runtime_error("constructor failed");
    }
    unsigned char bytes[128];
};

struct alignas(64) AlignedValue
{
    unsigned char bytes[64];
};

void ThrowPrivateException()
{
    throw std::bad_alloc();
}

void ThrowPrivateOwnedError(const char* message)
{
    throw std::runtime_error(message);
}
}

std::uint32_t OperationFixtureCatchHostErrorByValue(void (*callback)(const char*), const char* message) noexcept
{
    try
    {
        callback(message);
    }
    catch (std::runtime_error error)
    {
        return std::strcmp(error.what(), message) == 0 ? 1 : 0;
    }
    catch (...)
    {
        return 0;
    }
    return 0;
}

std::uint32_t OperationFixtureThrowOwnedErrorToHost(const char* message, std::uint32_t (*catcher)(void (*)(const char*), const char*)) noexcept
{
    try
    {
        return catcher(ThrowPrivateOwnedError, message);
    }
    catch (...)
    {
        return 0;
    }
}

std::uint32_t OperationFixtureCatchHostErrorByReference(void (*callback)(const char*), const char* message) noexcept
{
    try
    {
        callback(message);
    }
    catch (const std::runtime_error& error)
    {
        return std::strcmp(error.what(), message) == 0 ? 1 : 0;
    }
    catch (...)
    {
        return 0;
    }
    return 0;
}

std::uint32_t OperationFixtureErrorCopies(const char* message, void* userData, void (*observe)(void*, std::uint32_t, const char*)) noexcept
{
    try
    {
        const std::runtime_error original(message);
        observe(userData, 0, original.what());
        {
            const std::runtime_error copy(original);
            observe(userData, 1, copy.what());
            std::runtime_error assigned("previous");
            assigned = original;
            observe(userData, 2, assigned.what());
        }
        observe(userData, 3, original.what());
        return 1;
    }
    catch (...)
    {
        return 0;
    }
}

std::uint32_t OperationFixtureLengthError(void* userData, void (*observe)(void*, std::uint32_t, const char*)) noexcept
{
    try
    {
        std::string text;
        text.reserve(std::numeric_limits<std::size_t>::max());
    }
    catch (const std::length_error& error)
    {
        observe(userData, 0, error.what());
        return 1;
    }
    catch (...)
    {
        return 0;
    }
    return 0;
}

std::uint32_t OperationFixtureCreate(void** output) noexcept
{
    *output = nullptr;
    try
    {
        *output = new NativeValue();
        return 0;
    }
    catch (const std::bad_alloc&)
    {
        return 1;
    }
    catch (...)
    {
        return 2;
    }
}

std::uint64_t OperationFixtureChecksum(const void* value) noexcept
{
    const auto* const object = static_cast<const NativeValue*>(value);
    return object->text.size() + object->numbers.size() + *object->shared;
}

void OperationFixtureDestroy(void* value) noexcept
{
    delete static_cast<NativeValue*>(value);
}

std::uint32_t OperationFixtureAllocationProtocol(const std::uint32_t mode) noexcept
{
    try
    {
        if (mode == 0)
        {
            void* const memory = ::operator new(std::numeric_limits<std::size_t>::max(), std::nothrow);
            const bool refused = memory == nullptr;
            ::operator delete(memory, std::nothrow);
            return refused ? 1 : 0;
        }
        if (mode == 1)
        {
            auto* const memory = new ThrowingValue();
            delete memory;
            return 0;
        }
        if (mode == 2)
        {
            auto* const memory = new AlignedValue{};
            const bool aligned = reinterpret_cast<std::uintptr_t>(memory) % 64 == 0;
            delete memory;
            return aligned ? 1 : 0;
        }
        throw std::bad_alloc();
    }
    catch (const std::runtime_error&)
    {
        return mode == 1 ? 1 : 0;
    }
    catch (const std::bad_alloc&)
    {
        return mode == 3 ? 1 : 0;
    }
    catch (...)
    {
        return 0;
    }
}

std::uint32_t OperationFixtureCatchHost(void (*callback)()) noexcept
{
    try
    {
        callback();
        return 0;
    }
    catch (const std::runtime_error&)
    {
        return 1;
    }
    catch (...)
    {
        return 0;
    }
}

std::uint32_t OperationFixtureCAllocation(void* userData, std::uint64_t (*getUsed)(void*)) noexcept
{
    const auto before = getUsed(userData);
    void* const memory = std::calloc(4, 32);
    if (memory == nullptr)
    {
        return 0;
    }
    const bool charged = getUsed(userData) > before + 128;
    void* const replacement = std::realloc(memory, 256);
    const bool grown = replacement != nullptr && getUsed(userData) > before + 256;
    std::free(replacement == nullptr ? memory : replacement);
    return charged && grown && getUsed(userData) == before ? 1 : 0;
}

std::uint32_t OperationFixtureThrowToHost(std::uint32_t (*catcher)(void (*)())) noexcept
{
    try
    {
        return catcher(ThrowPrivateException);
    }
    catch (...)
    {
        return 0;
    }
}

std::uint32_t OperationFixtureMemoryForms(const std::uint32_t mode, void* userData, std::uint64_t (*getUsed)(void*)) noexcept
{
    constexpr auto alignment = static_cast<std::align_val_t>(64);
    const auto before = getUsed(userData);
    void* memory = nullptr;
    try
    {
        switch (mode)
        {
        case 0: case 8: memory = ::operator new(128); break;
        case 1: case 9: memory = ::operator new[](128); break;
        case 2: memory = ::operator new(128, std::nothrow); break;
        case 3: memory = ::operator new[](128, std::nothrow); break;
        case 4: case 10: memory = ::operator new(128, alignment); break;
        case 5: case 11: memory = ::operator new[](128, alignment); break;
        case 6: memory = ::operator new(128, alignment, std::nothrow); break;
        case 7: memory = ::operator new[](128, alignment, std::nothrow); break;
        default: return 0;
        }
        if (memory == nullptr)
        {
            return 0;
        }
        const bool charged = getUsed(userData) > before + 128;
        const bool aligned = (mode < 4 || mode == 8 || mode == 9) || reinterpret_cast<std::uintptr_t>(memory) % 64 == 0;
        switch (mode)
        {
        case 0: ::operator delete(memory); break;
        case 1: ::operator delete[](memory); break;
        case 2: ::operator delete(memory, std::nothrow); break;
        case 3: ::operator delete[](memory, std::nothrow); break;
        case 4: ::operator delete(memory, alignment); break;
        case 5: ::operator delete[](memory, alignment); break;
        case 6: ::operator delete(memory, alignment, std::nothrow); break;
        case 7: ::operator delete[](memory, alignment, std::nothrow); break;
        case 8: ::operator delete(memory, std::size_t(128)); break;
        case 9: ::operator delete[](memory, std::size_t(128)); break;
        case 10: ::operator delete(memory, std::size_t(128), alignment); break;
        case 11: ::operator delete[](memory, std::size_t(128), alignment); break;
        default: return 0;
        }
        return charged && aligned && getUsed(userData) == before ? 1 : 0;
    }
    catch (...)
    {
        return 0;
    }
}
