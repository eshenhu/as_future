// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/log/log.h"

#include "as/log/backend.h"

#include <memory>
#include <mutex>
#include <source_location>
#include <string_view>
#include <utility>

namespace as::log {

namespace {

// NOLINTNEXTLINE(bugprone-throwing-static-initialization): constinit makes this a constant initialization, which cannot throw.
AS_LOG_DEFINE_CONTEXT(defaultLogContext, "DFLT", "default");
// NOLINTNEXTLINE(bugprone-throwing-static-initialization): constinit makes this a constant initialization, which cannot throw.
AS_LOG_DEFINE_CONTEXT(libraryLogContext, "ASFT", "as_future library");

// The sink is a mutex-guarded shared_ptr (libc++ lacks std::atomic<std::shared_ptr>). A logging thread copies the
// pointer under the lock and writes outside it, so a sink that is replaced while a message is being written stays
// alive until that write is done, and no sink code ever runs while the lock is held.
class SinkHolder
{
public:
    [[nodiscard]] std::shared_ptr<Sink> get()
    {
        const std::scoped_lock lock{m_mutex};
        if (!m_sink) {
            m_sink = createDefaultSink();
        }
        return m_sink;
    }

    void set(std::shared_ptr<Sink> sink)
    {
        {
            const std::scoped_lock lock{m_mutex};
            m_sink.swap(sink);
        }
        // `sink` now holds the previous sink and is released here, outside the lock.
    }

private:
    std::mutex m_mutex;
    std::shared_ptr<Sink> m_sink;
};

SinkHolder& sinkHolder()
{
    static SinkHolder holder;
    return holder;
}

} // namespace

void setSink(std::shared_ptr<Sink> sink)
{
    sinkHolder().set(std::move(sink));
}

void flush()
{
    sinkHolder().get()->flush();
}

Context& defaultContext() noexcept
{
    return defaultLogContext;
}

Context& libraryContext() noexcept
{
    return libraryLogContext;
}

namespace detail {

void deliver(const Context& context, Level level, const std::source_location& location, std::string_view message)
{
    sinkHolder().get()->write(context, level, location, message);
}

} // namespace detail

} // namespace as::log
