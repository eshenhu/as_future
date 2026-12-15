// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/log/context.h"

#include <atomic>
#include <memory>

namespace as::testing {

/**
 * @brief The log context of the testing library.
 *
 * The tracers log their lifecycle under it. Its id is @c ASTL. Like every log context it starts at level Info, so a test
 * that wants to see the lifecycle messages sets it to Debug with @c logContext().setLevel(as::log::Level::Debug).
 *
 * @return The context.
 */
[[nodiscard]] log::Context& logContext() noexcept;

namespace detail {

struct TracerCounts
{
    std::atomic<int> copies{0};
    std::atomic<int> moves{0};
    std::atomic<int> alive{0};
};

} // namespace detail

/**
 * @brief A handle on the counts of all tracers that originate from one initially created tracer.
 *
 * Keep the handle of the original, then read the counts after the library moved or copied its tracers around. The handle
 * stays valid after every tracer was destroyed. It is copyable and cheap to copy.
 *
 * @par Thread-safety
 * The counts are atomic, so a handle can be read from any thread.
 *
 * @see MoveTracer, CopyTracer
 */
class TracerStats
{
public:
    /**
     * @brief The number of copy constructions and copy assignments.
     *
     * @return The count, always zero for MoveTracer.
     */
    [[nodiscard]] int copies() const noexcept
    {
        return m_counts->copies.load();
    }

    /**
     * @brief The number of move constructions and move assignments.
     *
     * @return The count.
     */
    [[nodiscard]] int moves() const noexcept
    {
        return m_counts->moves.load();
    }

    /**
     * @brief The number of tracers of this family that are not destroyed yet.
     *
     * A moved-from tracer counts as alive until it is destroyed.
     *
     * @return The count.
     */
    [[nodiscard]] int alive() const noexcept
    {
        return m_counts->alive.load();
    }

    /**
     * @brief Tell whether every tracer of this family was destroyed.
     *
     * Use it to check that the library released a capture.
     *
     * @return @c true when alive() is zero.
     */
    [[nodiscard]] bool allDestroyed() const noexcept
    {
        return alive() == 0;
    }

private:
    friend class TracerBase;

    explicit TracerStats(std::shared_ptr<detail::TracerCounts> counts) noexcept
        : m_counts{std::move(counts)}
    {}

    std::shared_ptr<detail::TracerCounts> m_counts;
};

/**
 * @brief The common part of MoveTracer and CopyTracer.
 *
 * Do not use it directly.
 */
class TracerBase
{
public:
    /**
     * @brief The handle on the counts shared by this tracer and all others that originate from the same original.
     *
     * @return The handle.
     */
    [[nodiscard]] TracerStats stats() const noexcept
    {
        return TracerStats{m_counts};
    }

    /**
     * @brief The sequence number of this object.
     *
     * Every constructed object gets a number that no other tracer has, copies and moved-to objects included.
     *
     * @return The number.
     */
    [[nodiscard]] unsigned long long sequence() const noexcept
    {
        return m_sequence;
    }

    /**
     * @brief The user value given to the original, carried by every copy and move.
     *
     * @return The value, zero when none was given.
     */
    [[nodiscard]] int value() const noexcept
    {
        return m_value;
    }

    TracerBase(const TracerBase&) = delete;
    TracerBase(TracerBase&&) = delete;
    TracerBase& operator=(const TracerBase&) = delete;
    TracerBase& operator=(TracerBase&&) = delete;

protected:
    enum class Kind : unsigned char
    {
        Move,
        Copy,
    };

    enum class Transfer : unsigned char
    {
        Copy,
        Move,
    };

    TracerBase(Kind kind, int value);
    TracerBase(Kind kind, const TracerBase& other, Transfer transfer) noexcept;
    ~TracerBase();

    void assign(const TracerBase& other, Transfer transfer) noexcept;

private:
    [[nodiscard]] const char* name() const noexcept;
    void adopt(const TracerBase& other) noexcept;

