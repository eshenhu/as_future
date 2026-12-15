// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/assert.h"

#include <concepts>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace as {

/** @brief The default error of Expected: an empty tag that says the operation failed and nothing more. */
struct Failure
{
    friend constexpr bool operator==(Failure, Failure) noexcept = default;
};

/** @brief Tag that selects the Expected constructor that builds the error in place. Same as C++23 @c std::unexpect_t. */
struct unexpect_t
{
    explicit unexpect_t() = default;
};

inline constexpr unexpect_t unexpect{};

/**
 * @brief Wraps an error so it can be passed where an Expected is initialised.
 *
 * Same semantics as C++23 @c std::unexpected.
 *
 * @tparam E The error type.
 */
template<typename E>
class Unexpected
{
public:
    constexpr Unexpected(const Unexpected&) = default;
    constexpr Unexpected(Unexpected&&) = default;

    template<typename Err = E>
        requires(!std::same_as<std::remove_cvref_t<Err>, Unexpected> && std::constructible_from<E, Err>)
    // NOLINTNEXTLINE(bugprone-forwarding-reference-overload): same as std::unexpected.
    constexpr explicit Unexpected(Err&& error)
        : m_error(std::forward<Err>(error))
    {}

    constexpr Unexpected& operator=(const Unexpected&) = default;
    constexpr Unexpected& operator=(Unexpected&&) = default;

    [[nodiscard]] constexpr const E& error() const& noexcept
    {
        return m_error;
    }

    [[nodiscard]] constexpr E& error() & noexcept
    {
        return m_error;
    }

    [[nodiscard]] constexpr const E&& error() const&& noexcept
    {
        return std::move(m_error);
    }

    [[nodiscard]] constexpr E&& error() && noexcept
    {
        return std::move(m_error);
    }

private:
    E m_error;
};

template<typename E>
Unexpected(E) -> Unexpected<E>;

template<typename T, typename E>
class Expected;

namespace detail {

template<typename>
inline constexpr bool isUnexpected = false;

template<typename E>
inline constexpr bool isUnexpected<Unexpected<E>> = true;

template<typename>
inline constexpr bool isExpected = false;

template<typename T, typename E>
inline constexpr bool isExpected<Expected<T, E>> = true;

template<typename Result, typename E>
inline constexpr bool isExpectedWithError = false;

template<typename T, typename E>
inline constexpr bool isExpectedWithError<Expected<T, E>, E> = true;

template<typename Result, typename T>
inline constexpr bool isExpectedWithValue = false;

template<typename T, typename E>
inline constexpr bool isExpectedWithValue<Expected<T, E>, T> = true;

/** @brief @p F can be called with the value of an Expected (no arguments for void) and returns an Expected with the same error type. */
template<typename F, typename E, typename... Value>
concept AndThenCallable = std::invocable<F, Value...> && isExpectedWithError<std::remove_cvref_t<std::invoke_result_t<F, Value...>>, E>;

/** @brief @p F can be called with the error of an Expected and returns an Expected with the same value type. */
template<typename F, typename Error, typename T>
concept OrElseCallable = std::invocable<F, Error> && isExpectedWithValue<std::remove_cvref_t<std::invoke_result_t<F, Error>>, T>;

/** @brief @p F can be called with @p Arguments and returns something an Expected can hold or, for void, a void Expected. */
template<typename F, typename... Arguments>
concept TransformCallable = std::invocable<F, Arguments...> && (std::is_void_v<std::remove_cv_t<std::invoke_result_t<F, Arguments...>>> ||
                                                                std::is_object_v<std::remove_cv_t<std::invoke_result_t<F, Arguments...>>>);

/**
 * @brief True when an Expected member can be replaced by a @p New built from @p Args without leaving the object half changed.
 *
 * The construction cannot throw, or the new member can be built aside and then moved in without throwing.
 */
template<typename New, typename... Args>
inline constexpr bool canReplace =
    std::is_nothrow_constructible_v<New, Args...> || (std::constructible_from<New, Args...> && std::is_nothrow_move_constructible_v<New>);

} // namespace detail

