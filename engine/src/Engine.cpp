#include "Engine.h"

#include "Log.h"
#include "ProjectRegistry.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <objbase.h>
#include <system_error>

namespace fs = std::filesystem;

namespace {

fs::path getExecutableDirectory() {
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0 || length == MAX_PATH) {
        return fs::current_path();
    }
    return fs::path(buffer).parent_path();
}

const fw::SceneProjectInfo* findSceneProject(const std::string& id) {
    for (const auto& project : fw::kSceneProjects) {
        if (id == project.id) {
            return &project;
        }
    }
    return nullptr;
}

std::string availableSceneProjects() {
    std::string result;
    for (const auto& project : fw::kSceneProjects) {
        if (!result.empty()) {
            result += ", ";
        }
        result += project.id;
    }
    return result;
}

}  // namespace

bool Engine::init(const EngineOptions& options) {
    options_ = options;
    executableDirectory_ = getExecutableDirectory();

    std::error_code ec;
    if (!options_.shaderDirectory.empty()) {
        shaderDirectory_ = fs::absolute(options_.shaderDirectory);
    } else {
#if defined(FW_SHADER_SOURCE_DIR)
        const fs::path compiledShaderDirectory = FW_SHADER_SOURCE_DIR;
        if (fs::is_directory(compiledShaderDirectory, ec)) {
            shaderDirectory_ = compiledShaderDirectory;
        }
#endif
        if (shaderDirectory_.empty()) {
            shaderDirectory_ = executableDirectory_ / "shaders";
        }
    }

    if (!options_.appModule.empty()) {
        appModulePath_ = fs::absolute(options_.appModule);
        projectDisplayName_ = "Custom DLL";
    } else if (options_.builtinApp != nullptr) {
        projectDisplayName_ = "Standalone / built-in";
    } else {
        const std::string requestedProject =
            options_.projectId.empty() ? fw::kDefaultSceneProject : options_.projectId;
        const fw::SceneProjectInfo* project = findSceneProject(requestedProject);
        if (project == nullptr) {
            logging::error("Unknown scene project '%s'. Available: %s", requestedProject.c_str(),
                           availableSceneProjects().c_str());
            return false;
        }
        projectDisplayName_ = project->name;
        appModulePath_ = executableDirectory_ / project->dllName;
    }

    if (!options_.assetDirectory.empty()) {
        assetDirectory_ = fs::absolute(options_.assetDirectory);
    } else {
#if defined(FW_ASSET_SOURCE_DIR)
        const fs::path compiledAssetDirectory = FW_ASSET_SOURCE_DIR;
        if (fs::is_directory(compiledAssetDirectory, ec)) {
            assetDirectory_ = compiledAssetDirectory;
        }
#endif
        if (assetDirectory_.empty()) {
            assetDirectory_ = executableDirectory_ / "assets";
        }
    }

    hotModuleDirectory_ = executableDirectory_ / "hot_modules";
    assetDirectoryString_ = assetDirectory_.string();

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comInitialized_ = SUCCEEDED(comResult);
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) {
        logging::warn("COM initialization failed (0x%08lX); texture decoding may not work.",
                      static_cast<unsigned long>(comResult));
    }

    logging::info("=========================================================");
    logging::info(" Vulkan Hot-Reload Framework");
    logging::info(" Executable: %s", executableDirectory_.string().c_str());
    logging::info(" Shaders:    %s", shaderDirectory_.string().c_str());
    logging::info(" Assets:     %s", assetDirectory_.string().c_str());
    if (options_.builtinApp != nullptr) {
        logging::info(" Mode:       Standalone (built-in app)");
    } else {
        logging::info(" Project:    %s", projectDisplayName_.c_str());
        logging::info(" App module: %s", appModulePath_.string().c_str());
    }
    logging::info("=========================================================");

    cleanupHotModules();

    if (!window_.create("Vulkan Hot Framework", options_.width, options_.height)) {
        return false;
    }

    if (!shaderCompiler_.init(shaderDirectory_, executableDirectory_ / "shader_cache")) {
        return false;
    }
    shaderCompiler_.compileAll();
    if (!shaderCompiler_.hasRequiredShaders()) {
        logging::error("scene/sky/cloud/text shaders are required. Fix the shader errors and restart (or press F5 after fixing).");
        return false;
    }

    if (!context_.init(window_, options_.validation)) {
        return false;
    }

    if (!renderer_.init(context_, window_, shaderCompiler_, options_.vsync)) {
        return false;
    }

    engineApi_.abiVersion = FW_APP_ABI_VERSION;
    engineApi_.user = this;
    engineApi_.logMessage = &Engine::apiLog;
    engineApi_.setWindowTitle = &Engine::apiSetTitle;
    engineApi_.getGpuName = &Engine::apiGetGpuName;
    engineApi_.getAssetDirectory = &Engine::apiGetAssetDirectory;
    engineApi_.loadTexture = &Engine::apiLoadTexture;
    engineApi_.attachAuxTexture = &Engine::apiAttachAuxTexture;
    engineApi_.createDynamicTexture2D = &Engine::apiCreateDynamicTexture2D;
    engineApi_.updateDynamicTexture2D = &Engine::apiUpdateDynamicTexture2D;

    appTitle_ = projectDisplayName_;

    if (options_.builtinApp != nullptr) {
        if (!initBuiltinApp()) {
            return false;
        }
    } else {
        appWatcher_.watch(appModulePath_);
        if (fs::exists(appModulePath_, ec)) {
            loadAppModule(false);
        }
        if (!appModule_.valid()) {
            appReloadRetryAt_ = 0.0f;
            logging::warn("App module is not loaded yet; the engine will keep watching '%s'.",
                          appModulePath_.string().c_str());
        }
    }

    shaderError_ = shaderCompiler_.hasErrors();
    if (shaderError_) {
        logging::warn("Some shaders failed to compile; the last working pipeline will be used. %s",
                      shaderCompiler_.firstError().c_str());
    }

    if (options_.builtinApp != nullptr) {
        logging::info("Controls: Esc = quit | F5 = force shader recompile | built-in app: rebuild exe to update");
    } else {
        logging::info("Controls: Esc = quit | F5 = force shader recompile | F6 = force app module reload");
        logging::info("Hot reload: edit shaders, or run tools/dev.ps1 -Project %s to rebuild the scene DLL.",
                      options_.projectId.empty() ? fw::kDefaultSceneProject : options_.projectId.c_str());
    }
    updateTitle();
    fpsAccumulator_ = 0.0f;
    fpsFrameCount_ = 0;
    initialized_ = true;
    return true;
}

