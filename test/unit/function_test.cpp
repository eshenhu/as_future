// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/function.h"
#include "stderr_test_sink.h"

#include <gtest/gtest.h>

#include <atomic>
#include <csignal>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

// The tests deliberately use raw arrays, reinterpret_cast and long bodies to probe the storage layout and the exception paths.
// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays, cppcoreguidelines-special-member-functions,
// hicpp-special-member-functions, bugprone-exception-escape, readability-function-cognitive-complexity,
// cppcoreguidelines-pro-type-reinterpret-cast)

// Counts every call of the global operator new, to make the inline storage of AS-MF-008 observable. Replacing the global
// allocation functions is allowed, and it applies to this test binary only.
namespace {

std::atomic<std::size_t> allocationCount{0};

} // namespace

// NOLINTBEGIN(cppcoreguidelines-no-malloc, cppcoreguidelines-owning-memory, misc-use-internal-linkage)
void* operator new(std::size_t size)
{
    allocationCount.fetch_add(1);
    if (void* memory = std::malloc(size)) {
        return memory;
    }
    throw std::bad_alloc{};
}

void operator delete(void* memory) noexcept
{
    std::free(memory);
}

void operator delete(void* memory, std::size_t /*size*/) noexcept
{
    std::free(memory);
}
// NOLINTEND(cppcoreguidelines-no-malloc, cppcoreguidelines-owning-memory, misc-use-internal-linkage)

namespace {

using as::MoveOnlyFunction;

/// Tracks how many instances are alive, so a test can see every construction paired with exactly one destruction. A
/// negative `alive` would mean something was destroyed twice.
struct Tracer
{
    static inline int alive = 0;
    static inline int constructed = 0;
    static inline int destroyed = 0;
    static inline int movesBeforeThrow = -1;

    Tracer()
    {
        ++alive;
        ++constructed;
    }

    Tracer(const Tracer& /*other*/)
    {
        ++alive;
        ++constructed;
    }

    Tracer(Tracer&& /*other*/) noexcept(false)
    {
        if (movesBeforeThrow == 0) {
            throw std::runtime_error{"move failed"};
        }
        if (movesBeforeThrow > 0) {
            --movesBeforeThrow;
        }
        ++alive;
        ++constructed;
    }

    Tracer& operator=(const Tracer&) = delete;
    Tracer& operator=(Tracer&&) = delete;

    ~Tracer()
    {
        --alive;
        ++destroyed;
    }

    static void reset()
    {
        alive = 0;
        constructed = 0;
        destroyed = 0;
        movesBeforeThrow = -1;
    }
};

/// A callable that owns a `Tracer` and, unlike `Tracer`, never throws when it is moved.
struct SmallTracedCallable
{
    Tracer tracer;
    std::byte padding[1]{};

    SmallTracedCallable() = default;
    SmallTracedCallable(SmallTracedCallable&&) noexcept = default;
    SmallTracedCallable(const SmallTracedCallable&) = delete;

    int operator()() const
    {
        return 1;
    }
};

/// A callable too large for the inline storage.
struct LargeTracedCallable
{
    Tracer tracer;
    std::byte padding[8 * sizeof(void*)]{};

    LargeTracedCallable() = default;
    LargeTracedCallable(LargeTracedCallable&&) noexcept = default;
    LargeTracedCallable(const LargeTracedCallable&) = delete;

    int operator()() const
    {
        return 2;
    }
};

/// Small enough for the inline storage, but its move constructor can throw.
struct ThrowingMoveCallable
{
    Tracer tracer;

    int operator()() const
    {
        return 3;
    }
};

int addOne(int value)
{
    return value + 1;
}

class MoveOnlyFunctionTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        GTEST_FLAG_SET(death_test_style, "threadsafe");
        as::testing_support::installStderrTestSink();
        Tracer::reset();
    }
};

using MoveOnlyFunctionDeathTest = MoveOnlyFunctionTest;

} // namespace

// AS-MF-001
TEST_F(MoveOnlyFunctionTest, Given_LambdaCapturingAUniquePtr_When_Constructed_Then_ItIsCallable)
{
    auto owned = std::make_unique<int>(41);
    MoveOnlyFunction<int()> function{[owned = std::move(owned)] { return *owned + 1; }};

    EXPECT_EQ(function(), 42);
}

// AS-MF-001
TEST_F(MoveOnlyFunctionTest, Given_FunctionPointerAndFunctor_When_Constructed_Then_BothAreCallable)
{
    MoveOnlyFunction<int(int)> fromPointer{&addOne};
    MoveOnlyFunction<int(int)> fromFunctor{std::negate<int>{}};

    EXPECT_EQ(fromPointer(1), 2);
    EXPECT_EQ(fromFunctor(5), -5);
}

