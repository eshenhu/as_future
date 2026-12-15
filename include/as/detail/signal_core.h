// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include <atomic>
#include <list>
#include <memory>
#include <mutex>
#include <vector>

namespace as::detail {

class SignalCore;

/**
 * @brief The type-erased part of a subscriber, shared by every Signal and Subscription.
 *
 * A subscriber is owned by the Subscription (strongly) and listed by the signal (weakly). Ending it marks it inactive,
 * so that a notification which already took its snapshot does not start it again, and removes it from the list.
 *
 * This is not part of the public API.
 */
class SubscriberBase
{
public:
    SubscriberBase(const SubscriberBase&) = delete;
    SubscriberBase& operator=(const SubscriberBase&) = delete;
    SubscriberBase(SubscriberBase&&) = delete;
    SubscriberBase& operator=(SubscriberBase&&) = delete;

    /** @brief Whether the subscription still wants notifications. */
    [[nodiscard]] bool isActive() const noexcept
    {
        return m_isActive.load(std::memory_order_acquire);
    }

    /** @brief Whether invoking this subscriber only posts to a context, and runs no user code. */
    [[nodiscard]] virtual bool isDeferred() const noexcept
    {
        return false;
    }

    /**
     * @brief Whether the signal may drop its entry: the context of a contextual subscriber stopped (AS-SG-010), or a
     *        next() subscriber has delivered. Never for a synchronous subscriber, which its Subscription owns.
     */
    [[nodiscard]] virtual bool isObsolete() const noexcept
    {
        return false;
    }

    /** @brief End the subscription: no later notification starts this subscriber, and the signal forgets it. */
    void end() noexcept;

protected:
    SubscriberBase() = default;
    virtual ~SubscriberBase();

private:
    friend class SignalCore;

    std::atomic<bool> m_isActive{true};
    // Guarded by the mutex of the core that holds the list.
    std::weak_ptr<SignalCore> m_core;
    std::list<std::weak_ptr<SubscriberBase>>::iterator m_position;
    bool m_isListed = false;
};

/**
 * @brief The ordered list of subscribers of one signal, with its mutex.
 *
 * The mutex is never held while a subscriber runs or is destroyed. A signal owns its core through a shared pointer, so
 * a subscriber that outlives the signal finds an expired core and does nothing.
 *
 * This is not part of the public API.
 */
class SignalCore : public std::enable_shared_from_this<SignalCore>
{
public:
    /** @brief Append @p subscriber to the list. It stays listed until it ends or is destroyed. */
    void bind(const std::shared_ptr<SubscriberBase>& subscriber);

    /**
     * @brief Append @p subscriber to the list and let the signal own it, as contextual and next() subscribers have no Subscription.
     *
     * The signal drops it at the next bind() or snapshot() once it is obsolete (AS-SG-010), or when it is destroyed.
     */
    void bindOwned(const std::shared_ptr<SubscriberBase>& subscriber);

    /** @brief The live subscribers in subscription order, as strong references. */
    [[nodiscard]] std::vector<std::shared_ptr<SubscriberBase>> snapshot() const;

private:
    friend class SubscriberBase;

    void unbind(SubscriberBase& subscriber) noexcept;

    /** @brief Drop the owned subscribers that are obsolete. They are destroyed after the mutex is released. */
    void pruneStopped() const;

    /** @brief Append @p subscriber to the list. The caller holds the mutex. */
    void list(const std::shared_ptr<SubscriberBase>& subscriber);

    mutable std::mutex m_mutex;
    std::list<std::weak_ptr<SubscriberBase>> m_subscribers;
    mutable std::vector<std::shared_ptr<SubscriberBase>> m_owned;
};

} // namespace as::detail
