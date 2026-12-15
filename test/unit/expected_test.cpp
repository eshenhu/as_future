// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/expected.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <csignal>
#include <memory>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

using as::Expected;
using as::Failure;
using as::Unexpected;

struct Point
{
    int x;
    int y;
};

/// Counts the instances that are alive, so a test can see that every construction is paired with one destruction.
struct Counted
{
    static inline int alive = 0;

    int id;

    explicit Counted(int newId) noexcept
        : id(newId)
    {
        ++alive;
    }

    Counted(const Counted& other)
        : id(other.id)
    {
        ++alive;
    }

    Counted(Counted&& other) noexcept
        : id(other.id)
    {
        ++alive;
    }

    Counted& operator=(const Counted&) = default;
    Counted& operator=(Counted&&) noexcept = default;

    ~Counted()
    {
        --alive;
    }
};

using IntOrText = Expected<int, std::string>;
using VoidOrText = Expected<void, std::string>;
using PointOrText = Expected<Point, std::string>;

class ExpectedCountedTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Counted::alive = 0;
    }

    void TearDown() override
    {
        EXPECT_EQ(Counted::alive, 0) << "an instance was leaked or destroyed twice";
    }
};

class ExpectedDeathTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        as::testing_support::installStderrTestSink();
    }
};

} // namespace

// AS-ER-001
TEST(ExpectedTest, Given_Value_When_Constructed_Then_HoldsTheValue)
{
    const Expected<int, std::string> expected{42};
    EXPECT_TRUE(expected.has_value());
    EXPECT_TRUE(static_cast<bool>(expected));
}

// AS-ER-001
TEST(ExpectedTest, Given_UnexpectedError_When_Constructed_Then_HoldsTheError)
{
    const Expected<int, std::string> expected{Unexpected<std::string>{"broken"}};
    EXPECT_FALSE(expected.has_value());
    EXPECT_FALSE(static_cast<bool>(expected));
}

// AS-ER-001
TEST(ExpectedTest, Given_ExpectedType_When_ConvertedToBool_Then_ConversionIsExplicit)
{
    static_assert(!std::is_convertible_v<Expected<int>, bool>);
    static_assert(std::is_constructible_v<bool, Expected<int>>);
}

// AS-ER-004
TEST(ExpectedTest, Given_Failure_When_Inspected_Then_ItIsAnEmptyTagType)
{
    static_assert(std::is_empty_v<Failure>);
    static_assert(std::is_trivially_copyable_v<Failure>);
    static_assert(std::is_default_constructible_v<Failure>);
}

// AS-ER-004
TEST(ExpectedTest, Given_EmptyFailure_When_ExpectedIsLaidOut_Then_OnlyTheDiscriminantIsAddedToTheValue)
{
    // The smallest possible tagged union holds the value plus one flag, padded to the alignment of the value.
    static_assert(sizeof(Expected<int>) == sizeof(int) + alignof(int));
    static_assert(sizeof(Expected<Point>) == sizeof(Point) + alignof(Point));
    static_assert(sizeof(Expected<char>) == 2 * sizeof(char));
    static_assert(sizeof(Expected<int>) == sizeof(Expected<int, int>));
    // `Expected<void>` is a flag plus a one-byte union member, since an empty type has no zero size.
    static_assert(sizeof(Expected<void>) == 2 * sizeof(char));
    SUCCEED();
}

// AS-ER-004
TEST(ExpectedTest, Given_NoErrorType_When_ExpectedIsDeclared_Then_ErrorTypeIsFailure)
{
    static_assert(std::is_same_v<Expected<int>, Expected<int, Failure>>);
    static_assert(std::is_same_v<Expected<int>::error_type, Failure>);
    static_assert(std::is_same_v<Expected<void>, Expected<void, Failure>>);
}

// AS-ER-005
TEST(ExpectedTest, Given_UnexpectedFailure_When_ExpectedIsConstructed_Then_ItHoldsAFailure)
{
    const Expected<int> expected{Unexpected{Failure{}}};
    EXPECT_FALSE(expected.has_value());
}

// AS-ER-005
TEST(ExpectedTest, Given_ErrorValue_When_UnexpectedIsDeduced_Then_ItWrapsTheErrorType)
{
    static_assert(std::is_same_v<decltype(Unexpected{Failure{}}), Unexpected<Failure>>);
    static_assert(std::is_same_v<decltype(Unexpected{7}), Unexpected<int>>);
    const Unexpected<std::string> unexpected{"oops"};
    EXPECT_EQ(unexpected.error(), "oops");
}