/**
 * @brief A value that holds either a result of type @p T or an error of type @p E.
 *
 * Errors are values: the library never throws. Expected follows the interface of C++23 @c std::expected, so it can become
 * an alias once the baseline is C++23. @c Expected<T> means @c Expected<T, Failure>. Calling @c value(),
 * @c operator*, @c operator-> or @c error() in the wrong state is a contract violation. The type never throws
 * @c bad_expected_access.
 *
 * @tparam T The result type, or @c void.
 * @tparam E The error type. Defaults to @c Failure.
 */
template<typename T, typename E = Failure>
class Expected
{
public:
    using value_type = T;
    using error_type = E;
    using unexpected_type = Unexpected<E>;

    template<typename U = T>
        requires(!std::same_as<std::remove_cvref_t<U>, Expected> && !std::same_as<std::remove_cvref_t<U>, unexpected_type> &&
                 std::constructible_from<T, U>)
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions, bugprone-forwarding-reference-overload): same as
    // std::expected.
    constexpr Expected(U&& value)
        : m_value(std::forward<U>(value))
        , m_hasValue(true)
    {}

    template<typename G>
        requires std::constructible_from<E, const G&>
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions): same as std::expected.
    constexpr Expected(const Unexpected<G>& unexpected)
        : m_error(unexpected.error())
        , m_hasValue(false)
    {}

    template<typename G>
        requires std::constructible_from<E, G>
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions): same as std::expected.
    constexpr Expected(Unexpected<G>&& unexpected)
        : m_error(std::move(unexpected).error())
        , m_hasValue(false)
    {}

    /** @brief Holds a value-initialised @c T. */
    constexpr Expected()
        requires std::default_initializable<T>
        : m_value()
        , m_hasValue(true)
    {}

    template<typename... Args>
        requires std::constructible_from<T, Args...>
    constexpr explicit Expected(std::in_place_t /*tag*/, Args&&... args)
        : m_value(std::forward<Args>(args)...)
        , m_hasValue(true)
    {}

    template<typename... Args>
        requires std::constructible_from<E, Args...>
    constexpr explicit Expected(unexpect_t /*tag*/, Args&&... args)
        : m_error(std::forward<Args>(args)...)
        , m_hasValue(false)
    {}

    constexpr Expected(const Expected& other)
        requires(std::is_copy_constructible_v<T> && std::is_copy_constructible_v<E>)
        : m_hasValue(other.m_hasValue)
    {
        constructFrom(other);
    }

    constexpr Expected(Expected&& other) noexcept(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_constructible_v<E>)
        requires(std::is_move_constructible_v<T> && std::is_move_constructible_v<E>)
        : m_hasValue(other.m_hasValue)
    {
        constructFrom(std::move(other));
    }

    /**
     * @brief Assignment needs a state change to be exception safe without @c try, so the new member must be constructible without throwing,
     * directly or by a nothrow move. @c std::expected accepts more types here.
     */
    constexpr Expected& operator=(const Expected& other)
        requires(std::is_copy_assignable_v<T> && std::is_copy_assignable_v<E> && detail::canReplace<T, const T&> &&
                 detail::canReplace<E, const E&>)
    {
        if (this != &other) {
            assignFrom(other);
        }
        return *this;
    }

    constexpr Expected&
    operator=(Expected&& other) noexcept(std::is_nothrow_move_assignable_v<T> && std::is_nothrow_move_constructible_v<T> &&
                                         std::is_nothrow_move_assignable_v<E> && std::is_nothrow_move_constructible_v<E>)
        requires(std::is_move_assignable_v<T> && std::is_move_assignable_v<E> && detail::canReplace<T, T> && detail::canReplace<E, E>)
    {
        if (this != &other) {
            assignFrom(std::move(other));
        }
        return *this;
    }

    template<typename U = T>
        requires(!std::same_as<std::remove_cvref_t<U>, Expected> && !detail::isUnexpected<std::remove_cvref_t<U>> &&
                 std::constructible_from<T, U> && std::is_assignable_v<T&, U> && detail::canReplace<T, U>)
    constexpr Expected& operator=(U&& value)
    {
        if (m_hasValue) {
            m_value = std::forward<U>(value);
        } else {
            reinitialize(std::addressof(m_value), std::addressof(m_error), true, std::forward<U>(value));
        }
        return *this;
    }

    template<typename G>
        requires(std::constructible_from<E, const G&> && std::is_assignable_v<E&, const G&> && detail::canReplace<E, const G&>)
    constexpr Expected& operator=(const Unexpected<G>& unexpected)
    {
        assignError(unexpected.error());
        return *this;
    }

    template<typename G>
        requires(std::constructible_from<E, G> && std::is_assignable_v<E&, G> && detail::canReplace<E, G>)
    constexpr Expected& operator=(Unexpected<G>&& unexpected)
    {
        assignError(std::move(unexpected).error());
        return *this;
    }

    constexpr ~Expected()
    {
        if (m_hasValue) {
            std::destroy_at(std::addressof(m_value));
        } else {
            std::destroy_at(std::addressof(m_error));
        }
    }

    /** @brief Destroys the current content and constructs a value in its place. */
    template<typename... Args>
        requires std::is_nothrow_constructible_v<T, Args...>
    constexpr T& emplace(Args&&... args) noexcept
    {
        if (m_hasValue) {
            std::destroy_at(std::addressof(m_value));
        } else {
            std::destroy_at(std::addressof(m_error));
        }
        m_hasValue = true;
        return *std::construct_at(std::addressof(m_value), std::forward<Args>(args)...);
    }

    /** @brief Returns whether the object holds a value. */
    [[nodiscard]] constexpr bool has_value() const noexcept
    {
        return m_hasValue;
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept
    {
        return m_hasValue;
    }

    /** @brief Access to the value. Calling any of these on an object that holds an error is a contract violation. */
    [[nodiscard]] constexpr T& value() &
    {
        requireValue("value()");
        return m_value;
    }

    [[nodiscard]] constexpr const T& value() const&
    {
        requireValue("value()");
        return m_value;
    }

    [[nodiscard]] constexpr T&& value() &&
    {
        requireValue("value()");
        return std::move(m_value);
    }

    [[nodiscard]] constexpr const T&& value() const&&
    {
        requireValue("value()");
        return std::move(m_value);
    }

    [[nodiscard]] constexpr T& operator*() &
    {
        requireValue("operator*");
        return m_value;
    }

    [[nodiscard]] constexpr const T& operator*() const&
    {
        requireValue("operator*");
        return m_value;
    }

    [[nodiscard]] constexpr T&& operator*() &&
    {
        requireValue("operator*");
        return std::move(m_value);
    }

    [[nodiscard]] constexpr const T&& operator*() const&&
    {
        requireValue("operator*");
        return std::move(m_value);
    }

    [[nodiscard]] constexpr T* operator->()
    {
        requireValue("operator->");
        return std::addressof(m_value);
    }

    [[nodiscard]] constexpr const T* operator->() const
    {
        requireValue("operator->");
        return std::addressof(m_value);
    }

    /** @brief Access to the error. Calling any of these on an object that holds a value is a contract violation. */
    [[nodiscard]] constexpr E& error() &
    {
        requireError("error()");
        return m_error;
    }

    [[nodiscard]] constexpr const E& error() const&
    {
        requireError("error()");
        return m_error;
    }

    [[nodiscard]] constexpr E&& error() &&
    {
        requireError("error()");
        return std::move(m_error);
    }

    [[nodiscard]] constexpr const E&& error() const&&
    {
        requireError("error()");
        return std::move(m_error);
    }

    /** @brief Returns the value, or @c fallback converted to @c T when the object holds an error. */
    template<typename U>
        requires(std::is_copy_constructible_v<T> && std::is_convertible_v<U, T>)
    [[nodiscard]] constexpr T value_or(U&& fallback) const&
    {
        return m_hasValue ? m_value : static_cast<T>(std::forward<U>(fallback));
    }

    template<typename U>
        requires(std::is_move_constructible_v<T> && std::is_convertible_v<U, T>)
    [[nodiscard]] constexpr T value_or(U&& fallback) &&
    {
        return m_hasValue ? std::move(m_value) : static_cast<T>(std::forward<U>(fallback));
    }

    /**
     * @brief Calls @c f with the value and returns its result, which must be an @c Expected with the same error type. An error is carried
     * over without calling @c f.
     */
    template<typename F>
        requires(std::is_copy_constructible_v<E> && detail::AndThenCallable<F, E, T&>)
    [[nodiscard]] constexpr auto and_then(F&& f) &
    {
        return andThenOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_copy_constructible_v<E> && detail::AndThenCallable<F, E, const T&>)
    [[nodiscard]] constexpr auto and_then(F&& f) const&
    {
        return andThenOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<E> && detail::AndThenCallable<F, E, T &&>)
    [[nodiscard]] constexpr auto and_then(F&& f) &&
    {
        return andThenOf(std::move(*this), std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<E> && detail::AndThenCallable<F, E, const T &&>)
    [[nodiscard]] constexpr auto and_then(F&& f) const&&
    {
        return andThenOf(std::move(*this), std::forward<F>(f));
    }

    /**
     * @brief Calls @c f with the error and returns its result, which must be an @c Expected with the same value type. A value is carried
     * over without calling @c f.
     */
    template<typename F>
        requires(std::is_copy_constructible_v<T> && detail::OrElseCallable<F, E&, T>)
    [[nodiscard]] constexpr auto or_else(F&& f) &
    {
        return orElseOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_copy_constructible_v<T> && detail::OrElseCallable<F, const E&, T>)
    [[nodiscard]] constexpr auto or_else(F&& f) const&
    {
        return orElseOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<T> && detail::OrElseCallable<F, E &&, T>)
    [[nodiscard]] constexpr auto or_else(F&& f) &&
    {
        return orElseOf(std::move(*this), std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<T> && detail::OrElseCallable<F, const E &&, T>)
    [[nodiscard]] constexpr auto or_else(F&& f) const&&
    {
        return orElseOf(std::move(*this), std::forward<F>(f));
    }

    /** @brief Calls @c f with the value and returns an @c Expected that holds its result. An error is carried over without calling @c f. */
    template<typename F>
        requires(std::is_copy_constructible_v<E> && detail::TransformCallable<F, T&>)
    [[nodiscard]] constexpr auto transform(F&& f) &
    {
        return transformOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_copy_constructible_v<E> && detail::TransformCallable<F, const T&>)
    [[nodiscard]] constexpr auto transform(F&& f) const&
    {
        return transformOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<E> && detail::TransformCallable<F, T &&>)
    [[nodiscard]] constexpr auto transform(F&& f) &&
    {
        return transformOf(std::move(*this), std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<E> && detail::TransformCallable<F, const T &&>)
    [[nodiscard]] constexpr auto transform(F&& f) const&&
    {
        return transformOf(std::move(*this), std::forward<F>(f));
    }

    /**
     * @brief Calls @c f with the error and returns an Expected that holds that result as the error.
     *
     * A value is carried over without calling @p f.
     */
    template<typename F>
        requires(std::is_copy_constructible_v<T> && detail::TransformCallable<F, E&>)
    [[nodiscard]] constexpr auto transform_error(F&& f) &
    {
        return transformErrorOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_copy_constructible_v<T> && detail::TransformCallable<F, const E&>)
    [[nodiscard]] constexpr auto transform_error(F&& f) const&
    {
        return transformErrorOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<T> && detail::TransformCallable<F, E &&>)
    [[nodiscard]] constexpr auto transform_error(F&& f) &&
    {
        return transformErrorOf(std::move(*this), std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<T> && detail::TransformCallable<F, const E &&>)
    [[nodiscard]] constexpr auto transform_error(F&& f) const&&
    {
        return transformErrorOf(std::move(*this), std::forward<F>(f));
    }

private:
    /** @brief The member that is live, with the value category and constness of @p self. */
    template<typename Self>
    static constexpr decltype(auto) valueOf(Self&& self) noexcept
    {
        return (std::forward<Self>(self).m_value);
    }

    template<typename Self>
    static constexpr decltype(auto) errorOf(Self&& self) noexcept
    {
        return (std::forward<Self>(self).m_error);
    }

    template<typename Self, typename F>
    static constexpr auto andThenOf(Self&& self, F&& f)
    {
        using Result = std::remove_cvref_t<std::invoke_result_t<F, decltype(valueOf(std::forward<Self>(self)))>>;
        if (self.m_hasValue) {
            return std::invoke(std::forward<F>(f), valueOf(std::forward<Self>(self)));
        }
        return Result(unexpect, errorOf(std::forward<Self>(self)));
    }

    template<typename Self, typename F>
    static constexpr auto orElseOf(Self&& self, F&& f)
    {
        using Result = std::remove_cvref_t<std::invoke_result_t<F, decltype(errorOf(std::forward<Self>(self)))>>;
        if (self.m_hasValue) {
            return Result(std::in_place, valueOf(std::forward<Self>(self)));
        }
        return std::invoke(std::forward<F>(f), errorOf(std::forward<Self>(self)));
    }

    template<typename Self, typename F>
    static constexpr auto transformOf(Self&& self, F&& f)
    {
        using Mapped = std::remove_cv_t<std::invoke_result_t<F, decltype(valueOf(std::forward<Self>(self)))>>;
        using Result = Expected<Mapped, E>;
        if (!self.m_hasValue) {
            return Result(unexpect, errorOf(std::forward<Self>(self)));
        }
        if constexpr (std::is_void_v<Mapped>) {
            std::invoke(std::forward<F>(f), valueOf(std::forward<Self>(self)));
            return Result();
        } else {
            return Result(std::in_place, std::invoke(std::forward<F>(f), valueOf(std::forward<Self>(self))));
        }
    }

    template<typename Self, typename F>
    static constexpr auto transformErrorOf(Self&& self, F&& f)
    {
        using Mapped = std::remove_cv_t<std::invoke_result_t<F, decltype(errorOf(std::forward<Self>(self)))>>;
        using Result = Expected<T, Mapped>;
        if (self.m_hasValue) {
            return Result(std::in_place, valueOf(std::forward<Self>(self)));
        }
        return Result(unexpect, std::invoke(std::forward<F>(f), errorOf(std::forward<Self>(self))));
    }

    /** @brief Construct the member that matches @c m_hasValue. The storage must be empty. */
    template<typename Other>
    constexpr void constructFrom(Other&& other)
    {
        if (m_hasValue) {
            std::construct_at(std::addressof(m_value), std::forward<Other>(other).m_value);
        } else {
            std::construct_at(std::addressof(m_error), std::forward<Other>(other).m_error);
        }
    }

    template<typename Other>
    constexpr void assignFrom(Other&& other)
    {
        if (other.m_hasValue) {
            if (m_hasValue) {
                m_value = std::forward<Other>(other).m_value;
            } else {
                reinitialize(std::addressof(m_value), std::addressof(m_error), true, std::forward<Other>(other).m_value);
            }
        } else {
            assignError(std::forward<Other>(other).m_error);
        }
    }

    template<typename Source>
    constexpr void assignError(Source&& source)
    {
        if (m_hasValue) {
            reinitialize(std::addressof(m_error), std::addressof(m_value), false, std::forward<Source>(source));
        } else {
            m_error = std::forward<Source>(source);
        }
    }

    /**
     * @brief Replace the live member @p oldMember by a new member built from @p args.
     *
     * The new member is built before the old one is destroyed unless that cannot throw, so a failing construction leaves
     * the object unchanged.
     */
    template<typename New, typename Old, typename... Args>
    constexpr void reinitialize(New* newMember, Old* oldMember, bool newHasValue, Args&&... args)
    {
        if constexpr (std::is_nothrow_constructible_v<New, Args...>) {
            std::destroy_at(oldMember);
            std::construct_at(newMember, std::forward<Args>(args)...);
        } else {
            New temporary(std::forward<Args>(args)...);
            std::destroy_at(oldMember);
            std::construct_at(newMember, std::move(temporary));
        }
        m_hasValue = newHasValue;
    }

    constexpr void requireValue(const char* accessor) const
    {
        assertThat(m_hasValue, "{} called on an Expected that holds an error", accessor);
    }

    constexpr void requireError(const char* accessor) const
    {
        assertThat(!m_hasValue, "{} called on an Expected that holds a value", accessor);
    }

    union
    {
        T m_value;
        E m_error;
    };

    bool m_hasValue;
};

/**
 * @brief An Expected with no payload: either a value (there is none) or an error of type @p E.
 *
 * The accessors and operations are those of the general template, minus everything that needs a value.
 */
template<typename E>
class Expected<void, E>
{
public:
    using value_type = void;
    using error_type = E;
    using unexpected_type = Unexpected<E>;

    /** @brief Holds a value, which is nothing. */
    constexpr Expected() noexcept
        : m_none()
        , m_hasValue(true)
    {}

    constexpr explicit Expected(std::in_place_t /*tag*/) noexcept
        : m_none()
        , m_hasValue(true)
    {}

    template<typename... Args>
        requires std::constructible_from<E, Args...>
    constexpr explicit Expected(unexpect_t /*tag*/, Args&&... args)
        : m_error(std::forward<Args>(args)...)
        , m_hasValue(false)
    {}

    template<typename G>
        requires std::constructible_from<E, const G&>
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions): same as std::expected.
    constexpr Expected(const Unexpected<G>& unexpected)
        : m_error(unexpected.error())
        , m_hasValue(false)
    {}

    template<typename G>
        requires std::constructible_from<E, G>
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions): same as std::expected.
    constexpr Expected(Unexpected<G>&& unexpected)
        : m_error(std::move(unexpected).error())
        , m_hasValue(false)
    {}

    constexpr Expected(const Expected& other)
        requires std::is_copy_constructible_v<E>
        : m_none()
        , m_hasValue(true)
    {
        constructFrom(other);
    }

    constexpr Expected(Expected&& other) noexcept(std::is_nothrow_move_constructible_v<E>)
        requires std::is_move_constructible_v<E>
        : m_none()
        , m_hasValue(true)
    {
        constructFrom(std::move(other));
    }

    constexpr Expected& operator=(const Expected& other)
        requires(std::is_copy_assignable_v<E> && detail::canReplace<E, const E&>)
    {
        if (this != &other) {
            assignFrom(other);
        }
        return *this;
    }

    constexpr Expected& operator=(Expected&& other) noexcept(std::is_nothrow_move_assignable_v<E> &&
                                                             std::is_nothrow_move_constructible_v<E>)
        requires(std::is_move_assignable_v<E> && detail::canReplace<E, E>)
    {
        if (this != &other) {
            assignFrom(std::move(other));
        }
        return *this;
    }

    template<typename G>
        requires(std::constructible_from<E, const G&> && std::is_assignable_v<E&, const G&> && detail::canReplace<E, const G&>)
    constexpr Expected& operator=(const Unexpected<G>& unexpected)
    {
        assignError(unexpected.error());
        return *this;
    }

    template<typename G>
        requires(std::constructible_from<E, G> && std::is_assignable_v<E&, G> && detail::canReplace<E, G>)
    constexpr Expected& operator=(Unexpected<G>&& unexpected)
    {
        assignError(std::move(unexpected).error());
        return *this;
    }

    constexpr ~Expected()
    {
        if (!m_hasValue) {
            std::destroy_at(std::addressof(m_error));
        }
    }

    /** @brief Destroys the error, if there is one, and holds a value again. */
    constexpr void emplace() noexcept
    {
        if (!m_hasValue) {
            std::destroy_at(std::addressof(m_error));
            m_hasValue = true;
        }
    }

    [[nodiscard]] constexpr bool has_value() const noexcept
    {
        return m_hasValue;
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept
    {
        return m_hasValue;
    }

    /** @brief Both are contract violations when the object holds an error. */
    constexpr void operator*() const
    {
        requireValue("operator*");
    }

    constexpr void value() const&
    {
        requireValue("value()");
    }

    constexpr void value() &&
    {
        requireValue("value()");
    }

    /** @brief Access to the error. Calling any of these on an object that holds a value is a contract violation. */
    [[nodiscard]] constexpr E& error() &
    {
        requireError("error()");
        return m_error;
    }

    [[nodiscard]] constexpr const E& error() const&
    {
        requireError("error()");
        return m_error;
    }

    [[nodiscard]] constexpr E&& error() &&
    {
        requireError("error()");
        return std::move(m_error);
    }

    [[nodiscard]] constexpr const E&& error() const&&
    {
        requireError("error()");
        return std::move(m_error);
    }

    /**
     * @brief Calls @c f without arguments and returns its result, which must be an @c Expected with the same error type. An error is
     * carried over without calling @c f.
     */
    template<typename F>
        requires(std::is_copy_constructible_v<E> && detail::AndThenCallable<F, E>)
    [[nodiscard]] constexpr auto and_then(F&& f) &
    {
        return andThenOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_copy_constructible_v<E> && detail::AndThenCallable<F, E>)
    [[nodiscard]] constexpr auto and_then(F&& f) const&
    {
        return andThenOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<E> && detail::AndThenCallable<F, E>)
    [[nodiscard]] constexpr auto and_then(F&& f) &&
    {
        return andThenOf(std::move(*this), std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<E> && detail::AndThenCallable<F, E>)
    [[nodiscard]] constexpr auto and_then(F&& f) const&&
    {
        return andThenOf(std::move(*this), std::forward<F>(f));
    }

    /**
     * @brief Calls @c f with the error and returns its result, which must be a void Expected.
     *
     * When this object holds a value, that value is carried over without calling @p f.
     */
    template<typename F>
        requires detail::OrElseCallable<F, E&, void>
    [[nodiscard]] constexpr auto or_else(F&& f) &
    {
        return orElseOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires detail::OrElseCallable<F, const E&, void>
    [[nodiscard]] constexpr auto or_else(F&& f) const&
    {
        return orElseOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires detail::OrElseCallable<F, E&&, void>
    [[nodiscard]] constexpr auto or_else(F&& f) &&
    {
        return orElseOf(std::move(*this), std::forward<F>(f));
    }

    template<typename F>
        requires detail::OrElseCallable<F, const E&&, void>
    [[nodiscard]] constexpr auto or_else(F&& f) const&&
    {
        return orElseOf(std::move(*this), std::forward<F>(f));
    }

    /**
     * @brief Calls @c f without arguments and returns an @c Expected that holds its result. An error is carried over without calling @c f.
     */
    template<typename F>
        requires(std::is_copy_constructible_v<E> && detail::TransformCallable<F>)
    [[nodiscard]] constexpr auto transform(F&& f) &
    {
        return transformOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_copy_constructible_v<E> && detail::TransformCallable<F>)
    [[nodiscard]] constexpr auto transform(F&& f) const&
    {
        return transformOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<E> && detail::TransformCallable<F>)
    [[nodiscard]] constexpr auto transform(F&& f) &&
    {
        return transformOf(std::move(*this), std::forward<F>(f));
    }

    template<typename F>
        requires(std::is_move_constructible_v<E> && detail::TransformCallable<F>)
    [[nodiscard]] constexpr auto transform(F&& f) const&&
    {
        return transformOf(std::move(*this), std::forward<F>(f));
    }

    /**
     * @brief Calls @c f with the error and returns a void Expected that holds that result as the error.
     *
     * When this object holds a value, that value is carried over without calling @p f.
     */
    template<typename F>
        requires detail::TransformCallable<F, E&>
    [[nodiscard]] constexpr auto transform_error(F&& f) &
    {
        return transformErrorOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires detail::TransformCallable<F, const E&>
    [[nodiscard]] constexpr auto transform_error(F&& f) const&
    {
        return transformErrorOf(*this, std::forward<F>(f));
    }

    template<typename F>
        requires detail::TransformCallable<F, E&&>
    [[nodiscard]] constexpr auto transform_error(F&& f) &&
    {
        return transformErrorOf(std::move(*this), std::forward<F>(f));
    }

    template<typename F>
        requires detail::TransformCallable<F, const E&&>
    [[nodiscard]] constexpr auto transform_error(F&& f) const&&
    {
        return transformErrorOf(std::move(*this), std::forward<F>(f));
    }

private:
    template<typename Self>
    static constexpr decltype(auto) errorOf(Self&& self) noexcept
    {
        return (std::forward<Self>(self).m_error);
    }

    template<typename Self, typename F>
    static constexpr auto andThenOf(Self&& self, F&& f)
    {
        using Result = std::remove_cvref_t<std::invoke_result_t<F>>;
        if (self.m_hasValue) {
            return std::invoke(std::forward<F>(f));
        }
        return Result(unexpect, errorOf(std::forward<Self>(self)));
    }

    template<typename Self, typename F>
    static constexpr auto orElseOf(Self&& self, F&& f)
    {
        if (self.m_hasValue) {
            return std::remove_cvref_t<std::invoke_result_t<F, decltype(errorOf(std::forward<Self>(self)))>>();
        }
        return std::invoke(std::forward<F>(f), errorOf(std::forward<Self>(self)));
    }

    template<typename Self, typename F>
    static constexpr auto transformOf(Self&& self, F&& f)
    {
        using Mapped = std::remove_cv_t<std::invoke_result_t<F>>;
        using Result = Expected<Mapped, E>;
        if (!self.m_hasValue) {
            return Result(unexpect, errorOf(std::forward<Self>(self)));
        }
        if constexpr (std::is_void_v<Mapped>) {
            std::invoke(std::forward<F>(f));
            return Result();
        } else {
            return Result(std::in_place, std::invoke(std::forward<F>(f)));
        }
    }

    template<typename Self, typename F>
    static constexpr auto transformErrorOf(Self&& self, F&& f)
    {
        using Mapped = std::remove_cv_t<std::invoke_result_t<F, decltype(errorOf(std::forward<Self>(self)))>>;
        using Result = Expected<void, Mapped>;
        if (self.m_hasValue) {
            return Result();
        }
        return Result(unexpect, std::invoke(std::forward<F>(f), errorOf(std::forward<Self>(self))));
    }

    /** @brief Constructs the error of @c other, if it has one. The storage must hold a value. */
    template<typename Other>
    constexpr void constructFrom(Other&& other)
    {
        if (!other.m_hasValue) {
            std::construct_at(std::addressof(m_error), std::forward<Other>(other).m_error);
            m_hasValue = false;
        }
    }

    template<typename Other>
    constexpr void assignFrom(Other&& other)
    {
        if (other.m_hasValue) {
            emplace();
        } else {
            assignError(std::forward<Other>(other).m_error);
        }
    }

    template<typename Source>
    constexpr void assignError(Source&& source)
    {
        if (!m_hasValue) {
            m_error = std::forward<Source>(source);
        } else if constexpr (std::is_nothrow_constructible_v<E, Source>) {
            std::construct_at(std::addressof(m_error), std::forward<Source>(source));
            m_hasValue = false;
        } else {
            E temporary(std::forward<Source>(source));
            std::construct_at(std::addressof(m_error), std::move(temporary));
            m_hasValue = false;
        }
    }

    constexpr void requireValue(const char* accessor) const
    {
        assertThat(m_hasValue, "{} called on an Expected that holds an error", accessor);
    }

    constexpr void requireError(const char* accessor) const
    {
        assertThat(!m_hasValue, "{} called on an Expected that holds a value", accessor);
    }

    union
    {
        char m_none;
        E m_error;
    };

    bool m_hasValue;
};

/** @brief Two @c Unexpected are equal when their errors are. */
template<typename E1, typename E2>
[[nodiscard]] constexpr bool operator==(const Unexpected<E1>& lhs, const Unexpected<E2>& rhs)
{
    return static_cast<bool>(lhs.error() == rhs.error());
}

/** @brief Two @c Expected are equal when both hold equal values, or both hold equal errors. */
template<typename T1, typename E1, typename T2, typename E2>
    requires(!std::is_void_v<T1> && !std::is_void_v<T2>)
[[nodiscard]] constexpr bool operator==(const Expected<T1, E1>& lhs, const Expected<T2, E2>& rhs)
{
    if (lhs.has_value() != rhs.has_value()) {
        return false;
    }
    return lhs.has_value() ? static_cast<bool>(*lhs == *rhs) : static_cast<bool>(lhs.error() == rhs.error());
}

/** @brief Two void @c Expected are equal when both hold a value, or both hold equal errors. */
template<typename E1, typename E2>
[[nodiscard]] constexpr bool operator==(const Expected<void, E1>& lhs, const Expected<void, E2>& rhs)
{
    if (lhs.has_value() != rhs.has_value()) {
        return false;
    }
    return lhs.has_value() || static_cast<bool>(lhs.error() == rhs.error());
}

/** @brief An @c Expected equals a plain value when it holds a value that is equal to it. */
template<typename T, typename E, typename U>
    requires(!detail::isExpected<U> && !std::is_void_v<T>)
[[nodiscard]] constexpr bool operator==(const Expected<T, E>& lhs, const U& rhs)
{
    return lhs.has_value() && static_cast<bool>(*lhs == rhs);
}

/** @brief An @c Expected equals an @c Unexpected when it holds an error that is equal to it. */
template<typename T, typename E, typename G>
[[nodiscard]] constexpr bool operator==(const Expected<T, E>& lhs, const Unexpected<G>& rhs)
{
    return !lhs.has_value() && static_cast<bool>(lhs.error() == rhs.error());
}

} // namespace as
