#pragma once

#include "FileWatcher.h"
#include "HotModule.h"
#include "Renderer.h"
#include "ShaderCompiler.h"
#include "VulkanContext.h"
#include "Window.h"
#include "framework/AppApi.h"

#include <cstdint>
#include <filesystem>
#include <string>

struct EngineOptions {
    int width = 1280;
    int height = 800;
    bool vsync = true;
    bool validation = true;
    uint32_t maxFrames = 0;  // 0 = unlimited; useful for smoke tests
    std::string projectId;   // empty = default scene project
    std::string shaderDirectory;
    std::string assetDirectory;
    std::string appModule;
    std::string screenshotPath;  // non-empty: write the last frame as a 32-bit TGA
    const fw::AppEntryPoints* builtinApp = nullptr;
};

class Engine {
public:
    bool init(const EngineOptions& options);
    void shutdown();
    int run();

private:
    bool loadAppModule(bool isReload);
    bool reloadAppModule();
    bool initBuiltinApp();
    bool hasActiveApp() const;
    void pollShaderChanges(float deltaTime);
    void pollAppChanges(float deltaTime);
    void handleDevShortcuts();
    void updateTitle();
    void cleanupHotModules();

    static void apiLog(void* user, fw::LogLevel level, const char* message);
    static void apiSetTitle(void* user, const char* title);
    static const char* apiGetGpuName(void* user);
    static const char* apiGetAssetDirectory(void* user);
    static uint32_t apiLoadTexture(void* user, const char* relativePath, uint32_t flags);
    static uint32_t apiAttachAuxTexture(void* user, uint32_t baseTextureId, uint32_t auxTextureId);
    static uint32_t apiCreateDynamicTexture2D(void* user, uint32_t width, uint32_t height,
                                               const void* initialRgbaPixels);
    static void apiUpdateDynamicTexture2D(void* user, uint32_t textureId, const void* rgbaPixels);

    EngineOptions options_;

    Window window_;
    VulkanContext context_;
    ShaderCompiler shaderCompiler_;
    Renderer renderer_;
    HotModule appModule_;
    FileWatcher appWatcher_;

    fw::EngineApi engineApi_ = {};

    std::filesystem::path executableDirectory_;
    std::filesystem::path shaderDirectory_;
    std::filesystem::path assetDirectory_;
    std::filesystem::path appModulePath_;
    std::filesystem::path hotModuleDirectory_;
    std::string assetDirectoryString_;
    std::string projectDisplayName_;

    void* builtinAppState_ = nullptr;
    bool builtinAppInitialized_ = false;
    std::string builtinAppName_;

    std::string appTitle_;
    bool shaderError_ = false;
    bool initialized_ = false;
    bool comInitialized_ = false;
    uint32_t appReloadCount_ = 0;

    float totalTime_ = 0.0f;
    float shaderPollTimer_ = 0.0f;
    float appPollTimer_ = 0.0f;
    float appReloadRetryAt_ = -1.0f;
    float fps_ = 0.0f;
    float fpsAccumulator_ = 0.0f;
    uint32_t fpsFrameCount_ = 0;
};