// AS-ER-002
TEST(ExpectedTest, Given_Value_When_ValueIsCalled_Then_ItReturnsAReferenceToTheValue)
{
    Expected<std::string, int> expected{std::string{"hello"}};
    EXPECT_EQ(expected.value(), "hello");
    expected.value() = "changed";
    EXPECT_EQ(std::as_const(expected).value(), "changed");
    static_assert(std::is_same_v<decltype(expected.value()), std::string&>);
    static_assert(std::is_same_v<decltype(std::as_const(expected).value()), const std::string&>);
    static_assert(std::is_same_v<decltype(std::move(expected).value()), std::string&&>);
}

// AS-ER-002
TEST(ExpectedTest, Given_Error_When_ErrorIsCalled_Then_ItReturnsAReferenceToTheError)
{
    Expected<int, std::string> expected{Unexpected<std::string>{"broken"}};
    EXPECT_EQ(expected.error(), "broken");
    expected.error() = "changed";
    EXPECT_EQ(std::as_const(expected).error(), "changed");
    static_assert(std::is_same_v<decltype(expected.error()), std::string&>);
    static_assert(std::is_same_v<decltype(std::as_const(expected).error()), const std::string&>);
    static_assert(std::is_same_v<decltype(std::move(expected).error()), std::string&&>);
}

// AS-ER-002
TEST(ExpectedTest, Given_Value_When_Dereferenced_Then_ItReachesTheValue)
{
    const Expected<Point, int> expected{Point{.x = 3, .y = 4}};
    EXPECT_EQ((*expected).x, 3);
    EXPECT_EQ(expected->y, 4);
}

// AS-ER-002
TEST(ExpectedTest, Given_MoveOnlyValue_When_ValueIsCalledOnAnRvalue_Then_ItMovesTheValueOut)
{
    Expected<std::unique_ptr<int>, int> expected{std::make_unique<int>(7)};
    const std::unique_ptr<int> taken = std::move(expected).value();
    ASSERT_NE(taken, nullptr);
    EXPECT_EQ(*taken, 7);
}

// AS-ER-002
TEST(ExpectedTest, Given_Value_When_ValueOrIsCalled_Then_ItReturnsTheValue)
{
    const Expected<int, std::string> expected{5};
    EXPECT_EQ(expected.value_or(9), 5);
}

// AS-ER-002
TEST(ExpectedTest, Given_Error_When_ValueOrIsCalled_Then_ItReturnsTheFallback)
{
    const Expected<int, std::string> expected{Unexpected<std::string>{"broken"}};
    EXPECT_EQ(expected.value_or(9), 9);
}

// AS-ER-002
TEST(ExpectedTest, Given_MoveOnlyTypes_When_ValueOrIsCalledOnAnRvalue_Then_ItMovesTheResultOut)
{
    Expected<std::unique_ptr<int>, int> holdsValue{std::make_unique<int>(1)};
    Expected<std::unique_ptr<int>, int> holdsError{Unexpected<int>{0}};
    EXPECT_EQ(*std::move(holdsValue).value_or(std::make_unique<int>(2)), 1);
    EXPECT_EQ(*std::move(holdsError).value_or(std::make_unique<int>(2)), 2);
}

// AS-ER-001
TEST(ExpectedTest, Given_DefaultConstructibleValue_When_DefaultConstructed_Then_HoldsAValueInitialisedValue)
{
    const Expected<int> expected{};
    ASSERT_TRUE(expected.has_value());
    EXPECT_EQ(expected.value(), 0);
}

// AS-ER-001
TEST(ExpectedTest, Given_InPlaceAndUnexpectTags_When_Constructed_Then_TheStateMatchesTheTag)
{
    const Expected<Point, std::string> holdsValue{std::in_place, 1, 2};
    const Expected<Point, std::string> holdsError{as::unexpect, 3U, 'x'};
    ASSERT_TRUE(holdsValue.has_value());
    EXPECT_EQ(holdsValue->y, 2);
    ASSERT_FALSE(holdsError.has_value());
    EXPECT_EQ(holdsError.error(), "xxx");
}

