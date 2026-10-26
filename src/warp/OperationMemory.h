#pragma once

#include "OperationBridge.h"
#include "../budget/BudgetLedger.h"

namespace mapweaver
{
namespace detail
{
struct OperationMemoryState;

/**
 * @brief C++14原账本拥有层；提供者和真实块可保留到门面销毁之后。
 * @details 门面不可复制，持有一次显式引用；块、对齐填充和租约元数据先预留。
 * 继续使用共享账本，不设置宿主全局allocator；不代表全部PROJ/CRT已纳入。
 */
class OperationMemoryDomain
{
public:
    /** @brief 建立先计量的原域；预算不足或实际申请失败抛std::bad_alloc，由外层封闭。 */
    explicit OperationMemoryDomain(BudgetLedger ledger);
    ~OperationMemoryDomain();
    OperationMemoryDomain(const OperationMemoryDomain&) = delete;
    OperationMemoryDomain& operator=(const OperationMemoryDomain&) = delete;

    /** @return 借用的稳定POD提供者；须保持门面或显式retain直到最后使用。 */
    OperationMemoryProvider GetProvider() const noexcept;

private:
    OperationMemoryState* state;
};

/**
 * @brief 当前线程的同步原生调用域；仅新块和首失败使用本域，旧块仍保留原提供者。
 * @details memory在域内显式retain；stop只借用至域退出，不由任何返回块捕获。
 * 支持同线程栈式嵌套，禁止复制/跨线程销毁；退出不会清扫仍合法存活的块。
 */
class OperationScope
{
public:
    OperationScope(const OperationMemoryProvider& memory, const OperationStopProvider& stop) noexcept;
    ~OperationScope();
    OperationScope(const OperationScope&) = delete;
    OperationScope& operator=(const OperationScope&) = delete;

    /** @brief 检查借用的原停止原因；首个失败不被后续取消、耗尽或异常覆盖。 */
    OperationStatus CheckStop() noexcept;
    void Fail(OperationStatus failure) noexcept;
    OperationStatus GetStatus() const noexcept;
    const OperationMemoryProvider& GetMemoryProvider() const noexcept;
    static OperationScope* GetCurrent() noexcept;

    /** @brief 检查原停止/首失败后读取本栈帧错误整数；失败不写输出，不访问宿主CRT。 */
    OperationStatus ReadNativeErrorNumber(std::int32_t* valueOut) noexcept;
    /** @brief 检查原停止/首失败后写本栈帧错误整数；不改变PROJ context或操作终态。 */
    OperationStatus WriteNativeErrorNumber(std::int32_t value) noexcept;

private:
    OperationMemoryProvider memory;
    OperationStopProvider stop;
    OperationScope* previous;
    OperationStatus status = OperationStatus::Ok;
    std::int32_t nativeErrorNumber = 0;
    bool retained = false;
};
} // namespace detail
} // namespace mapweaver
