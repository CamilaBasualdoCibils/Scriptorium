#pragma once

#include <spdlog/spdlog.h>
#include <spdlog/sinks/stdout_color_sinks.h>

namespace Scriptorium {

// Isolated executors reserve stdout for their private result protocol.
inline void ConfigureRetrievalProcessLogging()
{
    auto logger = spdlog::stderr_color_mt("retrieval");
#ifdef SCRIPTORIUM_DEBUG_LOGGING
    logger->set_level(spdlog::level::trace);
#else
    logger->set_level(spdlog::level::info);
#endif
    logger->flush_on(logger->level());
    spdlog::set_default_logger(std::move(logger));
}

} // namespace Scriptorium
