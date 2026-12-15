// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/assert.h"

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace as {

template<typename Signature>
class MoveOnlyFunction;

/**
 * @brief A type-erased callable that can only be moved.
 *
 * It can own a callable with move-only captures. It follows the interface of C++23
 * @c std::move_only_function<R(Args...)> (without cv and ref qualifiers), so it can become an alias once the standard
 * library has it.
 *
 * A default-constructed or moved-from function is empty. Invoking an empty function is a contract violation. Moving
 * never throws. Constructing from a callable has the strong exception guarantee: if it throws, no function exists and
 * nothing is leaked. A callable that is nothrow-move-constructible and no larger than three pointers is stored inline;
 * any other callable is stored on the heap. The type is not copyable.
 *
 * @tparam R The result type.
 * @tparam Args The argument types.
 */
template<typename R, typename... Args>
class MoveOnlyFunction<R(Args...)>
{
public:
    MoveOnlyFunction() noexcept = default;

    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions): same as std::move_only_function.
    MoveOnlyFunction(std::nullptr_t /*null*/) noexcept {}

    /**
     * @brief Take ownership of @p callable.
     *
     * A null function pointer or member pointer gives an empty function.
     *
     * @param callable The callable to store.
     */
    template<typename F, typename Callable = std::decay_t<F>>
        requires(!std::same_as<Callable, MoveOnlyFunction> && !std::same_as<Callable, std::nullptr_t> &&
                 std::is_invocable_r_v<R, Callable&, Args...> && std::constructible_from<Callable, F>)
    // NOLINTNEXTLINE(google-explicit-constructor, hicpp-explicit-conversions, bugprone-forwarding-reference-overload): same as
    // std::move_only_function.
    MoveOnlyFunction(F&& callable)
    {
        if constexpr (std::is_pointer_v<Callable> || std::is_member_pointer_v<Callable>) {
            if (callable == nullptr) {
                return;
            }
        }
        Model<Callable>::create(m_storage, std::forward<F>(callable));
        m_table = &Model<Callable>::table;
    }

    MoveOnlyFunction(const MoveOnlyFunction&) = delete;
    MoveOnlyFunction& operator=(const MoveOnlyFunction&) = delete;

    MoveOnlyFunction(MoveOnlyFunction&& other) noexcept
    {
        takeFrom(other);
    }

    MoveOnlyFunction& operator=(MoveOnlyFunction&& other) noexcept
    {
        if (this != &other) {
            reset();
            takeFrom(other);
        }
        return *this;
    }

    MoveOnlyFunction& operator=(std::nullptr_t /*null*/) noexcept
    {
        reset();
        return *this;
    }

    ~MoveOnlyFunction()
    {
        reset();
    }

    /** @brief Report whether the function holds a callable. */
    [[nodiscard]] explicit operator bool() const noexcept
    {
        return m_table != nullptr;
    }

    /**
     * @brief Invoke the stored callable.
     *
     * Invoking an empty function is a contract violation. An exception thrown by the callable propagates to the caller.
     *
     * @param args The arguments forwarded to the callable.
     * @return The result of the callable.
     */
    R operator()(Args... args)
    {
        assertThat(m_table != nullptr, "invoked an empty MoveOnlyFunction");
        return m_table->invoke(m_storage, std::forward<Args>(args)...);
    }

private:
    static constexpr std::size_t inlineSize = 3 * sizeof(void*);

    union Storage
    {
        void* heap;
        alignas(void*) std::byte bytes[inlineSize];
    };

    struct Table
    {
        R (*invoke)(Storage&, Args&&...);
        void (*relocate)(Storage& from, Storage& to) noexcept;
        void (*destroy)(Storage&) noexcept;
    };

    /** @brief The operations on a stored callable of type @p F. */
    template<typename F>
    struct Model
    {
        static constexpr bool isInline =
            sizeof(F) <= inlineSize && alignof(F) <= alignof(Storage) && std::is_nothrow_move_constructible_v<F>;

        static F& get(Storage& storage) noexcept
        {
            if constexpr (isInline) {
                // The buffer holds an F that was constructed in place; going through void* keeps -Wcast-align quiet.
                return *std::launder(static_cast<F*>(static_cast<void*>(storage.bytes)));
            } else {
                return *static_cast<F*>(storage.heap);
            }
        }

        template<typename G>
        static void create(Storage& storage, G&& source)
        {
            if constexpr (isInline) {
                ::new (static_cast<void*>(storage.bytes)) F(std::forward<G>(source));
            } else {
                storage.heap = std::make_unique<F>(std::forward<G>(source)).release();
            }
        }

        static R invoke(Storage& storage, Args&&... args)
        {
            if constexpr (std::is_void_v<R>) {
                std::invoke(get(storage), std::forward<Args>(args)...);
            } else {
                return std::invoke(get(storage), std::forward<Args>(args)...);
            }
        }

        static void relocate(Storage& from, Storage& to) noexcept
        {
            if constexpr (isInline) {
                F& source = get(from);
                ::new (static_cast<void*>(to.bytes)) F(std::move(source));
                std::destroy_at(&source);
            } else {
                to.heap = from.heap;
            }
        }

        static void destroy(Storage& storage) noexcept
        {
            if constexpr (isInline) {
                std::destroy_at(&get(storage));
            } else {
                const std::unique_ptr<F> owner{static_cast<F*>(storage.heap)};
            }
        }

        static constexpr Table table{&invoke, &relocate, &destroy};
    };

    void reset() noexcept
    {
        if (m_table != nullptr) {
            m_table->destroy(m_storage);
            m_table = nullptr;
        }
    }

    /** @brief Move the callable of @p other into this empty function and leave @p other empty. */
    void takeFrom(MoveOnlyFunction& other) noexcept
    {
        if (other.m_table != nullptr) {
            other.m_table->relocate(other.m_storage, m_storage);
            m_table = std::exchange(other.m_table, nullptr);
        }
    }

    Storage m_storage{};
    const Table* m_table{nullptr};
};

} // namespace as
