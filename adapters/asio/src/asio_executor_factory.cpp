// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/adapters/asio_executor.h"
#include "as/executor_factory.h"

#include <memory>

namespace as {

std::unique_ptr<ExecutorFactory> createDefaultExecutorFactory()
{
    return std::make_unique<AsioExecutorFactory>();
}

} // namespace as
