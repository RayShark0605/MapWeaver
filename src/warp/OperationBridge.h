#pragma once

#include <cstddef>
#include <cstdint>

namespace mapweaver
{
namespace detail
{
/** @brief 私有操作接缝状态；不是公开SDK状态，也不签发资源或数学准入。 */
enum class OperationStatus : std::uint32_t
{
    Ok,
    InvalidArgument,
    ResourceExhausted,
    Canceled,
    DeadlineExceeded,
    NativeFailure
};

/**
 * @brief 不抛异常的原账本提供者；借用值不自动延长userData寿命。
 * @details 使用者须先retain，最后一次free结束后release。allocate接收正字节数和二次幂对齐，
 * 失败返回空；free只接受该提供者的合法块。所有回调均须不抛异常。
 * C++14中不把noexcept写进函数指针类型，实际实现仍声明noexcept。
 */
struct OperationMemoryProvider
{
    void* userData;
    void* (*allocate)(void* userData, std::size_t numBytes, std::size_t alignment);
    void (*free)(void* userData, void* memory);
    void (*retain)(void* userData);
    void (*release)(void* userData);
};

/** @brief 仅本次同步调用借用的停止回调；不随内存块、共享代或其他任务保存。 */
struct OperationStopProvider
{
    void* userData;
    OperationStatus (*check)(void* userData);
};

/** @brief 调用者提供错误缓冲，capacity含终止符；不跨接缝传拥有型标准库对象。 */
struct OperationError
{
    OperationStatus status;
    char* message;
    std::size_t capacity;
};
} // namespace detail
} // namespace mapweaver

/**
 * @brief 私有原生代码的分配协议，不替换宿主C/CRT入口。
 * @details 新申请必须处于有效OperationScope；零长度取一个可释放字节。
 * free和size只接受本接缝返回的合法存活块，空指针允许；不验证任意外来地址。
 * realloc始终向旧块原提供者申请重叠峰值，失败保留旧块，零长度真实释放。
 */
extern "C"
{
void* MapWeaverOperationMalloc(std::size_t numBytes) noexcept;
void* MapWeaverOperationCalloc(std::size_t count, std::size_t numBytes) noexcept;
void* MapWeaverOperationAlignedMalloc(std::size_t numBytes, std::size_t alignment) noexcept;
void* MapWeaverOperationRealloc(void* memory, std::size_t numBytes) noexcept;
void MapWeaverOperationFree(void* memory) noexcept;
std::size_t MapWeaverOperationAllocationSize(const void* memory) noexcept;
/** @brief 检查当前同步Scope的首失败/停止；缺Scope返回InvalidArgument，不创建隐含拥有者。 */
mapweaver::detail::OperationStatus MapWeaverOperationCheckStop() noexcept;
/** @brief 登记当前Scope首失败，未知状态归NativeFailure；不捕获或传递异常对象。 */
mapweaver::detail::OperationStatus MapWeaverOperationFail(mapweaver::detail::OperationStatus failure) noexcept;
/**
 * @brief 读取当前同步Scope的私有数值错误槽，缺Scope/停止/空输出明确失败。
 * @details 错误槽初值0，不是宿主errno或PROJ context状态；失败不改valueOut。
 * 不返回内部地址、不申请堆，不允许将槽状态保存为跨POD调用的隐含协议。
 */
mapweaver::detail::OperationStatus MapWeaverOperationReadErrno(std::int32_t* valueOut) noexcept;
/** @brief 原Scope仍合法且未失败时写私有错误槽；不改宿主errno或覆盖操作首失败。 */
mapweaver::detail::OperationStatus MapWeaverOperationWriteErrno(std::int32_t value) noexcept;
/** @brief 仅写固定有界诊断，不申请内存、不回显原生文本；error为空允许，容量包含终止符。 */
void MapWeaverOperationWriteError(mapweaver::detail::OperationStatus status, mapweaver::detail::OperationError* error) noexcept;
}
