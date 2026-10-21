#pragma once

#include <mapweaver/Status.h>

#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace mapweaver
{
namespace detail
{
// 内联值存储避免每个结果额外分配控制块；失败时不构造TValue。
template<typename TValue>
class ResultValueStorageBase
{
public:
    ResultValueStorageBase() noexcept : hasValue(false)
    {
    }
    explicit ResultValueStorageBase(TValue value) : hasValue(false)
    {
        new (std::addressof(storage)) TValue(std::move(value));
        hasValue = true;
    }
    ResultValueStorageBase(const ResultValueStorageBase&) = delete;
    ResultValueStorageBase& operator=(const ResultValueStorageBase&) = delete;
    ResultValueStorageBase(ResultValueStorageBase&& other) noexcept(std::is_nothrow_move_constructible<TValue>::value) : hasValue(false)
    {
        MoveFrom(other);
    }
    ResultValueStorageBase& operator=(ResultValueStorageBase&& other) noexcept(std::is_nothrow_move_constructible<TValue>::value)
    {
        if (this != std::addressof(other))
        {
            Reset();
            MoveFrom(other);
        }
        return *this;
    }
    ~ResultValueStorageBase() noexcept
    {
        Reset();
    }
    const TValue* GetValue() const noexcept
    {
        return hasValue ? reinterpret_cast<const TValue*>(std::addressof(storage)) : nullptr;
    }

protected:
    void CopyFrom(const ResultValueStorageBase& other)
    {
        if (this != std::addressof(other))
        {
            Reset();
            if (other.hasValue)
            {
                new (std::addressof(storage)) TValue(*other.GetValue());
                hasValue = true;
            }
        }
    }

private:
    void MoveFrom(ResultValueStorageBase& other) noexcept(std::is_nothrow_move_constructible<TValue>::value)
    {
        if (other.hasValue)
        {
            new (std::addressof(storage)) TValue(std::move(*reinterpret_cast<TValue*>(std::addressof(other.storage))));
            hasValue = true;
            other.Reset();
        }
    }
    void Reset() noexcept
    {
        if (hasValue)
        {
            reinterpret_cast<TValue*>(std::addressof(storage))->~TValue();
            hasValue = false;
        }
    }

    typename std::aligned_storage<sizeof(TValue), alignof(TValue)>::type storage;
    bool hasValue;
};

template<typename TValue, bool isCopyConstructible = std::is_copy_constructible<TValue>::value>
class ResultValueStorage : public ResultValueStorageBase<TValue>
{
public:
    using ResultValueStorageBase<TValue>::ResultValueStorageBase;
    ResultValueStorage() noexcept = default;
    ResultValueStorage(const ResultValueStorage& other)
    {
        this->CopyFrom(other);
    }
    ResultValueStorage& operator=(const ResultValueStorage& other)
    {
        this->CopyFrom(other);
        return *this;
    }
    ResultValueStorage(ResultValueStorage&&) noexcept(std::is_nothrow_move_constructible<TValue>::value) = default;
    ResultValueStorage& operator=(ResultValueStorage&&) noexcept(std::is_nothrow_move_constructible<TValue>::value) = default;
};

template<typename TValue>
class ResultValueStorage<TValue, false> : public ResultValueStorageBase<TValue>
{
public:
    using ResultValueStorageBase<TValue>::ResultValueStorageBase;
    ResultValueStorage() noexcept = default;
    ResultValueStorage(const ResultValueStorage&) = delete;
    ResultValueStorage& operator=(const ResultValueStorage&) = delete;
    ResultValueStorage(ResultValueStorage&&) noexcept(std::is_nothrow_move_constructible<TValue>::value) = default;
    ResultValueStorage& operator=(ResultValueStorage&&) noexcept(std::is_nothrow_move_constructible<TValue>::value) = default;
};

struct SuccessValueTag
{
};
struct FailureStatusTag
{
};
}

/**
 * @brief 拥有成功值或失败状态的C++14结果，失败时不要求TValue可默认构造。
 * @tparam TValue 可移动、析构不抛出的对象类型；可复制时结果同样可复制。
 * @details 值内联存放，不为结果本身额外分配共享控制块；TValue和诊断本身仍可分配。
 * 复制/移动可能传播对应值类型的异常；赋值提供基本异常保证，抛出后仍不会暴露伪成功。
 * 移出后的结果是无值的失败状态。并发只读允许，修改/销毁由调用者同步。
 */
template<typename TValue>
class Result
{
    static_assert(std::is_object<TValue>::value, "Result requires an object value type.");
    static_assert(std::is_nothrow_destructible<TValue>::value, "Result values must not throw on destruction.");

public:
    Result(const Result&) = default;
    Result& operator=(const Result&) = default;
    Result(Result&&) noexcept(std::is_nothrow_move_constructible<TValue>::value) = default;
    Result& operator=(Result&&) noexcept(std::is_nothrow_move_constructible<TValue>::value) = default;

    /** @param value 要拥有的成功值，按值接收后移入；失败不走此入口。 */
    static Result Success(TValue value)
    {
        return Result(detail::SuccessValueTag(), std::move(value));
    }
    /**
     * @param status 失败状态；若误传成功状态，结果仍以InvalidArgument失败。
     * @return 无值的结果，不默认构造TValue，不发送回调或后台工作。
     */
    static Result Failure(Status status)
    {
        return Result(detail::FailureStatusTag(), std::move(status));
    }
    /** @return 是否确实拥有一个成功值，不代表异步业务完成状态。 */
    bool IsSuccess() const noexcept
    {
        return storage.GetValue() != nullptr;
    }
    /** @return 成功值的只读借用指针；失败为空，寿命不超过本结果或下一次修改。 */
    const TValue* GetValue() const noexcept
    {
        return storage.GetValue();
    }
    /** @return 成功状态或实际失败状态的只读借用引用，不超过本结果有效期。 */
    const Status& GetStatus() const noexcept
    {
        static const Status successStatus = Status::Ok();
        return IsSuccess() ? successStatus : errorStatus;
    }

private:
    Result(detail::SuccessValueTag, TValue value) : storage(std::move(value)), errorStatus(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, std::string()))
    {
    }
    Result(detail::FailureStatusTag, Status status) : errorStatus(status.IsSuccess() ? Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "Invalid status") : std::move(status))
    {
    }

    detail::ResultValueStorage<TValue> storage;
    // 即使成功时也保持失败码；值复制抛出后仍能报告一致失败状态。
    Status errorStatus;
};
}