int Engine::run() {
    if (!initialized_) {
        return 1;
    }

    using Clock = std::chrono::steady_clock;
    Clock::time_point lastFrameTime = Clock::now();
    uint32_t frameCount = 0;

    while (true) {
        if (!window_.pumpEvents()) {
            break;
        }

        if (window_.minimized()) {
            Sleep(16);
            lastFrameTime = Clock::now();
            continue;
        }

        const Clock::time_point now = Clock::now();
        float deltaTime = std::chrono::duration<float>(now - lastFrameTime).count();
        lastFrameTime = now;
        deltaTime = std::clamp(deltaTime, 0.0f, 0.1f);
        totalTime_ += deltaTime;

        handleDevShortcuts();

        if (window_.consumeResize()) {
            if (!renderer_.recreateSwapchain()) {
                return 2;
            }
        }

        pollShaderChanges(deltaTime);
        pollAppChanges(deltaTime);

        fw::FrameInfo frameInfo = {};
        frameInfo.deltaTime = deltaTime;
        frameInfo.totalTime = totalTime_;
        frameInfo.width = static_cast<uint32_t>(std::max(window_.width(), 1));
        frameInfo.height = static_cast<uint32_t>(std::max(window_.height(), 1));
        frameInfo.input.mouseX = window_.mouseX();
        frameInfo.input.mouseY = window_.mouseY();
        frameInfo.input.scrollDelta = window_.scrollDelta();
        std::memcpy(frameInfo.input.keys, window_.keysDown().data(), window_.keysDown().size());
        std::memcpy(frameInfo.input.keyPressed, window_.keysPressed().data(), window_.keysPressed().size());
        std::memcpy(frameInfo.input.mouseButtons, window_.mouseButtons().data(), window_.mouseButtons().size());

        fw::FrameOutput frameOutput = {};
        frameOutput.clearColor[0] = 0.045f;
        frameOutput.clearColor[1] = 0.055f;
        frameOutput.clearColor[2] = 0.07f;
        frameOutput.clearColor[3] = 1.0f;
        if (builtinAppInitialized_ && options_.builtinApp != nullptr) {
            options_.builtinApp->frame(builtinAppState_, &frameInfo, &frameOutput);
        } else if (appModule_.valid()) {
            appModule_.frame(frameInfo, frameOutput);
        }

        if (!options_.screenshotPath.empty()) {
            const uint32_t captureFrame = options_.maxFrames > 0 ? options_.maxFrames - 1 : 60;
            if (frameCount == captureFrame) {
                renderer_.requestScreenshot(options_.screenshotPath);
            }
        }

        if (!renderer_.drawFrame(frameOutput)) {
            return 2;
        }

        window_.endFrame();

        ++frameCount;
        fpsAccumulator_ += deltaTime;
        ++fpsFrameCount_;
        if (fpsAccumulator_ >= 0.5f) {
            fps_ = static_cast<float>(fpsFrameCount_) / fpsAccumulator_;
            fpsAccumulator_ = 0.0f;
            fpsFrameCount_ = 0;
            updateTitle();
        }

        if (options_.maxFrames > 0 && frameCount >= options_.maxFrames) {
            logging::info("Reached --frames limit (%u); exiting.", options_.maxFrames);
            break;
        }
    }

    return 0;
}

