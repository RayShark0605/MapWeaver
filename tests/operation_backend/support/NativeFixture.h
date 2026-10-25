#pragma once

#include <cstdint>

// 仅测试的POD接缝；拥有型C++对象始终在私有侧构造/销毁。
extern "C"
{
std::uint32_t OperationFixtureCreate(void** output) noexcept;
std::uint64_t OperationFixtureChecksum(const void* value) noexcept;
void OperationFixtureDestroy(void* value) noexcept;
std::uint32_t OperationFixtureAllocationProtocol(std::uint32_t mode) noexcept;
std::uint32_t OperationFixtureCatchHost(void (*callback)()) noexcept;
std::uint32_t OperationFixtureThrowToHost(std::uint32_t (*catcher)(void (*)())) noexcept;
std::uint32_t OperationFixtureCAllocation(void* userData, std::uint64_t (*getUsed)(void*)) noexcept;
std::uint32_t OperationFixtureMemoryForms(std::uint32_t mode, void* userData, std::uint64_t (*getUsed)(void*)) noexcept;
}
