#include "NativeFixture.h"
#include "warp/native/OperationBoundary.h"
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

std::uint32_t OperationFixtureCAllocation(void* userData) noexcept
{
    const auto before = OperationFixtureReadUsed(userData);
    void* const memory = std::calloc(4, 32);
    if (memory == nullptr)
    {
        return 0;
    }
    const bool charged = OperationFixtureReadUsed(userData) > before + 128;
    void* const replacement = std::realloc(memory, 256);
    const bool grown = replacement != nullptr && OperationFixtureReadUsed(userData) > before + 256;
    std::free(replacement == nullptr ? memory : replacement);
    return charged && grown && OperationFixtureReadUsed(userData) == before ? 1 : 0;
}

std::uint32_t OperationFixtureMemoryForms(const std::uint32_t mode, void* userData) noexcept
{
    constexpr auto alignment = static_cast<std::align_val_t>(64);
    const auto before = OperationFixtureReadUsed(userData);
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
        const bool charged = OperationFixtureReadUsed(userData) > before + 128;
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
        return charged && aligned && OperationFixtureReadUsed(userData) == before ? 1 : 0;
    }
    catch (...)
    {
        return 0;
    }
}

namespace
{
void ObserveError(void* ledger, OperationFixtureErrorStats* statistics, const std::uint32_t stage, const char* message, const char* expected) noexcept
{
    statistics->usedBytes[stage] = OperationFixtureReadUsed(ledger);
    statistics->textMatches[stage] = message != nullptr && (expected == nullptr ? message[0] != '\0' : std::strcmp(message, expected) == 0);
    statistics->numObservations++;
}

std::uint64_t RunBoundaryWork(const std::uint32_t mode, const char* message)
{
    if (mode == 0)
    {
        const NativeValue value;
        return value.text.size() + value.numbers.size() + *value.shared;
    }
    if (mode == 1)
    {
        throw std::runtime_error(message);
    }
    if (mode == 2)
    {
        std::string text;
        text.reserve(std::numeric_limits<std::size_t>::max());
    }
    if (mode == 3)
    {
        throw std::bad_alloc();
    }
    if (mode == 4)
    {
        try
        {
            throw std::runtime_error(message);
        }
        catch (const std::runtime_error error)
        {
            const std::runtime_error copied(error);
            return std::strcmp(error.what(), message) == 0 && std::strcmp(copied.what(), message) == 0 ? 17 : 0;
        }
    }
    return 0;
}
}

std::uint32_t OperationFixtureErrorCopies(const char* message, void* ledger, OperationFixtureErrorStats* statistics) noexcept
{
    try
    {
        const std::runtime_error original(message);
        ObserveError(ledger, statistics, 0, original.what(), message);
        {
            const std::runtime_error copy(original);
            ObserveError(ledger, statistics, 1, copy.what(), message);
            std::runtime_error assigned("previous");
            assigned = original;
            ObserveError(ledger, statistics, 2, assigned.what(), message);
        }
        ObserveError(ledger, statistics, 3, original.what(), message);
        return 1;
    }
    catch (...)
    {
        return 0;
    }
}

std::uint32_t OperationFixtureLengthError(void* ledger, OperationFixtureErrorStats* statistics) noexcept
{
    try
    {
        std::string text;
        text.reserve(std::numeric_limits<std::size_t>::max());
    }
    catch (const std::length_error& error)
    {
        ObserveError(ledger, statistics, 0, error.what(), nullptr);
        return 1;
    }
    catch (...)
    {
        return 0;
    }
    return 0;
}

mapweaver::detail::OperationStatus OperationFixtureRunBoundary(const std::uint32_t mode, const char* message, std::uint64_t* output, mapweaver::detail::OperationError* error) noexcept
{
    std::uint64_t candidate = 0;
    const auto status = mapweaver::detail::GuardOperation(error, [&]()
    {
        if (output == nullptr || message == nullptr || mode > 4)
        {
            return mapweaver::detail::OperationStatus::InvalidArgument;
        }
        candidate = RunBoundaryWork(mode, message);
        return mapweaver::detail::OperationStatus::Ok;
    });
    if (status == mapweaver::detail::OperationStatus::Ok)
    {
        *output = candidate;
    }
    return status;
}