// AS-ER-001
TEST(ExpectedTest, Given_ExpectedWithEitherState_When_Copied_Then_TheCopyHoldsTheSameState)
{
    const IntOrText holdsValue{4};
    const IntOrText holdsError{Unexpected<std::string>{"a long error message that does not fit the small string buffer"}};
    // NOLINTBEGIN(performance-unnecessary-copy-initialization): the copy is what the test exercises.
    const IntOrText valueCopy{holdsValue};
    const IntOrText errorCopy{holdsError};
    // NOLINTEND(performance-unnecessary-copy-initialization)
    EXPECT_EQ(valueCopy.value(), 4);
    EXPECT_EQ(errorCopy.error(), holdsError.error());
}

// AS-ER-001
TEST(ExpectedTest, Given_MoveOnlyTypes_When_Moved_Then_TheTargetOwnsTheContentAndKeepsTheState)
{
    Expected<std::unique_ptr<int>, std::unique_ptr<std::string>> holdsValue{std::make_unique<int>(8)};
    Expected<std::unique_ptr<int>, std::unique_ptr<std::string>> holdsError{
        Unexpected<std::unique_ptr<std::string>>{std::make_unique<std::string>("e")}};
    const auto movedValue = std::move(holdsValue);
    const auto movedError = std::move(holdsError);
    EXPECT_EQ(*movedValue.value(), 8);
    EXPECT_EQ(*movedError.error(), "e");
    EXPECT_TRUE(holdsValue.has_value());  // NOLINT(bugprone-use-after-move): a moved-from Expected keeps its state.
    EXPECT_FALSE(holdsError.has_value()); // NOLINT(bugprone-use-after-move): a moved-from Expected keeps its state.
    static_assert(!std::is_copy_constructible_v<Expected<std::unique_ptr<int>, int>>);
    static_assert(std::is_nothrow_move_constructible_v<Expected<std::unique_ptr<int>, int>>);
}

// AS-ER-001
TEST_F(ExpectedCountedTest, Given_AnyStateCombination_When_CopyAssigned_Then_TheTargetTakesTheSourceState)
{
    using CountedOrId = Expected<Counted, int>;
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)
    const CountedOrId source[2] = {CountedOrId{Counted{1}}, CountedOrId{Unexpected<int>{2}}};
    for (const CountedOrId& from : source) {
        CountedOrId toValue{Counted{10}};
        CountedOrId toError{Unexpected<int>{20}};
        toValue = from;
        toError = from;
        EXPECT_EQ(toValue.has_value(), from.has_value());
        EXPECT_EQ(toError.has_value(), from.has_value());
        EXPECT_EQ(from.has_value() ? toValue->id : toValue.error(), from.has_value() ? 1 : 2);
        EXPECT_EQ(from.has_value() ? toError->id : toError.error(), from.has_value() ? 1 : 2);
    }
}

// AS-ER-001
TEST_F(ExpectedCountedTest, Given_AnyStateCombination_When_MoveAssigned_Then_TheTargetTakesTheSourceState)
{
    using CountedOrId = Expected<Counted, int>;
    CountedOrId target{Counted{10}};
    target = CountedOrId{Unexpected<int>{2}};
    EXPECT_EQ(target.error(), 2);
    target = CountedOrId{Counted{3}};
    EXPECT_EQ(target->id, 3);
    target = CountedOrId{Counted{4}};
    EXPECT_EQ(target->id, 4);
    target = CountedOrId{Unexpected<int>{5}};
    target = CountedOrId{Unexpected<int>{6}};
    EXPECT_EQ(target.error(), 6);
}

// AS-ER-001
TEST_F(ExpectedCountedTest, Given_CountedError_When_ConstructedCopiedMovedAndAssigned_Then_EveryErrorIsDestroyedOnce)
{
    using IntOrCounted = Expected<int, Counted>;
    {
        const IntOrCounted original{Unexpected<Counted>{Counted{1}}};
        IntOrCounted copied{original};
        IntOrCounted moved{std::move(copied)};
        EXPECT_EQ(Counted::alive, 3);
        moved = 5;
        EXPECT_EQ(Counted::alive, 2);
        moved = original;
        EXPECT_EQ(moved.error().id, 1);
        EXPECT_EQ(Counted::alive, 3);
    }
    EXPECT_EQ(Counted::alive, 0);
}

// AS-ER-001
TEST_F(ExpectedCountedTest, Given_ValueAndUnexpected_When_Assigned_Then_TheStateChangesAccordingly)
{
    Expected<Counted, int> expected{Counted{1}};
    expected = Unexpected<int>{7};
    EXPECT_EQ(expected.error(), 7);
    expected = Counted{9};
    EXPECT_EQ(expected->id, 9);
    expected = Counted{11};
    EXPECT_EQ(expected->id, 11);
    expected = Unexpected<int>{8};
    expected = Unexpected<int>{12};
    EXPECT_EQ(expected.error(), 12);
}

