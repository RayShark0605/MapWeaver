#include <catch2/catch_amalgamated.hpp>
#include <mapweaver/Result.h>

#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

using namespace mapweaver;

namespace
{
class NonDefaultMoveOnly
{
public:
    explicit NonDefaultMoveOnly(const int value) noexcept : number(value)
    {
    }
    NonDefaultMoveOnly(const NonDefaultMoveOnly&) = delete;
    NonDefaultMoveOnly(NonDefaultMoveOnly&&) noexcept = default;
    int GetNumber() const noexcept
    {
        return number;
    }

private:
    int number;
};

class ThrowingCopyValue
{
public:
    explicit ThrowingCopyValue(const int value, const bool throwOnCopy = true) noexcept : number(value), throwOnCopy(throwOnCopy)
    {
    }
    ThrowingCopyValue(const ThrowingCopyValue& other) : number(other.number), throwOnCopy(other.throwOnCopy)
    {
        if (throwOnCopy)
        {
            throw std::runtime_error("copy failed");
        }
    }
    ThrowingCopyValue(ThrowingCopyValue&&) noexcept = default;

private:
    int number;
    bool throwOnCopy;
};
}

TEST_CASE("ResultFailureHasNoValue")
{
    const auto result = Result<int>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "invalid input"));
    CHECK_FALSE(result.IsSuccess());
    CHECK(result.GetValue() == nullptr);
    CHECK(result.GetStatus().GetCode() == StatusCode::InvalidArgument);
    CHECK(result.GetStatus().GetStage() == OperationStage::Validation);
    CHECK(result.GetStatus().GetDiagnostic() == "invalid input");
}

TEST_CASE("ResultSuccessOwnsItsValue")
{
    const auto result = Result<int>::Success(7);
    REQUIRE(result.IsSuccess());
    REQUIRE(result.GetValue() != nullptr);
    CHECK(*result.GetValue() == 7);
    CHECK(result.GetStatus().IsSuccess());
}

TEST_CASE("ResultFailureCannotCarrySuccessStatus")
{
    const auto result = Result<int>::Failure(Status::Ok());
    CHECK_FALSE(result.IsSuccess());
    CHECK(result.GetValue() == nullptr);
    CHECK_FALSE(result.GetStatus().IsSuccess());
}

TEST_CASE("ResultSupportsNonDefaultMoveOnlyValue")
{
    static_assert(!std::is_copy_constructible<Result<NonDefaultMoveOnly>>::value, "A move-only value cannot make a copyable result.");
    auto result = Result<NonDefaultMoveOnly>::Success(NonDefaultMoveOnly(7));
    const auto moved = std::move(result);
    REQUIRE(moved.GetValue() != nullptr);
    CHECK(moved.GetValue()->GetNumber() == 7);
    CHECK_FALSE(result.IsSuccess());
    CHECK(result.GetValue() == nullptr);
}

TEST_CASE("ResultCopiesAndAssignsIndependentValues")
{
    const auto original = Result<std::string>::Success("seven");
    auto copied = original;
    copied = Result<std::string>::Failure(Status::Error(StatusCode::InvalidArgument, OperationStage::Validation, "rejected"));
    REQUIRE(original.GetValue() != nullptr);
    CHECK(*original.GetValue() == "seven");
    CHECK(copied.GetValue() == nullptr);
    copied = original;
    REQUIRE(copied.GetValue() != nullptr);
    CHECK(*copied.GetValue() == "seven");
}

TEST_CASE("ThrowingCopyKeepsResultInvariant")
{
    const auto original = Result<ThrowingCopyValue>::Success(ThrowingCopyValue(7));
    auto target = Result<ThrowingCopyValue>::Success(ThrowingCopyValue(9));
    CHECK_THROWS_AS(target = original, std::runtime_error);
    CHECK(target.IsSuccess() == target.GetStatus().IsSuccess());
    CHECK(target.IsSuccess() == (target.GetValue() != nullptr));
}
