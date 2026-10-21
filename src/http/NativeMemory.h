#pragma once

#include "../budget/BudgetLedger.h"
#include <atomic>
#include <cstddef>
#include <memory>
#include <utility>

namespace mapweaver
{
namespace detail
{
/**
 * @brief C后端分配域；每块保存原账本租约，释放可来自其他合法线程。
 * @details 显式计量原生堆块/保守元数据及解析线程栈预留，不是进程RSS或OS内部缓冲上限。
 * 私有库进程级共享元数据保留在其物理分配拥有者账本，直到真实释放或正常进程收尾。
 */
struct NativeMemoryDomain
{
    explicit NativeMemoryDomain(BudgetLedger ledger);
    BudgetLedger ledger;
    std::atomic<std::uint64_t> numBytes{0};
    std::atomic<bool> exhausted{false};
};

struct NativeDnsCounter
{
    explicit NativeDnsCounter(AllocationLease lease)
        : lease(std::move(lease))
    {
    }
    AllocationLease lease;
    std::atomic<std::uint32_t> pending{0};
};

struct NativeTransferTag
{
    void* operation;
    std::shared_ptr<NativeDnsCounter> dns;
};

/** @brief 同步嵌套的分配归属；传入的共享引用变量及其值必须覆盖本作用域。 */
class NativeMemoryScope
{
public:
    explicit NativeMemoryScope(const std::shared_ptr<NativeMemoryDomain>& domain) noexcept;
    ~NativeMemoryScope();
    NativeMemoryScope(const NativeMemoryScope&) = delete;
    NativeMemoryScope& operator=(const NativeMemoryScope&) = delete;

private:
    NativeMemoryDomain* previous;
    const std::shared_ptr<NativeMemoryDomain>* previousOwner;
};

Status InitializeNativeBackend(const std::shared_ptr<NativeMemoryDomain>& domain);
void EnsureNativeLifetimeOwner();
void StopNativeThreadState(const std::shared_ptr<NativeMemoryDomain>& domain) noexcept;
void* AllocateNativeBytes(std::size_t numBytes) noexcept;
void FreeNativeBytes(void* memory) noexcept;
} // namespace detail
} // namespace mapweaver