void Engine::handleDevShortcuts() {
    const auto& pressed = window_.keysPressed();

    if (pressed[VK_ESCAPE] != 0) {
        PostMessageW(window_.handle(), WM_CLOSE, 0, 0);
    }

    if (pressed[VK_F5] != 0) {
        logging::info("F5: recompiling all shaders.");
        shaderCompiler_.recompileAll();
        shaderError_ = shaderCompiler_.hasErrors();
        if (shaderCompiler_.hasRequiredShaders()) {
            std::string error;
            if (!renderer_.reloadPipelines(error)) {
                logging::error("Pipeline rebuild failed: %s", error.c_str());
            }
        } else {
            logging::error("Cannot rebuild the pipelines until all required shaders compile.");
        }
        updateTitle();
    }

    if (pressed[VK_F6] != 0) {
        if (options_.builtinApp != nullptr) {
            logging::info("F6: this is a built-in standalone app; rebuild the executable to apply code changes.");
        } else {
            logging::info("F6: forcing app module reload.");
            loadAppModule(true);
            appWatcher_.syncToCurrentTime();
        }
    }
}

void Engine::pollShaderChanges(float deltaTime) {
    shaderPollTimer_ += deltaTime;
    if (shaderPollTimer_ < 0.4f) {
        return;
    }
    shaderPollTimer_ = 0.0f;

    const ShaderCompiler::PollResult result = shaderCompiler_.pollChanges();
    if (result.compiledRelevant) {
        std::string error;
        if (!renderer_.reloadPipelines(error)) {
            logging::error("[hot] Pipeline rebuild failed: %s", error.c_str());
        }
    }

    const bool nowHasErrors = shaderCompiler_.hasErrors();
    if (nowHasErrors != shaderError_) {
        shaderError_ = nowHasErrors;
        if (shaderError_) {
            logging::warn("Shader errors present; keeping the last working pipeline. %s",
                      shaderCompiler_.firstError().c_str());
        }
        updateTitle();
    }
}

void Engine::pollAppChanges(float deltaTime) {
    if (options_.builtinApp != nullptr) {
        return;
    }

    appPollTimer_ += deltaTime;
    if (appPollTimer_ >= 0.2f) {
        appPollTimer_ = 0.0f;
        if (appWatcher_.poll()) {
            logging::info("[hot] New app DLL build detected.");
            loadAppModule(true);
        }
    }

    if (!appModule_.valid() && appReloadRetryAt_ >= 0.0f && totalTime_ >= appReloadRetryAt_) {
        std::error_code ec;
        if (fs::exists(appModulePath_, ec)) {
            loadAppModule(false);
        } else {
            appReloadRetryAt_ = totalTime_ + 1.0f;
        }
    }
}

bool Engine::loadAppModule(bool isReload) {
    if (options_.builtinApp != nullptr) {
        return false;
    }

    const std::string previousTitle = appTitle_;
    appTitle_.clear();

    HotModule nextModule;
    std::string error;
    if (!nextModule.load(appModulePath_, hotModuleDirectory_, engineApi_, error)) {
        appTitle_ = previousTitle;
        if (isReload && appModule_.valid()) {
            logging::warn("[hot] App module reload failed: %s. Keeping the previous module running.", error.c_str());
        } else {
            logging::warn("[hot] App module %s failed: %s", isReload ? "reload" : "load", error.c_str());
        }
        appReloadRetryAt_ = totalTime_ + 1.0f;
        updateTitle();
        return false;
    }

    appModule_.unload();
    appModule_ = std::move(nextModule);
    appReloadRetryAt_ = -1.0f;

    if (isReload) {
        ++appReloadCount_;
        logging::info("[hot] App module reloaded (#%u): %s", appReloadCount_, appModule_.appName().c_str());
    } else {
        logging::info("[hot] App module loaded: %s", appModule_.appName().c_str());
    }
    updateTitle();
    return true;
}

bool Engine::reloadAppModule() {
    return loadAppModule(true);
}

