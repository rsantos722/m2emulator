#include "m2/common/log.h"

#include <cstdio>
#include <mutex>

namespace m2 {

namespace {

std::mutex g_log_mutex;
LogLevel g_min_level = LogLevel::Info;
LogSink g_sink;

const char* LevelTag(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO";
        case LogLevel::Warn:  return "WARN";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO";
}

}  // namespace

void SetLogLevel(LogLevel min_level) noexcept {
    std::scoped_lock lock(g_log_mutex);
    g_min_level = min_level;
}

LogLevel GetLogLevel() noexcept {
    std::scoped_lock lock(g_log_mutex);
    return g_min_level;
}

void SetLogSink(LogSink sink) {
    std::scoped_lock lock(g_log_mutex);
    g_sink = std::move(sink);
}

void LogMessage(LogLevel level, std::string_view subsystem, std::string_view message) {
    std::scoped_lock lock(g_log_mutex);
    if (static_cast<int>(level) < static_cast<int>(g_min_level)) {
        return;
    }
    if (g_sink) {
        g_sink(level, subsystem, message);
        return;
    }
    std::fprintf(stderr, "[%s][%.*s] %.*s\n",
                 LevelTag(level),
                 static_cast<int>(subsystem.size()), subsystem.data(),
                 static_cast<int>(message.size()), message.data());
}

}  // namespace m2
