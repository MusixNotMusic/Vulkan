#include "HotModule.h"

#include "Log.h"

#include <system_error>

namespace fs = std::filesystem;

namespace {

std::string lastErrorMessage(DWORD error) {
    char buffer[512] = {};
    const DWORD length = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0,
                                        buffer, static_cast<DWORD>(sizeof(buffer)), nullptr);
    if (length == 0) {
        return "Windows error " + std::to_string(error);
    }
    std::string message(buffer, length);
    while (!message.empty() && (message.back() == '\n' || message.back() == '\r')) {
        message.pop_back();
    }
    return message;
}

template <typename T>
T resolveSymbol(HMODULE module, const char* name, std::string& error) {
    auto* symbol = reinterpret_cast<T>(GetProcAddress(module, name));
    if (symbol == nullptr) {
        error = std::string("Missing export '") + name + "'.";
    }
    return symbol;
}

}  // namespace

HotModule::~HotModule() {
    unload();
}

HotModule::HotModule(HotModule&& other) noexcept {
    *this = std::move(other);
}

HotModule& HotModule::operator=(HotModule&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    unload();

    handle_ = other.handle_;
    state_ = other.state_;
    initialized_ = other.initialized_;
    copyPath_ = std::move(other.copyPath_);
    appName_ = std::move(other.appName_);
    init_ = other.init_;
    frame_ = other.frame_;
    shutdown_ = other.shutdown_;

    other.handle_ = nullptr;
    other.state_ = nullptr;
    other.initialized_ = false;
    other.copyPath_.clear();
    other.appName_.clear();
    other.init_ = nullptr;
    other.frame_ = nullptr;
    other.shutdown_ = nullptr;
    return *this;
}

bool HotModule::load(const fs::path& sourceDll, const fs::path& hotDirectory, const fw::EngineApi& api,
                     std::string& error) {
    unload();

    std::error_code ec;
    fs::create_directories(hotDirectory, ec);
    if (ec) {
        error = "Could not create hot-module directory: " + ec.message();
        return false;
    }

    static unsigned long long counter = 0;
    const fs::path copyPath = hotDirectory / ("Project_" + std::to_string(GetTickCount64()) + "_" +
                                              std::to_string(++counter) + ".dll");
    fs::copy_file(sourceDll, copyPath, fs::copy_options::none, ec);
    if (ec) {
        error = "Could not copy app DLL (is it still being linked?): " + ec.message();
        return false;
    }

    HMODULE module = LoadLibraryW(copyPath.c_str());
    if (module == nullptr) {
        error = "LoadLibrary failed: " + lastErrorMessage(GetLastError());
        fs::remove(copyPath, ec);
        return false;
    }

    GetInfoFn getInfo = resolveSymbol<GetInfoFn>(module, "fwAppInfo", error);
    InitFn init = resolveSymbol<InitFn>(module, "fwAppInit", error);
    FrameFn frameFn = resolveSymbol<FrameFn>(module, "fwAppFrame", error);
    ShutdownFn shutdownFn = resolveSymbol<ShutdownFn>(module, "fwAppShutdown", error);
    if (getInfo == nullptr || init == nullptr || frameFn == nullptr || shutdownFn == nullptr) {
        FreeLibrary(module);
        fs::remove(copyPath, ec);
        return false;
    }

    const fw::AppInfo* info = getInfo();
    if (info == nullptr) {
        error = "fwAppInfo() returned null.";
        FreeLibrary(module);
        fs::remove(copyPath, ec);
        return false;
    }
    if (info->abiVersion != FW_APP_ABI_VERSION) {
        error = "App ABI mismatch (engine " + std::to_string(FW_APP_ABI_VERSION) + ", app " +
                std::to_string(info->abiVersion) + ").";
        FreeLibrary(module);
        fs::remove(copyPath, ec);
        return false;
    }

    void* state = nullptr;
    if (!init(&api, &state)) {
        error = "fwAppInit() returned false.";
        FreeLibrary(module);
        fs::remove(copyPath, ec);
        return false;
    }

    handle_ = module;
    state_ = state;
    initialized_ = true;
    copyPath_ = copyPath;
    appName_ = info->name != nullptr ? info->name : "Unnamed App";
    init_ = init;
    frame_ = frameFn;
    shutdown_ = shutdownFn;
    return true;
}

void HotModule::unload() {
    if (handle_ != nullptr) {
        if (initialized_ && shutdown_ != nullptr) {
            shutdown_(state_);
        }
        FreeLibrary(handle_);
    }

    if (!copyPath_.empty()) {
        std::error_code ec;
        fs::remove(copyPath_, ec);
    }
    reset();
}

void HotModule::reset() {
    handle_ = nullptr;
    state_ = nullptr;
    initialized_ = false;
    copyPath_.clear();
    appName_.clear();
    init_ = nullptr;
    frame_ = nullptr;
    shutdown_ = nullptr;
}

void HotModule::frame(const fw::FrameInfo& info, fw::FrameOutput& output) const {
    if (frame_ != nullptr) {
        frame_(state_, &info, &output);
    }
}