bool Engine::initBuiltinApp() {
    const fw::AppEntryPoints* app = options_.builtinApp;
    if (app == nullptr || app->init == nullptr || app->frame == nullptr) {
        logging::error("Built-in app is missing its init/frame entry points.");
        return false;
    }

    const fw::AppInfo* info = app->getInfo != nullptr ? app->getInfo() : nullptr;
    if (info != nullptr && info->abiVersion != FW_APP_ABI_VERSION) {
        logging::error("Built-in app ABI mismatch (engine %u, app %u).", FW_APP_ABI_VERSION, info->abiVersion);
        return false;
    }

    appTitle_.clear();
    void* state = nullptr;
    if (!app->init(&engineApi_, &state)) {
        logging::error("Built-in app initialization failed.");
        return false;
    }

    builtinAppState_ = state;
    builtinAppInitialized_ = true;
    builtinAppName_ = (info != nullptr && info->name != nullptr) ? info->name : "Built-in App";
    if (appTitle_.empty()) {
        appTitle_ = builtinAppName_;
    }
    logging::info("[project] Built-in app loaded: %s", builtinAppName_.c_str());
    updateTitle();
    return true;
}

bool Engine::hasActiveApp() const {
    return builtinAppInitialized_ || appModule_.valid();
}

void Engine::updateTitle() {
    if (window_.handle() == nullptr) {
        return;
    }

    char title[512];
    const char* baseTitle = appTitle_.empty() ? "Vulkan Hot Framework" : appTitle_.c_str();
    std::snprintf(title, sizeof(title), "%s  |  %s  |  %.0f FPS  |  app reloads: %u%s", baseTitle,
                  context_.gpuName.empty() ? "Vulkan" : context_.gpuName.c_str(), fps_, appReloadCount_,
                  shaderError_ ? "  |  SHADER ERROR" : "");
    window_.setTitle(title);
}

void Engine::apiLog(void* user, fw::LogLevel level, const char* message) {
    (void)user;
    const char* text = message != nullptr ? message : "";
    switch (level) {
        case fw::LogLevel::Warn:
            logging::warn("[app] %s", text);
            break;
        case fw::LogLevel::Error:
            logging::error("[app] %s", text);
            break;
        case fw::LogLevel::Info:
        default:
            logging::info("[app] %s", text);
            break;
    }
}

void Engine::apiSetTitle(void* user, const char* title) {
    auto* engine = static_cast<Engine*>(user);
    if (engine == nullptr) {
        return;
    }
    engine->appTitle_ = title != nullptr ? title : "";
    engine->updateTitle();
}

const char* Engine::apiGetGpuName(void* user) {
    auto* engine = static_cast<Engine*>(user);
    return engine != nullptr ? engine->context_.gpuName.c_str() : "";
}

const char* Engine::apiGetAssetDirectory(void* user) {
    auto* engine = static_cast<Engine*>(user);
    return engine != nullptr ? engine->assetDirectoryString_.c_str() : "";
}

uint32_t Engine::apiLoadTexture(void* user, const char* relativePath, uint32_t flags) {
    auto* engine = static_cast<Engine*>(user);
    if (engine == nullptr || relativePath == nullptr || relativePath[0] == '\0') {
        return 0;
    }

    fs::path path = relativePath;
    if (path.is_relative()) {
        path = engine->assetDirectory_ / path;
    }
    return engine->renderer_.loadTexture(path, flags);
}

uint32_t Engine::apiAttachAuxTexture(void* user, uint32_t baseTextureId, uint32_t auxTextureId) {
    auto* engine = static_cast<Engine*>(user);
    if (engine == nullptr) {
        return 0;
    }
    return engine->renderer_.attachAuxTexture(baseTextureId, auxTextureId);
}

uint32_t Engine::apiCreateDynamicTexture2D(void* user, uint32_t width, uint32_t height,
                                             const void* initialRgbaPixels) {
    auto* engine = static_cast<Engine*>(user);
    if (engine == nullptr) {
        return 0;
    }
    return engine->renderer_.createDynamicTexture2D(width, height, initialRgbaPixels);
}

void Engine::apiUpdateDynamicTexture2D(void* user, uint32_t textureId, const void* rgbaPixels) {
    auto* engine = static_cast<Engine*>(user);
    if (engine == nullptr) {
        return;
    }
    engine->renderer_.updateDynamicTexture2D(textureId, rgbaPixels);
}

void Engine::cleanupHotModules() {
    std::error_code ec;
    if (!fs::is_directory(hotModuleDirectory_, ec)) {
        return;
    }
    for (fs::directory_iterator it(hotModuleDirectory_, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (it->path().extension() == ".dll") {
            std::error_code removeError;
            fs::remove(it->path(), removeError);
        }
    }
}

void Engine::shutdown() {
    if (builtinAppInitialized_ && options_.builtinApp != nullptr && options_.builtinApp->shutdown != nullptr) {
        options_.builtinApp->shutdown(builtinAppState_);
    }
    builtinAppState_ = nullptr;
    builtinAppInitialized_ = false;
    appModule_.unload();
    renderer_.shutdown();
    context_.shutdown();
    window_.destroy();
    cleanupHotModules();
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
    initialized_ = false;
    logging::info("Engine shutdown complete.");
}
