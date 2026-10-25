#pragma once

#include "warp/OperationBridge.h"

namespace mapweaver
{
namespace detail
{
/**
 * @brief 私有编译域内的不可变对象构造目录，不是接受宿主任意回调的接缝。
 * @details construct须在本私有域内封闭异常；完整物化后立即置constructed。
 * 返回失败但已完整构造的对象仍由控制器析构；未完整构造的局部资源由构造回调回滚。
 * destroy不抛出、不申请新对象，不因停止略过清理。userData不得保存任务停止对象。
 * 目录、回调和userData须保持到本代最后真实释放，正式后端使用固定模块目录。
 */
struct OperationEpochEntry
{
    std::size_t numBytes;
    std::size_t alignment;
    void* userData;
    OperationStatus (*construct)(void* epoch, void* storage, void* userData, bool* constructed);
    void (*destroy)(void* storage, void* userData);
};

/** @brief 固定目录的借用视图；存储及内容在全部代租约退出前不得改变。 */
struct OperationEpochDirectory
{
    const OperationEpochEntry* entries;
    std::size_t numEntries;
};

/**
 * @brief 在当前OperationScope内取得完整初始化的代租约，失败输出为空。
 * @details 代头、槽和全部对象存储先由首次初始化者原账本计量；Ready后不再增长。
 * 等待者检查自己的原停止/期限；失败初始化真实回滚后可在同进程重试。
 * 每次成功必须对应一次ReleaseOperationEpoch，未建真实PROJ目录不构成后端准入。
 */
OperationStatus AcquireOperationEpoch(const OperationEpochDirectory& directory, void** epochOut) noexcept;

/**
 * @brief 按固定索引读取本代对象；仅初始化线程可递归构造尚未完成的依赖。
 * @details 依赖环失败；完成顺序决定回滚顺序。同代地址保持，不能越过租约寿命保存裸指针。
 * 析构线程允许读取仍存活的已完成依赖，不新构造、不要求活动Scope。
 */
OperationStatus GetOperationEpochObject(void* epoch, std::size_t index, void** objectOut) noexcept;

/**
 * @brief 仅借用已整体发布的只读对象，不递归构造、不取控制门、不等待。
 * @details 调用者必须已持有合法代租约和本次Scope；Initializing中的半完成槽不能作为就绪视图。
 * 当前真实析构线程可读取仍存活依赖且不受停止阻断。失败输出为空，首原因沿原Scope保持。
 * 本函数不代表真实PROJ目录已存在；只供后续不抛出查询接入完整目录后使用。
 */
OperationStatus BorrowOperationEpochObject(void* epoch, std::size_t index, const void** objectOut) noexcept;

/**
 * @brief 释放一份合法代租约，最后拥有者逆完成顺序清理并真实free后才开放下一代。
 * @details 可在任意合法调用线程/缺Scope/停止后执行；不等待其他拥有者主动退出。
 * 最后清理同步发生于本调用线程，正式拥有层须按既有后台收束契约调用，不用于GUI析构join。
 */
void ReleaseOperationEpoch(void* epoch) noexcept;
} // namespace detail
} // namespace mapweaver