// AS-MF-001
TEST_F(MoveOnlyFunctionTest, Given_CallableReturningInt_When_ReturnTypeIsLong_Then_ResultIsConverted)
{
    MoveOnlyFunction<long()> function{[] { return 7; }};

    EXPECT_EQ(function(), 7L);
}

// AS-MF-001
TEST_F(MoveOnlyFunctionTest, Given_CallableWithAResult_When_ReturnTypeIsVoid_Then_ResultIsDiscarded)
{
    int calls = 0;
    MoveOnlyFunction<void()> function{[&calls] { return ++calls; }};

    function();

    EXPECT_EQ(calls, 1);
}

// AS-MF-001
TEST_F(MoveOnlyFunctionTest, Given_Signatures_When_CheckedForConstruction_Then_OnlyInvocableCallablesAreAccepted)
{
    static_assert(std::is_constructible_v<MoveOnlyFunction<int(int)>, int (*)(int)>);
    static_assert(!std::is_constructible_v<MoveOnlyFunction<int(int)>, int (*)(std::string)>);
    static_assert(!std::is_constructible_v<MoveOnlyFunction<void()>, int>);
    static_assert(std::is_constructible_v<MoveOnlyFunction<void()>, std::unique_ptr<int> (*)()>);
    SUCCEED();
}

// AS-MF-002
TEST_F(MoveOnlyFunctionTest, Given_DefaultConstructedFunction_When_ConvertedToBool_Then_ItIsEmpty)
{
    const MoveOnlyFunction<void()> function;

    EXPECT_FALSE(static_cast<bool>(function));
}

// AS-MF-002
TEST_F(MoveOnlyFunctionTest, Given_FunctionHoldingACallable_When_ConvertedToBool_Then_ItIsNotEmpty)
{
    const MoveOnlyFunction<void()> function{[] {}};

    EXPECT_TRUE(static_cast<bool>(function));
}

// AS-MF-002
TEST_F(MoveOnlyFunctionTest, Given_NullptrOrNullFunctionPointer_When_Constructed_Then_ItIsEmpty)
{
    int (*nullFunction)(int) = nullptr;
    const MoveOnlyFunction<int(int)> fromNullptr{nullptr};
    const MoveOnlyFunction<int(int)> fromNullFunction{nullFunction};

    EXPECT_FALSE(static_cast<bool>(fromNullptr));
    EXPECT_FALSE(static_cast<bool>(fromNullFunction));
}

// AS-MF-002
TEST_F(MoveOnlyFunctionTest, Given_MovedFromFunction_When_ConvertedToBool_Then_ItIsEmpty)
{
    MoveOnlyFunction<void()> source{[] {}};

    const MoveOnlyFunction<void()> target{std::move(source)};

    EXPECT_FALSE(static_cast<bool>(source)); // NOLINT(bugprone-use-after-move): the moved-from state is what is tested.
    EXPECT_TRUE(static_cast<bool>(target));
}

// AS-MF-002
TEST_F(MoveOnlyFunctionTest, Given_FunctionAssignedNullptr_When_ConvertedToBool_Then_ItIsEmptyAndTheCallableIsDestroyed)
{
    MoveOnlyFunction<int()> function{SmallTracedCallable{}};
    ASSERT_EQ(Tracer::alive, 1);

    function = nullptr;

    EXPECT_FALSE(static_cast<bool>(function));
    EXPECT_EQ(Tracer::alive, 0);
}

// AS-MF-003
TEST_F(MoveOnlyFunctionDeathTest, Given_EmptyFunction_When_Invoked_Then_ProcessAbortsWithAMessage)
{
    EXPECT_EXIT(
        {
            MoveOnlyFunction<void()> empty;
            empty();
        },
        ::testing::KilledBySignal(SIGABRT), "empty MoveOnlyFunction");
}

// AS-MF-003
TEST_F(MoveOnlyFunctionDeathTest, Given_MovedFromFunction_When_Invoked_Then_ProcessAborts)
{
    EXPECT_EXIT(
        {
            MoveOnlyFunction<void()> source{[] {}};
            const MoveOnlyFunction<void()> target{std::move(source)};
            source(); // NOLINT(bugprone-use-after-move): invoking a moved-from function is what is tested.
        },
        ::testing::KilledBySignal(SIGABRT), "empty MoveOnlyFunction");
}

