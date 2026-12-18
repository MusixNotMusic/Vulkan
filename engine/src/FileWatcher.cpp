#include "FileWatcher.h"

#include <system_error>

void FileWatcher::watch(const std::filesystem::path& path) {
    path_ = path;
    mtime_ = {};
    hasMtime_ = false;
    pending_ = false;
    syncToCurrentTime();
}

bool FileWatcher::poll() {
    if (path_.empty()) {
        return false;
    }

    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(path_, ec);
    if (ec) {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    if (!hasMtime_) {
        mtime_ = mtime;
        hasMtime_ = true;
        return false;
    }

    if (mtime != mtime_) {
        mtime_ = mtime;
        pending_ = true;
        pendingSince_ = now;
        return false;
    }

    if (pending_ && now - pendingSince_ >= std::chrono::milliseconds(300)) {
        pending_ = false;
        return true;
    }
    return false;
}

void FileWatcher::syncToCurrentTime() {
    pending_ = false;
    if (path_.empty()) {
        return;
    }
    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(path_, ec);
    if (!ec) {
        mtime_ = mtime;
        hasMtime_ = true;
    }
}