// AS-ER-001
TEST_F(ExpectedCountedTest, Given_AnyState_When_Emplaced_Then_ItHoldsTheNewValue)
{
    Expected<Counted, int> expected{Unexpected<int>{1}};
    expected.emplace(5);
    EXPECT_EQ(expected->id, 5);
    expected.emplace(6);
    EXPECT_EQ(expected->id, 6);
}

// AS-ER-002
TEST(ExpectedTest, Given_Value_When_AndThen_Then_ItReturnsTheResultOfTheFunction)
{
    const IntOrText expected{20};
    const auto result = expected.and_then([](int value) { return Expected<std::string, std::string>{std::to_string(value + 1)}; });
    static_assert(std::is_same_v<std::remove_cv_t<decltype(result)>, Expected<std::string, std::string>>);
    EXPECT_EQ(result.value(), "21");
}

// AS-ER-002
TEST(ExpectedTest, Given_Value_When_AndThenReturnsAnError_Then_ThatErrorIsTheResult)
{
    const IntOrText expected{20};
    const auto result = expected.and_then([](int /*value*/) { return IntOrText{Unexpected<std::string>{"rejected"}}; });
    EXPECT_EQ(result.error(), "rejected");
}

// AS-ER-002
TEST(ExpectedTest, Given_Error_When_AndThen_Then_TheFunctionIsNotCalledAndTheErrorIsCarried)
{
    const IntOrText expected{Unexpected<std::string>{"broken"}};
    bool wasCalled = false;
    const auto result = expected.and_then([&wasCalled](int value) {
        wasCalled = true;
        return IntOrText{value};
    });
    EXPECT_FALSE(wasCalled);
    EXPECT_EQ(result.error(), "broken");
}

// AS-ER-002
TEST(ExpectedTest, Given_Value_When_OrElse_Then_TheFunctionIsNotCalledAndTheValueIsCarried)
{
    const IntOrText expected{3};
    bool wasCalled = false;
    const auto result = expected.or_else([&wasCalled](const std::string& /*error*/) {
        wasCalled = true;
        return Expected<int, int>{0};
    });
    static_assert(std::is_same_v<std::remove_cv_t<decltype(result)>, Expected<int, int>>);
    EXPECT_FALSE(wasCalled);
    EXPECT_EQ(result.value(), 3);
}

// AS-ER-002
TEST(ExpectedTest, Given_Error_When_OrElse_Then_ItReturnsTheResultOfTheFunction)
{
    const IntOrText expected{Unexpected<std::string>{"broken"}};
    const auto recovered = expected.or_else([](const std::string& error) { return Expected<int, int>{static_cast<int>(error.size())}; });
    const auto failedAgain = expected.or_else([](const std::string& /*error*/) { return Expected<int, int>{Unexpected<int>{99}}; });
    EXPECT_EQ(recovered.value(), 6);
    EXPECT_EQ(failedAgain.error(), 99);
}

// AS-ER-002
TEST(ExpectedTest, Given_Value_When_Transform_Then_ItWrapsTheResultOfTheFunction)
{
    const IntOrText expected{20};
    const auto result = expected.transform([](int value) { return std::to_string(value); });
    static_assert(std::is_same_v<std::remove_cv_t<decltype(result)>, Expected<std::string, std::string>>);
    EXPECT_EQ(result.value(), "20");
}

// AS-ER-002
TEST(ExpectedTest, Given_Error_When_Transform_Then_TheFunctionIsNotCalledAndTheErrorIsCarried)
{
    const IntOrText expected{Unexpected<std::string>{"broken"}};
    bool wasCalled = false;
    const auto result = expected.transform([&wasCalled](int value) {
        wasCalled = true;
        return value;
    });
    EXPECT_FALSE(wasCalled);
    EXPECT_EQ(result.error(), "broken");
}

// AS-ER-002
TEST(ExpectedTest, Given_Value_When_TransformError_Then_TheFunctionIsNotCalledAndTheValueIsCarried)
{
    const IntOrText expected{3};
    bool wasCalled = false;
    const auto result = expected.transform_error([&wasCalled](const std::string& /*error*/) {
        wasCalled = true;
        return 0;
    });
    static_assert(std::is_same_v<std::remove_cv_t<decltype(result)>, Expected<int, int>>);
    EXPECT_FALSE(wasCalled);
    EXPECT_EQ(result.value(), 3);
}

