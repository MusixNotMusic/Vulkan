#include "Engine.h"
#include "Log.h"
#include "ProjectRegistry.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

namespace {

void printUsage() {
    std::printf("Vulkan Hot-Reload Framework\n\n");
    std::printf("Usage: VulkanFramework [options]\n\n");
    std::printf("  --project <id>        Scene project to run (default %s)\n", fw::kDefaultSceneProject);
    std::printf("  --width <pixels>      Window client width (default 1280)\n");
    std::printf("  --height <pixels>     Window client height (default 800)\n");
    std::printf("  --vsync <on|off>      Enable/disable vertical sync (default on)\n");
    std::printf("  --no-validation       Disable Vulkan validation layers\n");
    std::printf("  --frames <count>      Exit after N frames (smoke tests, 0 = unlimited)\n");
    std::printf("  --screenshot <path>   Write the captured frame (TGA, 32-bit) to <path>\n");
    std::printf("  --shader-dir <path>   Override the shader source directory\n");
    std::printf("  --assets <path>       Override the texture/asset directory\n");
    std::printf("  --app <path>          Override the project DLL path\n");
    std::printf("  --list-projects       List available scene projects\n");
    std::printf("  --help                Show this help\n\n");
    std::printf("Scene projects:\n");
    for (const auto& project : fw::kSceneProjects) {
        std::printf("  %-20s %s  (%s)\n", project.id, project.name, project.dllName);
    }
    std::printf("\nHotkeys: Esc quit | F5 recompile shaders | F6 reload project DLL\n");
}

bool parseOnOff(const char* value, bool& out) {
    if (value == nullptr) {
        return false;
    }
    const std::string text(value);
    if (text == "on" || text == "1" || text == "true" || text == "yes") {
        out = true;
        return true;
    }
    if (text == "off" || text == "0" || text == "false" || text == "no") {
        out = false;
        return true;
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    logging::initialize();

    EngineOptions options;
#ifdef NDEBUG
    options.validation = false;
#endif

    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];

        if (argument == "--help" || argument == "-h") {
            printUsage();
            return 0;
        }
        if (argument == "--list-projects") {
            for (const auto& project : fw::kSceneProjects) {
                std::printf("%s\t%s\t%s\n", project.id, project.name, project.dllName);
            }
            return 0;
        }
        if (argument == "--no-validation") {
            options.validation = false;
            continue;
        }
        if (argument == "--no-vsync") {
            options.vsync = false;
            continue;
        }

        auto nextValue = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                logging::error("Option %s expects a value.", name);
                return nullptr;
            }
            return argv[++i];
        };

        if (argument == "--project") {
            if (const char* value = nextValue("--project")) {
                options.projectId = value;
            }
        } else if (argument == "--width") {
            if (const char* value = nextValue("--width")) {
                options.width = std::max(320, std::atoi(value));
            }
        } else if (argument == "--height") {
            if (const char* value = nextValue("--height")) {
                options.height = std::max(240, std::atoi(value));
            }
        } else if (argument == "--frames") {
            if (const char* value = nextValue("--frames")) {
                options.maxFrames = static_cast<uint32_t>(std::strtoul(value, nullptr, 10));
            }
        } else if (argument == "--vsync") {
            if (const char* value = nextValue("--vsync")) {
                if (!parseOnOff(value, options.vsync)) {
                    logging::warn("Invalid --vsync value '%s'; expected on/off.", value);
                }
            }
        } else if (argument == "--shader-dir") {
            if (const char* value = nextValue("--shader-dir")) {
                options.shaderDirectory = value;
            }
        } else if (argument == "--assets") {
            if (const char* value = nextValue("--assets")) {
                options.assetDirectory = value;
            }
        } else if (argument == "--app") {
            if (const char* value = nextValue("--app")) {
                options.appModule = value;
            }
        } else if (argument == "--screenshot") {
            if (const char* value = nextValue("--screenshot")) {
                options.screenshotPath = value;
            }
        } else {
            logging::warn("Unknown argument: %s", argument.c_str());
        }
    }

    Engine engine;
    try {
        if (!engine.init(options)) {
            engine.shutdown();
            return 1;
        }
        const int result = engine.run();
        engine.shutdown();
        return result;
    } catch (const std::exception& exception) {
        logging::error("Unhandled exception: %s", exception.what());
        engine.shutdown();
        return 3;
    } catch (...) {
        logging::error("Unhandled unknown exception.");
        engine.shutdown();
        return 3;
    }
}
