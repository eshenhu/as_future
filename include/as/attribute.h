// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/context.h"
#include "as/detail/context_bind.h"
#include "as/signal.h"
#include "as/subscription.h"

#include <concepts>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>

namespace as {

/**
 * @brief A value together with a signal that is notified when the value changes.
 *
 * An attribute holds a `T` and the public signal #changed. set() stores a new value and notifies #changed only when the
 * value differs. subscribe() calls the subscriber with the current value first, and then with every change, without
 * losing a change that races the subscription. `changed.subscribe(...)` does not replay.
 *
 * The value and the subscriber list are updated under one lock, so a subscriber sees the value at the time of subscribing
 * and then every later change, none lost and none twice. The lock is never held while a subscriber runs or is destroyed.
 * The lock order is the attribute mutex, then the mutex of the signal.
 *
 * @par Thread-safety
 * value(), set() and subscribe() may be called from any thread, also concurrently. Contextual subscribers receive the
 * changes in order. A synchronous subscriber may see a change out of order when several threads call set() at once, or
 * when set() races its subscribe(): a change may reach it before an older one, including before the replay.
 *
 * @code{.cpp}
 * as::Attribute<int> volume{5};
 * as::Subscription subscription = volume.subscribe([](int v) { show(v); }); // show(5) runs here
 * volume.set(6);                                                             // show(6) runs here
 * volume.set(6);                                                             // nothing: not a change
 * @endcode
 *
 * @tparam T The value type. It must be copy-constructible and equality-comparable.
 * @see Signal, Subscription
 */
template<typename T>
    requires std::copy_constructible<T> && std::equality_comparable<T>
class Attribute
{
public:
    /** @brief Create an attribute with a default-initialized value. Only for default-initializable `T`. */
    Attribute()
        requires std::default_initializable<T>
        : m_value(std::in_place)
    {}

    /** @brief Create an attribute with the initial value @p initial. */
    explicit Attribute(T initial)
        : m_value(std::in_place, std::move(initial))
    {}

    Attribute(const Attribute&) = delete;
    Attribute& operator=(const Attribute&) = delete;
    Attribute(Attribute&&) = delete;
    Attribute& operator=(Attribute&&) = delete;

    ~Attribute() = default;

    /** @brief Notified with the new value after each change. Subscribing here does not replay the current value. */
    Signal<T> changed;

    /** @brief Get a copy of the current value. */
    [[nodiscard]] T value() const
    {
        const std::scoped_lock lock(m_mutex);
        return *m_value;
    }

    /**
     * @brief Store @p newValue and notify #changed, unless it equals the current value.
     *
     * Synchronous subscribers run on the calling thread, after the lock is released.
     *
     * @param newValue The new value.
     */
    void set(const T& newValue)
    {
        typename Signal<T>::Snapshot pending;
        {
            const std::scoped_lock lock(m_mutex);
            if (*m_value == newValue) {
                return;
            }
            m_value.emplace(newValue);
            pending = changed.notifyDeferred(newValue);
        }
        Signal<T>::finishNotify(pending, newValue);
    }

    /**
     * @brief Subscribe a synchronous subscriber: call @p f inline with the current value, then on every change.
     *
     * @param f The subscriber. It must be invocable with `const T&`.
     * @return The token that keeps the subscription alive.
     */
    template<typename Func>
        requires std::invocable<std::decay_t<Func>&, const T&>
    [[nodiscard]] Subscription subscribe(Func&& f) const
    {
        // The callable is shared between the subscriber and the replay below.
        auto shared = std::make_shared<std::decay_t<Func>>(std::forward<Func>(f));
        std::optional<T> current;
        Subscription subscription;
        {
            const std::scoped_lock lock(m_mutex);
            current = m_value;
            subscription = changed.subscribe([shared](const T& value) { (*shared)(value); });
        }
        (*shared)(*current);
        return subscription;
    }

    /**
     * @brief Subscribe a contextual subscriber: post the current value to @p context first, then every change in order.
     *
     * @param context The context that runs @p f.
     * @param f The subscriber. It must be invocable with `const T&` and with an lvalue `T`.
     */
    template<typename Func>
        requires detail::BindInvocable<std::decay_t<Func>, const T&>
    void subscribe(const Context& context, Func&& f) const
    {
        auto wrapper = context.bindDeferred(std::forward<Func>(f));
        const std::scoped_lock lock(m_mutex);
        wrapper(*m_value);
        changed.subscribeBound(std::move(wrapper));
    }

private:
    mutable std::mutex m_mutex;
    std::optional<T> m_value;
};

} // namespace as