// AS-ER-002
TEST(ExpectedTest, Given_Error_When_TransformError_Then_ItWrapsTheResultOfTheFunction)
{
    const IntOrText expected{Unexpected<std::string>{"broken"}};
    const auto result = expected.transform_error([](const std::string& error) { return error.size(); });
    static_assert(std::is_same_v<std::remove_cv_t<decltype(result)>, Expected<int, std::size_t>>);
    EXPECT_EQ(result.error(), 6U);
}

// AS-ER-002
TEST(ExpectedTest, Given_LvalueAndRvalue_When_AndThen_Then_TheFunctionReceivesTheMatchingReference)
{
    IntOrText lvalue{1}; // NOLINT(misc-const-correctness): the test checks that a non-const lvalue binds as `int&`.
    const IntOrText constLvalue{2};
    static_assert(std::is_same_v<decltype(lvalue.transform([](auto&& value) { return std::is_same_v<decltype(value), int&>; })),
                                 Expected<bool, std::string>>);
    EXPECT_TRUE(lvalue.transform([](auto&& value) { return std::is_same_v<decltype(value), int&>; }).value());
    EXPECT_TRUE(constLvalue.transform([](auto&& value) { return std::is_same_v<decltype(value), const int&>; }).value());
    EXPECT_TRUE(IntOrText{3}.transform([](auto&& value) { return std::is_same_v<decltype(value), int&&>; }).value());
    // NOLINTNEXTLINE(performance-move-const-arg): the test checks the `const&&` overload.
    EXPECT_TRUE(std::move(constLvalue).transform([](auto&& value) { return std::is_same_v<decltype(value), const int&&>; }).value());
}

// AS-ER-002
TEST(ExpectedTest, Given_MoveOnlyValue_When_AndThenAndTransformAreCalledOnAnRvalue_Then_TheValueIsMovedThrough)
{
    using Owned = Expected<std::unique_ptr<int>, int>;
    const auto doubled =
        Owned{std::make_unique<int>(21)}.and_then([](std::unique_ptr<int> value) { return Owned{std::make_unique<int>(*value * 2)}; });
    const auto asInt = Owned{std::make_unique<int>(5)}.transform([](std::unique_ptr<int> value) { return *value; });
    EXPECT_EQ(*doubled.value(), 42);
    EXPECT_EQ(asInt.value(), 5);
}

// AS-ER-002
TEST(ExpectedTest, Given_MoveOnlyValue_When_ErrorStateIsMonadicallyChained_Then_TheErrorIsMovedThrough)
{
    using Owned = Expected<std::unique_ptr<int>, int>;
    const auto andThen = Owned{Unexpected<int>{1}}.and_then([](std::unique_ptr<int> value) { return Owned{std::move(value)}; });
    const auto transformed = Owned{Unexpected<int>{2}}.transform([](std::unique_ptr<int> value) { return value; });
    const auto orElse = Owned{std::make_unique<int>(3)}.or_else([](int /*error*/) { return Expected<std::unique_ptr<int>, long>{}; });
    EXPECT_EQ(andThen.error(), 1);
    EXPECT_EQ(transformed.error(), 2);
    EXPECT_EQ(*orElse.value(), 3);
}

// AS-ER-002
TEST(ExpectedTest, Given_MoveOnlyError_When_OrElseAndTransformErrorAreCalledOnAnRvalue_Then_TheErrorIsMovedThrough)
{
    using OwnedError = Expected<int, std::unique_ptr<int>>;
    const auto recovered = OwnedError{Unexpected<std::unique_ptr<int>>{std::make_unique<int>(7)}}.or_else(
        [](std::unique_ptr<int> error) { return OwnedError{*error}; });
    const auto mapped = OwnedError{Unexpected<std::unique_ptr<int>>{std::make_unique<int>(8)}}.transform_error(
        [](std::unique_ptr<int> error) { return std::make_unique<int>(*error + 1); });
    const auto carried = OwnedError{4}.transform_error([](std::unique_ptr<int> error) { return error; });
    EXPECT_EQ(recovered.value(), 7);
    EXPECT_EQ(*mapped.error(), 9);
    EXPECT_EQ(carried.value(), 4);
}

