#pragma once

#include "KernelMemory.h"
#include "../runtime/RuntimeState.h"
#include <boost/multiprecision/cpp_int.hpp>
#include <cstddef>
#include <cstdint>
#include <climits>
#include <limits>
#include <type_traits>

namespace mapweaver
{
namespace detail
{
/** @brief 私有数值失败，不拥有诊断字符串；不得越过外层Result/C核边界。 */
enum class ExactFailureCode
{
    InvalidArgument,
    NotReady,
    ResourceExhausted,
    Canceled,
    DeadlineExceeded,
    PrecisionNotMet,
    BackendFailure
};

class ExactArithmeticFailure
{
public:
    explicit ExactArithmeticFailure(ExactFailureCode code) noexcept : code(code)
    {
    }
    ExactFailureCode GetCode() const noexcept
    {
        return code;
    }
private:
    ExactFailureCode code;
};

/** @brief 每个数值工作域的资源上限；位数/操作数与物理字节预算分别约束。 */
struct ExactArithmeticLimits
{
    std::uint32_t numMaxIntegerBits = 8192; ///< 规范化整数上限，同时约束动态limb容量（向整limb取整）；固定内联工作区为128位。
    std::uint64_t numMaxOperations = 1000000;
    std::size_t numMaxAllocationBytes = 65536; ///< 单块请求连同本层原属头的上限；底层对齐/租约仍由原账本另计。
    std::uint64_t numMaxAllocations = 100000;
};

/** @brief 可选的真实分配接缝；参数状态须保留至全部块释放，free不得抛出。 */
struct ExactAllocatorCallbacks
{
    void* userData = nullptr;
    void* (*allocate)(void*, std::size_t, std::size_t) = nullptr;
    void (*free)(void*, void*) = nullptr;
};

/**
 * @brief 单工作域的计量与原绝对期限；不能并发执行同一个域的数值操作。
 * @details 域门面在栈/外层计量拥有对象中，内部原生分配元数据先计量；
 * 已有数值的堆limb到实际free才退原账。域销毁后允许只读借用/最后释放，
 * 新数值运算必须在合法活动Scope中执行；不设置宿主或Boost的全局allocator。
 */
class ExactArithmeticDomain
{
public:
    ExactArithmeticDomain(BudgetLedger ledger, const WorkContext& context, const ExactArithmeticLimits& limits = {});
    void CheckStop();
    void BeginOperation();
    void RecordAllocation();
    const ExactArithmeticLimits& GetLimits() const noexcept;
    std::uint64_t GetNumAllocationAttempts() const noexcept; ///< 到达本层拥有块接缝的尝试，含接缝拒绝，不含allocator提前拒绝。
    ExactAllocatorCallbacks GetDefaultCallbacks() const noexcept;
private:
    KernelMemoryDomain memory;
    const WorkContext context;
    const ExactArithmeticLimits limits;
    std::uint64_t numOperations = 0;
    std::uint64_t numAllocations = 0;
    bool stopped = false;
    ExactFailureCode stopReason = ExactFailureCode::Canceled;
};

/** @brief 当前线程的有界算术作用域；可嵌套、不可复制，析构不取消或强制清扫保留块。 */
class ExactArithmeticScope
{
public:
    explicit ExactArithmeticScope(ExactArithmeticDomain& domain, const ExactAllocatorCallbacks& callbacks = {});
    ~ExactArithmeticScope();
    ExactArithmeticScope(const ExactArithmeticScope&) = delete;
    ExactArithmeticScope& operator=(const ExactArithmeticScope&) = delete;
    ExactArithmeticDomain& GetDomain() const noexcept;
    const ExactAllocatorCallbacks& GetCallbacks() const noexcept;
    static ExactArithmeticScope& GetCurrent();
private:
    ExactArithmeticDomain& domain;
    ExactAllocatorCallbacks callbacks;
    ExactArithmeticScope* previous;
};

void* AllocateExactBytes(std::size_t numBytes, std::size_t alignment);
void FreeExactBytes(void* memory) noexcept;

/** @brief 仅本私有整数类型采用的allocator；所有释放根据物理块的原接缝，而非当前Scope。 */
template<class Value>
class ExactAllocator
{
public:
    using value_type = Value;
    using is_always_equal = std::true_type;
    ExactAllocator() noexcept = default;
    template<class Other>
    ExactAllocator(const ExactAllocator<Other>&) noexcept
    {
    }
    Value* allocate(std::size_t count)
    {
        constexpr auto numBitsPerValue = sizeof(Value) * CHAR_BIT;
        const auto maxBits = ExactArithmeticScope::GetCurrent().GetDomain().GetLimits().numMaxIntegerBits;
        const auto maxValues = (maxBits + numBitsPerValue - 1) / numBitsPerValue;
        if (count > maxValues || count > std::numeric_limits<std::size_t>::max() / sizeof(Value))
        {
            throw ExactArithmeticFailure(ExactFailureCode::ResourceExhausted);
        }
        return static_cast<Value*>(AllocateExactBytes(count * sizeof(Value), alignof(Value)));
    }
    void deallocate(Value* memory, std::size_t) noexcept
    {
        FreeExactBytes(memory);
    }
    template<class Other>
    bool operator==(const ExactAllocator<Other>&) const noexcept
    {
        return true;
    }
    template<class Other>
    bool operator!=(const ExactAllocator<Other>&) const noexcept
    {
        return false;
    }
};

// 只在私有C++14实现/测试中使用；不安装本头、不把Boost类型或路径导出到SDK。
using ExactIntegerBackend = boost::multiprecision::backends::cpp_int_backend<128, 0, boost::multiprecision::signed_magnitude, boost::multiprecision::checked, ExactAllocator<boost::multiprecision::limb_type>>;
using ExactInteger = boost::multiprecision::number<ExactIntegerBackend, boost::multiprecision::et_off>;
using ExactRational = boost::multiprecision::number<boost::multiprecision::backends::rational_adaptor<ExactIntegerBackend>, boost::multiprecision::et_off>;

struct ExactDoubleBounds
{
    double lower = 0;
    double upper = 0;
};

/** @brief 按IEEE二进制位精确解码有限输入，不经十进制字符串或libm近似。 */
ExactRational ExactFromBinary64(double value);
ExactRational ExactFromBinary32(float value);
/** @brief 以下运算有操作/位数/分配与停止约束；失败不修改输入，不允许绕过它们直接计算工作值。 */
ExactRational ExactAdd(const ExactRational& left, const ExactRational& right);
ExactRational ExactSubtract(const ExactRational& left, const ExactRational& right);
ExactRational ExactMultiply(const ExactRational& left, const ExactRational& right);
ExactRational ExactDivide(const ExactRational& left, const ExactRational& right);
int ExactCompare(const ExactRational& left, const ExactRational& right);
std::int64_t ExactFloorToInt64(const ExactRational& value);
/** @brief 返回相等或相邻binary64的严格外包；不可有限表示时明确失败，不随意外扩一ulp。 */
ExactDoubleBounds ExactBinary64Bounds(const ExactRational& value);
/** @brief 以整数商/余数选择binary32最近偶数，并精确核对给定绝对误差上限。 */
float ExactRoundToFloat32(const ExactRational& value, double numMaxAbsoluteError);
} // namespace detail
} // namespace mapweaver
