#pragma once

#include <functional>
#include <string_view>

namespace m2 {

enum class LogLevel {
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error,
};

using LogSink = std::function<void(LogLevel level, std::string_view subsystem, std::string_view message)>;

void SetLogLevel(LogLevel min_level) noexcept;
LogLevel GetLogLevel() noexcept;
void SetLogSink(LogSink sink);
void LogMessage(LogLevel level, std::string_view subsystem, std::string_view message);

}  // namespace m2