// AS-ER-006
TEST(ExpectedTest, Given_TwoValues_When_Compared_Then_TheyAreEqualOnlyIfTheValuesAre)
{
    EXPECT_EQ(IntOrText{1}, IntOrText{1});
    EXPECT_NE(IntOrText{1}, IntOrText{2});
}

// AS-ER-006
TEST(ExpectedTest, Given_TwoErrors_When_Compared_Then_TheyAreEqualOnlyIfTheErrorsAre)
{
    const IntOrText first{Unexpected<std::string>{"a"}};
    EXPECT_EQ(first, IntOrText{Unexpected<std::string>{"a"}});
    EXPECT_NE(first, IntOrText{Unexpected<std::string>{"b"}});
}

// AS-ER-006
TEST(ExpectedTest, Given_ValueAndError_When_Compared_Then_TheyAreNeverEqual)
{
    const Expected<int, int> value{1};
    const Expected<int, int> error{Unexpected<int>{1}};
    EXPECT_NE(value, error);
    EXPECT_NE(error, value);
}

// AS-ER-006
TEST(ExpectedTest, Given_FailuresOfTheDefaultErrorType_When_Compared_Then_TheyAreEqual)
{
    EXPECT_EQ(Expected<int>{Unexpected{Failure{}}}, Expected<int>{Unexpected{Failure{}}});
    EXPECT_NE(Expected<int>{Unexpected{Failure{}}}, Expected<int>{0});
}

// AS-ER-006
TEST(ExpectedTest, Given_ExpectedAndPlainValue_When_Compared_Then_OnlyAValueStateCanBeEqual)
{
    EXPECT_TRUE(IntOrText{5} == 5);
    EXPECT_TRUE(IntOrText{5} != 6);
    EXPECT_TRUE(5 == IntOrText{5});
    EXPECT_TRUE(IntOrText{Unexpected<std::string>{"e"}} != 5);
}

// AS-ER-006
TEST(ExpectedTest, Given_ExpectedAndUnexpected_When_Compared_Then_OnlyAnErrorStateCanBeEqual)
{
    EXPECT_TRUE(IntOrText{Unexpected<std::string>{"e"}} == Unexpected<std::string>{"e"});
    EXPECT_TRUE(IntOrText{Unexpected<std::string>{"e"}} != Unexpected<std::string>{"f"});
    EXPECT_TRUE(IntOrText{5} != Unexpected<std::string>{"e"});
}

// AS-ER-006
TEST(ExpectedTest, Given_TwoUnexpected_When_Compared_Then_TheyAreEqualOnlyIfTheErrorsAre)
{
    EXPECT_TRUE(Unexpected<int>{1} == Unexpected<int>{1});
    EXPECT_TRUE(Unexpected<int>{1} != Unexpected<int>{2});
}

// AS-ER-001
TEST(ExpectedVoidTest, Given_DefaultConstructed_When_Inspected_Then_ItHoldsAValue)
{
    const VoidOrText fromDefault{};
    const VoidOrText fromTag{std::in_place};
    EXPECT_TRUE(fromDefault.has_value());
    EXPECT_TRUE(static_cast<bool>(fromTag));
    static_assert(std::is_void_v<VoidOrText::value_type>);
    static_assert(std::is_same_v<decltype(*fromDefault), void>);
    static_assert(std::is_same_v<decltype(fromDefault.value()), void>);
    static_assert(!std::is_convertible_v<VoidOrText, bool>);
}

// AS-ER-001
TEST(ExpectedVoidTest, Given_UnexpectedError_When_Constructed_Then_ItHoldsTheError)
{
    const VoidOrText fromUnexpected{Unexpected<std::string>{"broken"}};
    const VoidOrText fromTag{as::unexpect, 2U, 'y'};
    ASSERT_FALSE(fromUnexpected.has_value());
    EXPECT_EQ(fromUnexpected.error(), "broken");
    EXPECT_EQ(fromTag.error(), "yy");
}

// AS-ER-005
TEST(ExpectedVoidTest, Given_UnexpectedFailure_When_VoidExpectedIsConstructed_Then_ItHoldsAFailure)
{
    const Expected<void> expected{Unexpected{Failure{}}};
    EXPECT_FALSE(expected.has_value());
}

