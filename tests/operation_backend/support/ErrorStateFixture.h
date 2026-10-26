#pragma once

#include "warp/OperationBridge.h"
#include <cstdint>

namespace mapweaver_operation_test
{
/** @brief 独立测试的固定POD观察；仅全部步骤成功后写入。 */
struct ErrorStateObservation
{
    std::int32_t before;
    std::int32_t after;
};
}

extern "C"
{
/** @brief 仅测试的具名C++14非抛出暂停点；不作为产品的任意宿主回调接口。 */
mapweaver::detail::OperationStatus OperationErrorStateFixturePause(void* userData) noexcept;
/** @brief C++17夹具只经POD读写当前C++14 Scope，不构造PROJ或传出拥有对象。 */
mapweaver::detail::OperationStatus OperationErrorStateFixtureRun(std::int32_t value, void* userData, mapweaver_operation_test::ErrorStateObservation* output) noexcept;
}
