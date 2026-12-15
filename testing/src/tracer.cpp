// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/testing/tracer.h"

#include "as/log/log.h"

#include <atomic>
#include <memory>
#include <utility>

namespace as::testing {

namespace {

// NOLINTNEXTLINE(bugprone-throwing-static-initialization): constinit makes this a constant initialization, which cannot throw.
AS_LOG_DEFINE_CONTEXT(testingLogContext, "ASTL", "as_future testing library");

std::atomic<unsigned long long> sequenceCounter{1};

} // namespace

log::Context& logContext() noexcept
{
    return testingLogContext;
}

TracerBase::TracerBase(Kind kind, int value)
    : m_kind{kind}
    , m_counts{std::make_shared<detail::TracerCounts>()}
    , m_sequence{sequenceCounter.fetch_add(1)}
    , m_value{value}
{
    m_counts->alive.fetch_add(1);
    log::debug(testingLogContext, "{} #{} constructed (value {})", name(), m_sequence, m_value);
}

// NOLINTNEXTLINE(bugprone-exception-escape): only a logging failure can throw here, and the format strings are literals.
TracerBase::TracerBase(Kind kind, const TracerBase& other, Transfer transfer) noexcept
    : m_kind{kind}
    , m_counts{other.m_counts}
    , m_sequence{sequenceCounter.fetch_add(1)}
    , m_value{other.m_value}
{
    m_counts->alive.fetch_add(1);
    const bool isCopy = transfer == Transfer::Copy;
    (isCopy ? m_counts->copies : m_counts->moves).fetch_add(1);
    log::debug(testingLogContext, "{} #{} {} #{}", name(), m_sequence, isCopy ? "copied from" : "moved from", other.m_sequence);
}

// NOLINTNEXTLINE(bugprone-exception-escape): only a logging failure can throw here, and the format string is a literal.
TracerBase::~TracerBase()
{
    m_counts->alive.fetch_sub(1);
    log::debug(testingLogContext, "{} #{} destroyed", name(), m_sequence);
}

const char* TracerBase::name() const noexcept
{
    return m_kind == Kind::Copy ? "CopyTracer" : "MoveTracer";
}

void TracerBase::adopt(const TracerBase& other) noexcept
{
    m_counts->alive.fetch_sub(1);
    m_counts = other.m_counts;
    m_counts->alive.fetch_add(1);
    m_value = other.m_value;
}

// NOLINTNEXTLINE(bugprone-exception-escape): only a logging failure can throw here, and the format string is a literal.
void TracerBase::assign(const TracerBase& other, Transfer transfer) noexcept
{
    if (this == &other) {
        return;
    }
    adopt(other);
    const bool isCopy = transfer == Transfer::Copy;
    (isCopy ? m_counts->copies : m_counts->moves).fetch_add(1);
    log::debug(testingLogContext, "{} #{} {} #{}", name(), m_sequence, isCopy ? "copy-assigned from" : "move-assigned from",
               other.m_sequence);
}

} // namespace as::testing