// AS-ER-001
TEST_F(ExpectedCountedTest, Given_AnyStateCombination_When_VoidExpectedIsCopiedAndAssigned_Then_TheTargetTakesTheState)
{
    using VoidOrCounted = Expected<void, Counted>;
    const VoidOrCounted holdsValue{};
    const VoidOrCounted holdsError{Unexpected<Counted>{Counted{2}}};
    VoidOrCounted target{holdsError};
    EXPECT_EQ(target.error().id, 2);
    target = holdsValue;
    EXPECT_TRUE(target.has_value());
    target = holdsError;
    EXPECT_EQ(target.error().id, 2);
    target = VoidOrCounted{Unexpected<Counted>{Counted{3}}};
    EXPECT_EQ(target.error().id, 3);
    target = Unexpected<Counted>{Counted{4}};
    EXPECT_EQ(target.error().id, 4);
    target.emplace();
    EXPECT_TRUE(target.has_value());
    target = Unexpected<Counted>{Counted{5}};
    const VoidOrCounted moved{std::move(target)};
    EXPECT_EQ(moved.error().id, 5);
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_VoidValue_When_AndThen_Then_ItReturnsTheResultOfTheFunction)
{
    const VoidOrText expected{};
    const auto result = expected.and_then([] { return IntOrText{7}; });
    EXPECT_EQ(result.value(), 7);
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_VoidError_When_AndThen_Then_TheFunctionIsNotCalledAndTheErrorIsCarried)
{
    const VoidOrText expected{Unexpected<std::string>{"broken"}};
    bool wasCalled = false;
    const auto result = expected.and_then([&wasCalled] {
        wasCalled = true;
        return IntOrText{1};
    });
    EXPECT_FALSE(wasCalled);
    EXPECT_EQ(result.error(), "broken");
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_VoidValue_When_OrElse_Then_TheFunctionIsNotCalledAndTheValueIsCarried)
{
    const VoidOrText expected{};
    bool wasCalled = false;
    const auto result = expected.or_else([&wasCalled](const std::string& /*error*/) {
        wasCalled = true;
        return Expected<void, int>{};
    });
    static_assert(std::is_same_v<std::remove_cv_t<decltype(result)>, Expected<void, int>>);
    EXPECT_FALSE(wasCalled);
    EXPECT_TRUE(result.has_value());
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_VoidError_When_OrElse_Then_ItReturnsTheResultOfTheFunction)
{
    const VoidOrText expected{Unexpected<std::string>{"broken"}};
    const auto recovered = expected.or_else([](const std::string& /*error*/) { return Expected<void, int>{}; });
    const auto failedAgain =
        expected.or_else([](const std::string& error) { return Expected<void, std::size_t>{Unexpected{error.size()}}; });
    EXPECT_TRUE(recovered.has_value());
    EXPECT_EQ(failedAgain.error(), 6U);
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_VoidValue_When_Transform_Then_ItWrapsTheResultOfTheFunction)
{
    const VoidOrText expected{};
    const auto result = expected.transform([] { return 5; });
    static_assert(std::is_same_v<std::remove_cv_t<decltype(result)>, Expected<int, std::string>>);
    EXPECT_EQ(result.value(), 5);
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_VoidError_When_Transform_Then_TheFunctionIsNotCalledAndTheErrorIsCarried)
{
    const VoidOrText expected{Unexpected<std::string>{"broken"}};
    bool wasCalled = false;
    const auto result = expected.transform([&wasCalled] {
        wasCalled = true;
        return 1;
    });
    EXPECT_FALSE(wasCalled);
    EXPECT_EQ(result.error(), "broken");
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_FunctionReturningVoid_When_Transform_Then_TheResultIsAVoidExpected)
{
    bool wasCalled = false;
    const auto fromValue = IntOrText{1}.transform([&wasCalled](int /*value*/) { wasCalled = true; });
    const auto fromVoid = VoidOrText{}.transform([] {});
    const auto fromError = IntOrText{Unexpected<std::string>{"broken"}}.transform([](int /*value*/) {});
    static_assert(std::is_same_v<std::remove_cv_t<decltype(fromValue)>, VoidOrText>);
    static_assert(std::is_same_v<std::remove_cv_t<decltype(fromVoid)>, VoidOrText>);
    EXPECT_TRUE(wasCalled);
    EXPECT_TRUE(fromValue.has_value());
    EXPECT_TRUE(fromVoid.has_value());
    EXPECT_EQ(fromError.error(), "broken");
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_VoidExpected_When_TransformError_Then_OnlyAnErrorIsMapped)
{
    bool wasCalled = false;
    const auto fromValue = VoidOrText{}.transform_error([&wasCalled](const std::string& /*error*/) {
        wasCalled = true;
        return 0;
    });
    const auto fromError =
        VoidOrText{Unexpected<std::string>{"broken"}}.transform_error([](const std::string& error) { return error.size(); });
    static_assert(std::is_same_v<std::remove_cv_t<decltype(fromValue)>, Expected<void, int>>);
    EXPECT_FALSE(wasCalled);
    EXPECT_TRUE(fromValue.has_value());
    EXPECT_EQ(fromError.error(), 6U);
}

