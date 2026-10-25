#pragma once

#include "warp/OperationBridge.h"
#include <new>
#include <type_traits>

namespace mapweaver
{
namespace detail
{
/**
 * @brief 私有编译域内的异常/状态封闭；不是可从宿主传入函数指针的POD入口。
 * @details callable仅借用本次参数，临时拥有对象须在其返回/展开前清理。
 * 调用者仍负责候选的拥有和最终发布；本门不自动回滚调用者提前写出的数据。
 * free/destroy的无失败清理不受此工作门的缺Scope/停止拒绝约束。
 * @param error 调用者可选诊断缓冲；非零容量必须有有效指针，容量包含终止符。
 * @param callable 当前私有编译域的非拥有工作闭包；返回私有状态，异常在本域销毁。
 * @return 原Scope首失败或最后停止检查；不读取异常what、不跨界保存异常对象。
 */
template<class Callable>
OperationStatus GuardOperation(OperationError* error, Callable&& callable) noexcept
{
    using Work = typename std::remove_reference<Callable>::type;
    static_assert(std::is_trivially_destructible<Work>::value && !std::is_pointer<Work>::value, "Native boundary work must be a local non-owning callable");
    auto status = MapWeaverOperationCheckStop();
    if (status == OperationStatus::Ok && error != nullptr && error->capacity != 0 && error->message == nullptr)
    {
        status = MapWeaverOperationFail(OperationStatus::InvalidArgument);
    }
    if (status == OperationStatus::Ok)
    {
        try
        {
            const auto observed = callable();
            if (observed != OperationStatus::Ok)
            {
                MapWeaverOperationFail(observed);
            }
        }
        catch (const std::bad_alloc&)
        {
            MapWeaverOperationFail(OperationStatus::ResourceExhausted);
        }
        catch (...)
        {
            MapWeaverOperationFail(OperationStatus::NativeFailure);
        }
        // catch对象和callable内部临时对象均已销毁，随后才作最后工作门控。
        status = MapWeaverOperationCheckStop();
    }
    MapWeaverOperationWriteError(status, error);
    return status;
}
} // namespace detail
} // namespace mapweaver
