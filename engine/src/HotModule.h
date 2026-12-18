#pragma once

#include "framework/AppApi.h"

#include <filesystem>
#include <string>

#include <windows.h>

// Loads a scene project DLL under a unique copy so the build system can
// overwrite the original while the process is running. Reloading loads the new
// DLL and initializes it *before* shutting down the old one, which keeps the
// previous module alive if the new build is broken.
class HotModule {
public:
    HotModule() = default;
    ~HotModule();

    HotModule(const HotModule&) = delete;
    HotModule& operator=(const HotModule&) = delete;
    HotModule(HotModule&& other) noexcept;
    HotModule& operator=(HotModule&& other) noexcept;

    bool load(const std::filesystem::path& sourceDll, const std::filesystem::path& hotDirectory,
              const fw::EngineApi& api, std::string& error);
    void unload();

    bool valid() const { return handle_ != nullptr && initialized_; }
    const std::string& appName() const { return appName_; }

    void frame(const fw::FrameInfo& info, fw::FrameOutput& output) const;

private:
    using GetInfoFn = const fw::AppInfo* (*)();
    using InitFn = bool (*)(const fw::EngineApi*, void**);
    using FrameFn = void (*)(void*, const fw::FrameInfo*, fw::FrameOutput*);
    using ShutdownFn = void (*)(void*);

    void reset();

    HMODULE handle_ = nullptr;
    void* state_ = nullptr;
    bool initialized_ = false;
    std::filesystem::path copyPath_;
    std::string appName_;
    InitFn init_ = nullptr;
    FrameFn frame_ = nullptr;
    ShutdownFn shutdown_ = nullptr;
};