// AS-ER-002
TEST(ExpectedVoidTest, Given_MoveOnlyError_When_VoidExpectedIsChainedOnAnRvalue_Then_TheErrorIsMovedThrough)
{
    using VoidOrOwned = Expected<void, std::unique_ptr<int>>;
    const auto mapped = VoidOrOwned{Unexpected<std::unique_ptr<int>>{std::make_unique<int>(1)}}.transform_error(
        [](std::unique_ptr<int> error) { return std::make_unique<int>(*error + 1); });
    const auto carried = VoidOrOwned{Unexpected<std::unique_ptr<int>>{std::make_unique<int>(3)}}.and_then(
        [] { return Expected<int, std::unique_ptr<int>>{1}; });
    const auto recovered = VoidOrOwned{Unexpected<std::unique_ptr<int>>{std::make_unique<int>(4)}}.or_else(
        [](std::unique_ptr<int> error) { return Expected<void, int>{Unexpected<int>{*error}}; });
    EXPECT_EQ(*mapped.error(), 2);
    EXPECT_EQ(*carried.error(), 3);
    EXPECT_EQ(recovered.error(), 4);
}

// AS-ER-006
TEST(ExpectedVoidTest, Given_VoidExpected_When_Compared_Then_TheyAreEqualWhenBothHoldAValueOrEqualErrors)
{
    EXPECT_EQ(VoidOrText{}, VoidOrText{});
    EXPECT_EQ(VoidOrText{Unexpected<std::string>{"a"}}, VoidOrText{Unexpected<std::string>{"a"}});
    EXPECT_NE(VoidOrText{Unexpected<std::string>{"a"}}, VoidOrText{Unexpected<std::string>{"b"}});
    EXPECT_NE(VoidOrText{}, VoidOrText{Unexpected<std::string>{"a"}});
    EXPECT_TRUE(VoidOrText{Unexpected<std::string>{"a"}} == Unexpected<std::string>{"a"});
    EXPECT_TRUE(VoidOrText{} != Unexpected<std::string>{"a"});
}

// AS-ER-003
TEST_F(ExpectedDeathTest, Given_VoidError_When_ValueOrDereferenceIsCalled_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const VoidOrText expected{Unexpected<std::string>{"broken"}};
            expected.value();
        },
        ::testing::KilledBySignal(SIGABRT), "Expected");
    EXPECT_EXIT(
        {
            const VoidOrText expected{Unexpected<std::string>{"broken"}};
            *expected;
        },
        ::testing::KilledBySignal(SIGABRT), "Expected");
}

// AS-ER-003
TEST_F(ExpectedDeathTest, Given_VoidValue_When_ErrorIsCalled_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const VoidOrText expected{};
            std::ignore = expected.error();
        },
        ::testing::KilledBySignal(SIGABRT), "Expected");
}

// AS-ER-003
TEST_F(ExpectedDeathTest, Given_Error_When_ValueIsCalled_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const IntOrText expected{Unexpected<std::string>{"broken"}};
            std::ignore = expected.value();
        },
        ::testing::KilledBySignal(SIGABRT), "Expected");
}

// AS-ER-003
TEST_F(ExpectedDeathTest, Given_Error_When_Dereferenced_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const IntOrText expected{Unexpected<std::string>{"broken"}};
            std::ignore = *expected;
        },
        ::testing::KilledBySignal(SIGABRT), "Expected");
}

// AS-ER-003
TEST_F(ExpectedDeathTest, Given_Error_When_ArrowIsUsed_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const PointOrText expected{Unexpected<std::string>{"broken"}};
            std::ignore = expected->x;
        },
        ::testing::KilledBySignal(SIGABRT), "Expected");
}

// AS-ER-003
TEST_F(ExpectedDeathTest, Given_Value_When_ErrorIsCalled_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            const IntOrText expected{1};
            std::ignore = expected.error();
        },
        ::testing::KilledBySignal(SIGABRT), "Expected");
}
