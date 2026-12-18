#pragma once

#include <cstdarg>
#include <cstdio>
#include <string_view>

namespace logging {

enum class Level {
    Info,
    Warn,
    Error,
};

void initialize();
void write(Level level, std::string_view message);

template <typename... Args>
inline void info(const char* format, Args... args) {
    char buffer[2048];
    std::snprintf(buffer, sizeof(buffer), format, args...);
    write(Level::Info, buffer);
}

template <typename... Args>
inline void warn(const char* format, Args... args) {
    char buffer[2048];
    std::snprintf(buffer, sizeof(buffer), format, args...);
    write(Level::Warn, buffer);
}

template <typename... Args>
inline void error(const char* format, Args... args) {
    char buffer[2048];
    std::snprintf(buffer, sizeof(buffer), format, args...);
    write(Level::Error, buffer);
}

}  // namespace logging
