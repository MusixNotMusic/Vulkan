#include "Log.h"

#include <chrono>
#include <cstdio>
#include <string>

#include <windows.h>

namespace {

const auto g_startTime = std::chrono::steady_clock::now();
HANDLE g_console = INVALID_HANDLE_VALUE;

const char* levelTag(logging::Level level) {
    switch (level) {
        case logging::Level::Warn:
            return "WARN";
        case logging::Level::Error:
            return "ERR ";
        case logging::Level::Info:
        default:
            return "INFO";
    }
}

WORD levelColor(logging::Level level) {
    switch (level) {
        case logging::Level::Warn:
            return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY;
        case logging::Level::Error:
            return FOREGROUND_RED | FOREGROUND_INTENSITY;
        case logging::Level::Info:
        default:
            return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY;
    }
}

}  // namespace

void logging::initialize() {
    g_console = GetStdHandle(STD_OUTPUT_HANDLE);
    if (g_console != INVALID_HANDLE_VALUE && g_console != nullptr) {
        SetConsoleTextAttribute(g_console, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY);
    }
}

void logging::write(Level level, std::string_view message) {
    const auto now = std::chrono::steady_clock::now();
    const double seconds = std::chrono::duration<double>(now - g_startTime).count();

    char line[4096];
    std::snprintf(line, sizeof(line), "[%8.3f] %s %.*s", seconds, levelTag(level),
                  static_cast<int>(message.size()), message.data());

    if (g_console != INVALID_HANDLE_VALUE && g_console != nullptr) {
        SetConsoleTextAttribute(g_console, levelColor(level));
    }

    std::fputs(line, stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);

    if (g_console != INVALID_HANDLE_VALUE && g_console != nullptr) {
        SetConsoleTextAttribute(g_console,
                                FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY);
    }

    OutputDebugStringA(line);
    OutputDebugStringA("\n");
}
