#pragma once

#include "warp/OperationBridge.h"
#include <cstdint>

/** @brief 仅测试的POD观察；文本比较在私有侧完成，不传出异常对象或what指针。 */
struct OperationFixtureErrorStats
{
    std::uint64_t usedBytes[4];
    std::uint32_t textMatches[4];
    std::uint32_t numObservations;
};

// 仅测试的非抛出POD接缝；拥有型C++对象始终在私有侧构造/销毁。
extern "C"
{
std::uint32_t OperationFixtureCreate(void** output) noexcept;
std::uint64_t OperationFixtureChecksum(const void* value) noexcept;
void OperationFixtureDestroy(void* value) noexcept;
std::uint32_t OperationFixtureAllocationProtocol(std::uint32_t mode) noexcept;
std::uint32_t OperationFixtureCAllocation(void* ledger) noexcept;
std::uint32_t OperationFixtureMemoryForms(std::uint32_t mode, void* ledger) noexcept;
std::uint32_t OperationFixtureErrorCopies(const char* message, void* ledger, OperationFixtureErrorStats* statistics) noexcept;
std::uint32_t OperationFixtureLengthError(void* ledger, OperationFixtureErrorStats* statistics) noexcept;
mapweaver::detail::OperationStatus OperationFixtureRunBoundary(std::uint32_t mode, const char* message, std::uint64_t* output, mapweaver::detail::OperationError* error) noexcept;
// 由C++14测试宿主定义的固定只读、非抛出观察桥；不接收任意用户callback。
std::uint64_t OperationFixtureReadUsed(void* ledger) noexcept;
}
