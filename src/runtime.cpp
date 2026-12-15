// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/runtime.h"

#include "as/assert.h"
#include "as/detail/live_threads.h"
#include "as/executor.h"
#include "as/executor_factory.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <tuple>
#include <utility>

namespace as {

namespace {

/// Identifies a generation. Never reused, so an executor cached in one generation is never mistaken for one of a
/// later generation.
using GenerationId = std::uint64_t;

constexpr GenerationId noGeneration = 0;

/// The process-wide state of the runtime. libc++ has no std::atomic<std::shared_ptr>, so the factory is guarded by a
/// mutex; the id of the current generation is also atomic, so that thisThread() can check its cache without locking.
class RuntimeState
{
public:
    /// The factory and the id of the current generation.
    struct Generation
    {
        std::shared_ptr<ExecutorFactory> factory;
        GenerationId id = noGeneration;
    };

    // NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
    void initialize(std::unique_ptr<ExecutorFactory> factory) noexcept
    {
        assertThat(factory != nullptr, "Runtime::initialize() called with a null factory");
        const std::scoped_lock lock{m_mutex};
        assertThat(m_currentId.load() == noGeneration || !m_implicit,
                   "Runtime::initialize() called while the generation that Executor::thisThread() started implicitly with the "
                   "default factory is active; call initialize() before the first thisThread(), or terminate() first");
        assertThat(m_currentId.load() == noGeneration, "Runtime::initialize() called while a generation is active; call terminate() first");
        start(std::move(factory), false);
    }

    /// Binds @p executor as the main executor of generation @p id unless one is bound already. Returns the main
    /// executor of that generation, or null if the generation has ended.
    [[nodiscard]] std::shared_ptr<Executor> bindMain(GenerationId id, const std::shared_ptr<Executor>& executor) noexcept
    {
        const std::scoped_lock lock{m_mutex};
        if (m_currentId.load() != id) {
            return nullptr;
        }
        if (m_main == nullptr) {
            m_main = executor;
        }
        return m_main;
    }

    /// Returns the main executor of generation @p id, or null if none is bound or the generation has ended.
    [[nodiscard]] std::shared_ptr<Executor> mainOf(GenerationId id) noexcept
    {
        const std::scoped_lock lock{m_mutex};
        return m_currentId.load() == id ? m_main : nullptr;
    }

    void terminate() noexcept
    {
        std::shared_ptr<ExecutorFactory> endedFactory;
        std::shared_ptr<Executor> endedMain;
        {
            const std::scoped_lock lock{m_mutex};
            m_currentId.store(noGeneration);
            m_implicit = false;
            endedFactory = std::exchange(m_factory, nullptr);
            endedMain = std::exchange(m_main, nullptr);
        }
        // The main executor and the factory are destroyed after unlocking, because its destructor may log.
    }

    [[nodiscard]] GenerationId currentId() const noexcept
    {
        return m_currentId.load();
    }

    /// Returns the current generation, after starting one with the default factory if none is active.
    // NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
    [[nodiscard]] Generation currentOrDefault() noexcept
    {
        const std::scoped_lock lock{m_mutex};
        if (m_currentId.load() == noGeneration) {
            std::unique_ptr<ExecutorFactory> factory = createDefaultExecutorFactory();
            assertThat(factory != nullptr, "createDefaultExecutorFactory() returned a null factory");
            start(std::move(factory), true);
        }
        return {.factory = m_factory, .id = m_currentId.load()};
    }

private:
    void start(std::unique_ptr<ExecutorFactory> factory, bool implicit) noexcept
    {
        m_factory = std::move(factory);
        m_implicit = implicit;
        m_main = nullptr;
        m_currentId.store(++m_lastId);
    }

    std::mutex m_mutex;
    std::shared_ptr<ExecutorFactory> m_factory;
    std::shared_ptr<Executor> m_main;
    bool m_implicit = false;
    GenerationId m_lastId = noGeneration;
    std::atomic<GenerationId> m_currentId{noGeneration};
};

RuntimeState& runtimeState() noexcept
{
    static RuntimeState state;
    return state;
}

/// The executor that the calling thread got, and the generation that created it.
struct ThreadExecutor
{
    std::shared_ptr<Executor> executor;
    GenerationId generation = noGeneration;
};

ThreadExecutor& threadExecutor() noexcept
{
    thread_local ThreadExecutor cached;
    return cached;
}

/// The main executor that the calling thread got, and the generation it belongs to.
ThreadExecutor& threadMainExecutor() noexcept
{
    thread_local ThreadExecutor cached;
    return cached;
}

/// The number of Thread objects that exist (constructed and not yet destroyed).
std::atomic<int>& liveThreads() noexcept
{
    static std::atomic<int> count{0};
    return count;
}

} // namespace

namespace detail {

void threadConstructed() noexcept
{
    liveThreads().fetch_add(1);
}

void threadDestroyed() noexcept
{
    liveThreads().fetch_sub(1);
}

} // namespace detail

std::unique_ptr<Timer> Timer::construct(Timer::Interval interval, Timer::Task task)
{
    return Executor::thisThread()->makeTimer(interval, std::move(task));
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
const std::shared_ptr<Executor>& Executor::thisThread() noexcept
{
    ThreadExecutor& cached = threadExecutor();
    if (cached.executor != nullptr && cached.generation == runtimeState().currentId()) {
        return cached.executor;
    }
    // The factory runs without the runtime lock: it may take its time, and it may log. The shared_ptr keeps it alive
    // if another thread ends the generation meanwhile.
    const RuntimeState::Generation generation = runtimeState().currentOrDefault();
    std::shared_ptr<Executor> executor = generation.factory->makeExecutor();
    assertThat(executor != nullptr, "ExecutorFactory::makeExecutor() returned a null executor");
    cached = {.executor = std::move(executor), .generation = generation.id};
    return cached.executor;
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
const std::shared_ptr<Executor>& Executor::mainThread() noexcept
{
    ThreadExecutor& cached = threadMainExecutor();
    while (cached.executor == nullptr || cached.generation != runtimeState().currentId()) {
        const GenerationId id = runtimeState().currentOrDefault().id;
        std::shared_ptr<Executor> main = runtimeState().mainOf(id);
        if (main == nullptr) {
            // This thread may be the first caller. thisThread() creates its executor without the runtime lock, so it
            // may start a generation of its own if this one ended meanwhile; bindMain() then refuses, and we retry.
            const std::shared_ptr<Executor>& own = thisThread();
            main = runtimeState().bindMain(threadExecutor().generation, own);
            if (main != nullptr) {
                cached = {.executor = std::move(main), .generation = threadExecutor().generation};
            }
            continue;
        }
        cached = {.executor = std::move(main), .generation = id};
    }
    return cached.executor;
}

void Runtime::initialize(std::unique_ptr<ExecutorFactory> factory) noexcept
{
    runtimeState().initialize(std::move(factory));
    std::ignore = Executor::mainThread();
}

// NOLINTNEXTLINE(bugprone-exception-escape): only allocation or an OS failure can throw here, and that terminates by design.
void Runtime::terminate() noexcept
{
    assertThat(liveThreads().load() == 0, "Runtime::terminate() called while a Thread exists; join and destroy every Thread first");
    runtimeState().terminate();
    ThreadExecutor& cached = threadExecutor();
    if (cached.executor != nullptr && !cached.executor->isThisThread()) {
        cached = {};
    }
    ThreadExecutor& cachedMain = threadMainExecutor();
    if (cachedMain.executor != nullptr && !cachedMain.executor->isThisThread()) {
        cachedMain = {};
    }
}

} // namespace as
