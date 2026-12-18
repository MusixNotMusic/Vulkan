#pragma once

#include <chrono>
#include <filesystem>

// Polls a file's timestamp. A change only reports true after the timestamp has
// stopped moving for a short debounce window, so a linker writing the DLL is
// not mistaken for a finished build.
class FileWatcher {
public:
    void watch(const std::filesystem::path& path);
    bool poll();
    void syncToCurrentTime();

private:
    std::filesystem::path path_;
    std::filesystem::file_time_type mtime_ = {};
    bool hasMtime_ = false;
    bool pending_ = false;
    std::chrono::steady_clock::time_point pendingSince_ = {};
};
