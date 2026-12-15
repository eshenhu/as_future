// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/detail/signal_core.h"

#include <memory>

namespace as {

template<typename... Args>
class Signal;

/**
 * @brief The RAII token of a synchronous subscription to a Signal.
 *
 * Destroying the token or calling reset() ends the subscription, and the subscriber is never invoked again. It and its
 * captures are destroyed. A token that is ignored ends the subscription at once, which is why Signal::subscribe() is
 * `[[nodiscard]]`.
 *
 * Ending a subscription never waits. If a notification on another thread is running the subscriber, that call completes
 * and the subscriber is destroyed when the notification is done with it, on that thread. A subscriber may end its own
 * subscription.
 *
 * @par Thread-safety
 * reset() and the destructor may run on any thread. Two threads must not call member functions of the same
 * `Subscription` object at the same time.
 *
 * @code{.cpp}
 * as::Signal<int> changed;
 * as::Subscription subscription = changed.subscribe([](int value) { use(value); });
 * changed.notify(1);   // the subscriber runs here
 * subscription.reset();
 * changed.notify(2);   // nothing runs
 * @endcode
 *
 * @see Signal
 */
class Subscription final
{
public:
    /** @brief Create an empty subscription, which holds nothing. */
    Subscription() noexcept = default;

    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;

    /** @brief Take over the subscription of @p other, which is empty afterwards. */
    Subscription(Subscription&& other) noexcept;

    /** @brief End the current subscription, then take over the one of @p other, which is empty afterwards. */
    Subscription& operator=(Subscription&& other) noexcept;

    /** @brief End the subscription. */
    ~Subscription();

    /** @brief Whether this object holds a subscription: false when empty, moved from or reset. */
    [[nodiscard]] explicit operator bool() const noexcept
    {
        return m_subscriber != nullptr;
    }

    /**
     * @brief End the subscription.
     *
     * The subscriber is not started by any notification that starts later. Calling this on an empty subscription is a
     * no-op.
     */
    void reset() noexcept;

private:
    template<typename... Args>
    friend class Signal;

    explicit Subscription(std::shared_ptr<detail::SubscriberBase> subscriber) noexcept;

    std::shared_ptr<detail::SubscriberBase> m_subscriber;
};

} // namespace as