    Kind m_kind;
    std::shared_ptr<detail::TracerCounts> m_counts;
    unsigned long long m_sequence;
    int m_value;
};

/**
 * @brief A move-only value that counts how often it was moved.
 *
 * All objects that originate from one initially created MoveTracer share their counts: keep the original's stats() and read
 * them after the library moved its copies around. Construction, move and destruction are logged at Debug under
 * logContext(). A MoveTracer does not compile when copied, so a test can check that the library never copies a value.
 *
 * @par Thread-safety
 * The counts are atomic. A single tracer object is not thread-safe.
 *
 * @code{.cpp}
 * as::testing::MoveTracer tracer;
 * const auto stats = tracer.stats();
 * std::ignore = promise.future().then(context, [tracer = std::move(tracer)](int) {});
 *
 * promise.fulfill(1);
 * as::testing::processEvents();
 * EXPECT_EQ(stats.copies(), 0);
 * EXPECT_TRUE(stats.allDestroyed()); // the continuation and its capture were released
 * @endcode
 *
 * @see CopyTracer, TracerStats
 */
class MoveTracer : public TracerBase
{
public:
    /**
     * @brief Create an original tracer with new counts.
     *
     * @param value The optional user value, carried by every object that originates from this one.
     */
    explicit MoveTracer(int value = 0)
        : TracerBase{Kind::Move, value}
    {}

    MoveTracer(const MoveTracer&) = delete;
    MoveTracer& operator=(const MoveTracer&) = delete;

    /**
     * @brief Move-construct a tracer that shares the counts, and count the move.
     *
     * @param other The tracer to move from. It stays alive until it is destroyed.
     */
    MoveTracer(MoveTracer&& other) noexcept
        : TracerBase{Kind::Move, other, Transfer::Move}
    {}

    /**
     * @brief Move-assign, and count the move.
     *
     * This object leaves its old counts and joins the counts of @p other.
     *
     * @param other The tracer to move from.
     * @return This object.
     */
    MoveTracer& operator=(MoveTracer&& other) noexcept
    {
        assign(other, Transfer::Move);
        return *this;
    }

    ~MoveTracer() = default;
};

/**
 * @brief A copyable value that counts how often it was copied and moved.
 *
 * It behaves as MoveTracer does, and it also counts copies. All objects that originate from one initially created
 * CopyTracer share their counts. Construction, copy, move and destruction are logged at Debug under logContext().
 *
 * @par Thread-safety
 * The counts are atomic. A single tracer object is not thread-safe.
 *
 * @code{.cpp}
 * as::testing::CopyTracer tracer;
 * const auto stats = tracer.stats();
 * auto wrapper = context.bind([tracer] {});
 *
 * EXPECT_EQ(stats.copies(), 1);
 * @endcode
 *
 * @see MoveTracer, TracerStats
 */
class CopyTracer : public TracerBase
{
public:
    /**
     * @brief Create an original tracer with new counts.
     *
     * @param value The optional user value, carried by every object that originates from this one.
     */
    explicit CopyTracer(int value = 0)
        : TracerBase{Kind::Copy, value}
    {}

    /**
     * @brief Copy-construct a tracer that shares the counts, and count the copy.
     *
     * @param other The tracer to copy.
     */
    CopyTracer(const CopyTracer& other)
        : TracerBase{Kind::Copy, other, Transfer::Copy}
    {}

    /**
     * @brief Move-construct a tracer that shares the counts, and count the move.
     *
     * @param other The tracer to move from. It stays alive until it is destroyed.
     */
    CopyTracer(CopyTracer&& other) noexcept
        : TracerBase{Kind::Copy, other, Transfer::Move}
    {}

    /**
     * @brief Copy-assign, and count the copy.
     *
     * This object leaves its old counts and joins the counts of @p other.
     *
     * @param other The tracer to copy.
     * @return This object.
     */
    CopyTracer& operator=(const CopyTracer& other) // NOLINT(cert-oop54-cpp): the self-assignment check is in assign().
    {
        assign(other, Transfer::Copy);
        return *this;
    }

    /**
     * @brief Move-assign, and count the move.
     *
     * This object leaves its old counts and joins the counts of @p other.
     *
     * @param other The tracer to move from.
     * @return This object.
     */
    CopyTracer& operator=(CopyTracer&& other) noexcept
    {
        assign(other, Transfer::Move);
        return *this;
    }

    ~CopyTracer() = default;
};

} // namespace as::testing