// AS-MF-004
TEST_F(MoveOnlyFunctionTest, Given_ArgumentsOfSeveralKinds_When_Invoked_Then_TheyAreForwardedAndTheResultIsReturned)
{
    MoveOnlyFunction<std::string(std::unique_ptr<int>, const std::string&, int&)> function{
        [](std::unique_ptr<int> owned, const std::string& text, int& counter) {
            ++counter;
            return text + std::to_string(*owned);
        }};
    int counter = 0;

    const std::string actual = function(std::make_unique<int>(5), "value ", counter);

    EXPECT_EQ(actual, "value 5");
    EXPECT_EQ(counter, 1);
}

// AS-MF-004
TEST_F(MoveOnlyFunctionTest, Given_CallableThatThrows_When_Invoked_Then_TheExceptionReachesTheCaller)
{
    MoveOnlyFunction<void()> function{[] { throw std::runtime_error{"from the callable"}; }};

    EXPECT_THROW(function(), std::runtime_error);
}

// AS-MF-004
TEST_F(MoveOnlyFunctionTest, Given_MutableCallable_When_InvokedTwice_Then_ItKeepsItsState)
{
    MoveOnlyFunction<int()> function{[count = 0]() mutable { return ++count; }};

    EXPECT_EQ(function(), 1);
    EXPECT_EQ(function(), 2);
}

// AS-MF-005
TEST_F(MoveOnlyFunctionTest, Given_FunctionType_When_Moved_Then_NeitherConstructionNorAssignmentThrows)
{
    static_assert(std::is_nothrow_move_constructible_v<MoveOnlyFunction<void()>>);
    static_assert(std::is_nothrow_move_assignable_v<MoveOnlyFunction<void()>>);
    static_assert(!std::is_copy_constructible_v<MoveOnlyFunction<void()>>);
    SUCCEED();
}

// AS-MF-005
TEST_F(MoveOnlyFunctionTest, Given_InlineAndHeapCallables_When_Moved_Then_TheTargetHoldsTheCallableAndTheSourceIsEmpty)
{
    MoveOnlyFunction<int()> small{SmallTracedCallable{}};
    MoveOnlyFunction<int()> large{LargeTracedCallable{}};

    MoveOnlyFunction<int()> movedSmall{std::move(small)};
    MoveOnlyFunction<int()> movedLarge;
    movedLarge = std::move(large);

    EXPECT_EQ(movedSmall(), 1);
    EXPECT_EQ(movedLarge(), 2);
    EXPECT_FALSE(static_cast<bool>(small)); // NOLINT(bugprone-use-after-move)
    EXPECT_FALSE(static_cast<bool>(large)); // NOLINT(bugprone-use-after-move)
    EXPECT_EQ(Tracer::alive, 2);
}

// AS-MF-005, AS-MF-007
TEST_F(MoveOnlyFunctionTest, Given_FunctionHoldingACallable_When_MoveAssignedOverIt_Then_TheOldCallableIsDestroyed)
{
    MoveOnlyFunction<int()> target{SmallTracedCallable{}};
    MoveOnlyFunction<int()> source{LargeTracedCallable{}};
    ASSERT_EQ(Tracer::alive, 2);

    target = std::move(source);

    EXPECT_EQ(Tracer::alive, 1);
    EXPECT_EQ(target(), 2);
}

// AS-MF-005
TEST_F(MoveOnlyFunctionTest, Given_FunctionHoldingACallable_When_MoveAssignedToItself_Then_ItStillHoldsTheCallable)
{
    MoveOnlyFunction<int()> function{SmallTracedCallable{}};
    MoveOnlyFunction<int()>& alias = function;

    function = std::move(alias);

    ASSERT_TRUE(static_cast<bool>(function));
    EXPECT_EQ(function(), 1);
    EXPECT_EQ(Tracer::alive, 1);
}

// AS-MF-006
TEST_F(MoveOnlyFunctionTest, Given_CallableWhoseMoveThrows_When_Constructing_Then_NoFunctionIsCreatedAndNothingLeaks)
{
    ThrowingMoveCallable callable;
    ASSERT_EQ(Tracer::alive, 1);
    Tracer::movesBeforeThrow = 0;

    EXPECT_THROW((MoveOnlyFunction<int()>{std::move(callable)}), std::runtime_error);

    Tracer::movesBeforeThrow = -1;
    EXPECT_EQ(Tracer::alive, 1) << "only the original callable may be alive";
}

