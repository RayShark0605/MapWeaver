#pragma once

#include "../budget/BudgetLedger.h"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace mapweaver
{
namespace detail
{
struct KernelMemoryState;

/**
 * @brief 私有核的原账本分配域；门面复制不重复计量，真实块保留原域至最后free。
 * @details 本类不设置宿主allocator，也不是GDAL全部分配已经覆盖的证明。
 * 域元数据和每块物理容量/对齐填充先预留，后端未使用的保留内存不提前退额。
 */
class KernelMemoryDomain
{
public:
    /** @brief 保留域元数据；账本不足或实际分配失败抛std::bad_alloc，由上层受控入口封闭。 */
    explicit KernelMemoryDomain(BudgetLedger ledger);
    /** @return 借用的分配身份；调用Allocate期间必须保留本域门面或其合法副本。 */
    void* GetUserData() const noexcept;
    /** @return 当前仍存活的块数/调用者请求字节；不等于账本含元数据的计量字节。 */
    std::uint64_t GetNumLiveBlocks() const noexcept;
    std::uint64_t GetNumLiveBytes() const noexcept;
    std::uint64_t GetNumDeniedAllocations() const noexcept;
    /** @brief 分配正的字节数及二的幂对齐；拒额、溢出或无效输入返回空，不跨C边界抛异常。 */
    static void* Allocate(void* userData, std::size_t numBytes, std::size_t alignment) noexcept;
    /**
     * @brief 释放本分配器仍拥有的块；空指针合法，其他外部/重复释放地址不合法。
     * @details userData不重定向归属；任意合法线程可在门面消失后释放保留块。
     */
    static void Free(void* userData, void* memory) noexcept;
    /** @brief 已有块扩缩保持原账本；失败保留旧块/字节，零尺寸真实释放。 */
    static void* Reallocate(void* userData, void* memory, std::size_t numBytes, std::size_t alignment) noexcept;

private:
    std::shared_ptr<KernelMemoryState> state;
};
} // namespace detail
} // namespace mapweaver
