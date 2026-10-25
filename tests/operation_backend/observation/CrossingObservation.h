#pragma once
#include <cstdint>

// 被否定的裸异常互通路线，仅由显式观察模式编译，禁止进入封闭接受面。
extern "C"
{
std::uint32_t OperationFixtureCatchHostErrorByValue(void (*callback)(const char*), const char* message) noexcept;
std::uint32_t OperationFixtureCatchHostErrorByReference(void (*callback)(const char*), const char* message) noexcept;
std::uint32_t OperationFixtureThrowOwnedErrorToHost(const char* message, std::uint32_t (*catcher)(void (*)(const char*), const char*)) noexcept;
}