// AS-MF-006
TEST_F(MoveOnlyFunctionTest, Given_CallableWhoseCopyThrows_When_ConstructedFromAnLvalue_Then_NoFunctionIsCreatedAndNothingLeaks)
{
    struct ThrowingCopy
    {
        Tracer tracer;

        ThrowingCopy() = default;
        ThrowingCopy(const ThrowingCopy& /*other*/)
        {
            throw std::runtime_error{"copy failed"};
        }
        ThrowingCopy(ThrowingCopy&&) = delete;

        void operator()() const {}
    };
    const ThrowingCopy callable;
    ASSERT_EQ(Tracer::alive, 1);

    EXPECT_THROW((MoveOnlyFunction<void()>{callable}), std::runtime_error);

    EXPECT_EQ(Tracer::alive, 1);
}

// AS-MF-006
TEST_F(MoveOnlyFunctionTest, Given_ThrowingMoveAndAnExistingFunction_When_AssigningAFunction_Then_TheExistingOneIsUntouched)
{
    MoveOnlyFunction<int()> function{SmallTracedCallable{}};
    ThrowingMoveCallable callable;
    Tracer::movesBeforeThrow = 0;

    EXPECT_THROW(function = MoveOnlyFunction<int()>{std::move(callable)}, std::runtime_error);

    Tracer::movesBeforeThrow = -1;
    ASSERT_TRUE(static_cast<bool>(function));
    EXPECT_EQ(function(), 1);
}

// AS-MF-007
TEST_F(MoveOnlyFunctionTest, Given_InlineCallable_When_FunctionIsDestroyed_Then_TheCaptureIsDestroyedExactlyOnce)
{
    {
        MoveOnlyFunction<int()> function{SmallTracedCallable{}};
        ASSERT_EQ(Tracer::alive, 1);
        const MoveOnlyFunction<int()> moved{std::move(function)};
        EXPECT_EQ(Tracer::alive, 1);
    }

    EXPECT_EQ(Tracer::alive, 0);
    EXPECT_EQ(Tracer::constructed, Tracer::destroyed) << "every construction pairs with exactly one destruction";
}

// AS-MF-007
TEST_F(MoveOnlyFunctionTest, Given_HeapCallable_When_FunctionIsDestroyed_Then_TheCaptureIsDestroyedExactlyOnce)
{
    {
        MoveOnlyFunction<int()> function{LargeTracedCallable{}};
        ASSERT_EQ(Tracer::alive, 1);
        const MoveOnlyFunction<int()> moved{std::move(function)};
        EXPECT_EQ(Tracer::alive, 1);
    }

    EXPECT_EQ(Tracer::alive, 0);
    EXPECT_EQ(Tracer::constructed, Tracer::destroyed);
}

// AS-MF-007
TEST_F(MoveOnlyFunctionTest, Given_FunctionHoldingACapture_When_AssignedNullptrOrDestroyedEmpty_Then_NothingIsDestroyedTwice)
{
    MoveOnlyFunction<int()> function{LargeTracedCallable{}};
    function = nullptr;
    function = nullptr;

    EXPECT_EQ(Tracer::alive, 0);
}

// AS-MF-008
TEST_F(MoveOnlyFunctionTest, Given_CaptureOfThreePointers_When_Constructed_Moved_And_Invoked_Then_NothingIsAllocated)
{
    void* first = static_cast<void*>(&first);
    void* second = static_cast<void*>(&second);
    void* third = static_cast<void*>(&third);
    const std::size_t before = allocationCount.load();

    std::size_t result = 0;
    {
        MoveOnlyFunction<std::size_t()> function{[first, second, third] {
            return reinterpret_cast<std::size_t>(first) ^ reinterpret_cast<std::size_t>(second) ^ reinterpret_cast<std::size_t>(third);
        }};
        MoveOnlyFunction<std::size_t()> moved{std::move(function)};
        result = moved();
    }

    const std::size_t after = allocationCount.load();
    EXPECT_EQ(after - before, 0U);
    EXPECT_NE(result, 0U);
}

// AS-MF-008
TEST_F(MoveOnlyFunctionTest, Given_CaptureLargerThanThreePointers_When_Constructed_Then_TheStorageIsAllocated)
{
    void* pointers[4] = {};
    const std::size_t before = allocationCount.load();

    {
        MoveOnlyFunction<void*()> function{[pointers] { return pointers[0]; }};
        MoveOnlyFunction<void*()> moved{std::move(function)};
        std::ignore = moved();
    }

    const std::size_t after = allocationCount.load();
    EXPECT_EQ(after - before, 1U) << "one allocation when constructed; moving only hands the pointer over";
}

// NOLINTEND(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays, cppcoreguidelines-special-member-functions,
// hicpp-special-member-functions, bugprone-exception-escape, readability-function-cognitive-complexity,
// cppcoreguidelines-pro-type-reinterpret-cast)
