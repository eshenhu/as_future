// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/detail/signal_core.h"
#include "as/subscription.h"

#include <utility>

namespace as {

namespace detail {

SubscriberBase::~SubscriberBase()
{
    end();
}

void SubscriberBase::end() noexcept
{
    m_isActive.store(false, std::memory_order_release);
    if (const std::shared_ptr<SignalCore> core = m_core.lock()) {
        core->unbind(*this);
    }
}

void SignalCore::list(const std::shared_ptr<SubscriberBase>& subscriber)
{
    subscriber->m_core = weak_from_this();
    subscriber->m_position = m_subscribers.insert(m_subscribers.end(), subscriber);
    subscriber->m_isListed = true;
}

void SignalCore::bind(const std::shared_ptr<SubscriberBase>& subscriber)
{
    pruneStopped();
    const std::scoped_lock lock(m_mutex);
    list(subscriber);
}

void SignalCore::bindOwned(const std::shared_ptr<SubscriberBase>& subscriber)
{
    pruneStopped();
    const std::scoped_lock lock(m_mutex);
    list(subscriber);
    m_owned.push_back(subscriber);
}

void SignalCore::pruneStopped() const
{
    std::vector<std::shared_ptr<SubscriberBase>> stopped;
    {
        const std::scoped_lock lock(m_mutex);
        for (auto it = m_owned.begin(); it != m_owned.end();) {
            if ((*it)->isObsolete()) {
                stopped.push_back(std::move(*it));
                it = m_owned.erase(it);
            } else {
                ++it;
            }
        }
    }
    // The destructors end the subscribers, which takes the mutex again: `stopped` is destroyed here, outside the lock.
}

std::vector<std::shared_ptr<SubscriberBase>> SignalCore::snapshot() const
{
    pruneStopped();
    std::vector<std::weak_ptr<SubscriberBase>> listed;
    {
        const std::scoped_lock lock(m_mutex);
        listed.assign(m_subscribers.begin(), m_subscribers.end());
    }
    // Locking happens outside the mutex: a lock() that takes the last reference destroys the subscriber, whose destructor
    // takes the mutex again.
    std::vector<std::shared_ptr<SubscriberBase>> live;
    live.reserve(listed.size());
    for (const auto& weak : listed) {
        if (auto subscriber = weak.lock()) {
            live.push_back(std::move(subscriber));
        }
    }
    return live;
}

void SignalCore::unbind(SubscriberBase& subscriber) noexcept
{
    const std::scoped_lock lock(m_mutex);
    if (subscriber.m_isListed) {
        m_subscribers.erase(subscriber.m_position);
        subscriber.m_isListed = false;
    }
}

} // namespace detail

Subscription::Subscription(std::shared_ptr<detail::SubscriberBase> subscriber) noexcept
    : m_subscriber(std::move(subscriber))
{}

Subscription::Subscription(Subscription&& other) noexcept
    : m_subscriber(std::move(other.m_subscriber))
{}

Subscription& Subscription::operator=(Subscription&& other) noexcept
{
    if (this != &other) {
        reset();
        m_subscriber = std::move(other.m_subscriber);
    }
    return *this;
}

Subscription::~Subscription()
{
    reset();
}

void Subscription::reset() noexcept
{
    // Take the reference out first, so that the subscriber is destroyed here (when no notification runs it), and never
    // while this object is half reset.
    const std::shared_ptr<detail::SubscriberBase> subscriber = std::move(m_subscriber);
    m_subscriber.reset();
    if (subscriber) {
        subscriber->end();
    }
}

} // namespace as
