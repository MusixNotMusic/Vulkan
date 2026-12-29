#include "ShaderCompiler.h"

#include "Log.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <windows.h>

namespace fs = std::filesystem;

namespace {

std::wstring quotePath(const fs::path& path) {
    return L"\"" + path.wstring() + L"\"";
}

std::string trimError(std::string text, size_t maxLength = 600) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
        text.pop_back();
    }
    if (text.size() > maxLength) {
        text.resize(maxLength);
        text += "...";
    }
    return text;
}

std::string lastErrorMessage(DWORD error) {
    char buffer[512] = {};
    const DWORD length = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0,
                                        buffer, static_cast<DWORD>(sizeof(buffer)), nullptr);
    if (length == 0) {
        return "Windows error " + std::to_string(error);
    }
    return trimError(std::string(buffer, length));
}

}  // namespace

bool ShaderCompiler::init(const fs::path& sourceDirectory, const fs::path& cacheDirectory) {
    sourceDirectory_ = fs::absolute(sourceDirectory);
    cacheDirectory_ = fs::absolute(cacheDirectory);

    std::error_code ec;
    if (!fs::is_directory(sourceDirectory_, ec)) {
        logging::error("Shader directory does not exist: %s", sourceDirectory_.string().c_str());
        return false;
    }
    fs::create_directories(cacheDirectory_, ec);
    if (ec) {
        logging::error("Could not create shader cache directory '%s': %s", cacheDirectory_.string().c_str(),
                   ec.message().c_str());
        return false;
    }

    // Portable release packages ship glslc next to the executable. Prefer that
    // copy so the package does not depend on a locally installed Vulkan SDK.
    const fs::path localGlslc = cacheDirectory_.parent_path() / "glslc.exe";
    if (fs::is_regular_file(localGlslc, ec)) {
        glslcPath_ = localGlslc;
    }

#if defined(FW_GLSLC_PATH)
    if (glslcPath_.empty()) {
        const fs::path configured = FW_GLSLC_PATH;
        if (fs::is_regular_file(configured, ec)) {
            glslcPath_ = configured;
        }
    }
#endif
    if (glslcPath_.empty()) {
        if (const char* sdk = std::getenv("VULKAN_SDK"); sdk != nullptr) {
            const fs::path candidate = fs::path(sdk) / "Bin" / "glslc.exe";
            if (fs::is_regular_file(candidate, ec)) {
                glslcPath_ = candidate;
            }
        }
    }
    if (glslcPath_.empty()) {
        wchar_t found[MAX_PATH] = {};
        if (SearchPathW(nullptr, L"glslc.exe", nullptr, MAX_PATH, found, nullptr) > 0) {
            glslcPath_ = fs::path(found);
        }
    }
    if (glslcPath_.empty()) {
        logging::error("glslc.exe was not found. Set VULKAN_SDK or pass a shader compiler path.");
        return false;
    }

    refreshFileList();
    if (files_.empty()) {
        logging::error("No shader files found in '%s'.", sourceDirectory_.string().c_str());
        return false;
    }

    logging::info("Shader compiler: %s", glslcPath_.string().c_str());
    logging::info("Shader source:   %s", sourceDirectory_.string().c_str());
    logging::info("Shader cache:    %s", cacheDirectory_.string().c_str());
    return true;
}

bool ShaderCompiler::compileAll() {
    refreshFileList();
    refreshIncludeList();
    bool allSucceeded = true;
    for (ShaderFile& shader : files_) {
        if (!compileFile(shader)) {
            allSucceeded = false;
        }
    }
    return allSucceeded;
}

bool ShaderCompiler::recompileAll() {
    const bool allSucceeded = compileAll();
    return allSucceeded && hasRequiredShaders();
}

ShaderCompiler::PollResult ShaderCompiler::pollChanges() {
    refreshFileList();

    PollResult result;
    // Shared GLSL include files (.glsl) are not standalone pipeline stages, but
    // editing one (e.g. atmosphere_common.glsl / sampling_scene.glsl) affects
    // every shader that includes it: recompile all shader stages so hot reload
    // picks up include-only edits as well.
    if (refreshIncludeList()) {
        for (ShaderFile& shader : files_) {
            if (!compileFile(shader)) {
                continue;
            }
            result.compiledAny = true;
            if (isPipelineShader(shader.name)) {
                result.compiledRelevant = true;
            }
        }
    }

    for (ShaderFile& shader : files_) {
        std::error_code ec;
        const auto mtime = fs::last_write_time(shader.path, ec);
        if (ec) {
            continue;
        }
        if (shader.mtime == mtime) {
            continue;
        }

        const bool succeeded = compileFile(shader);
        if (succeeded) {
            result.compiledAny = true;
            if (isPipelineShader(shader.name)) {
                result.compiledRelevant = true;
            }
        }
    }
    return result;
}

void ShaderCompiler::refreshFileList() {
    std::vector<ShaderFile> refreshed;

    std::error_code ec;
    for (fs::directory_iterator it(sourceDirectory_, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) {
            continue;
        }
        const std::string extension = it->path().extension().string();
        if (!isShaderExtension(extension)) {
            continue;
        }

        ShaderFile shader;
        shader.path = it->path();
        shader.name = it->path().filename().string();

        const auto existing = std::find_if(files_.begin(), files_.end(),
                                           [&](const ShaderFile& file) { return file.name == shader.name; });
        if (existing != files_.end()) {
            shader.mtime = existing->mtime;
        } else {
            shader.mtime = fs::file_time_type::min();
        }
        refreshed.push_back(std::move(shader));
    }

    std::sort(refreshed.begin(), refreshed.end(),
              [](const ShaderFile& a, const ShaderFile& b) { return a.name < b.name; });
    files_ = std::move(refreshed);
}

bool ShaderCompiler::refreshIncludeList() {
    std::unordered_map<std::string, fs::file_time_type> current;
    std::error_code ec;
    for (fs::directory_iterator it(sourceDirectory_, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != ".glsl") {
            continue;
        }
        const auto mtime = fs::last_write_time(it->path(), ec);
        if (!ec) {
            current[it->path().filename().string()] = mtime;
        }
    }
    bool changed = false;
    if (!current.empty() && !includeMtimes_.empty()) {
        for (const auto& entry : current) {
            const auto previous = includeMtimes_.find(entry.first);
            if (previous != includeMtimes_.end() && previous->second != entry.second) {
                changed = true;
                break;
            }
        }
    }
    includeMtimes_ = std::move(current);
    return changed;
}

bool ShaderCompiler::compileFile(ShaderFile& shader) {
    // Record the timestamp of the source that is about to be compiled. If the
    // file changes again while glslc is running, the next poll will see a newer
    // mtime and retry automatically.
    setMtime(shader);

    const fs::path output = cacheDirectory_ / (shader.name + ".spv");
    std::string outputText;
    const bool succeeded = runGlslc(shader.path, output, outputText);

    if (!succeeded) {
        const std::string message = trimError(outputText.empty() ? "glslc failed without output" : outputText);
        errors_[shader.name] = message;
        logging::error("Shader '%s' failed to compile:\n%s", shader.name.c_str(), message.c_str());
        return false;
    }

    std::vector<uint32_t> compiled;
    if (!readSpirv(output, compiled)) {
        errors_[shader.name] = "Could not read the generated SPIR-V file.";
        logging::error("Shader '%s': generated SPIR-V is missing or invalid.", shader.name.c_str());
        return false;
    }

    spirv_[shader.name] = std::move(compiled);
    errors_.erase(shader.name);
    if (!outputText.empty()) {
        logging::warn("Shader '%s' compiler output:\n%s", shader.name.c_str(), trimError(outputText).c_str());
    }
    logging::info("Shader compiled: %s", shader.name.c_str());
    if (shader.name == "scene.frag") {
        compileSceneVariants(shader);
    }
    return true;
}

bool ShaderCompiler::compileSceneVariants(const ShaderFile& sceneShader) {
    bool allOk = true;
    for (int variant = 1; variant <= 4; ++variant) {
        const std::string name = "scene_accel" + std::to_string(variant) + ".frag";
        const fs::path output = cacheDirectory_ / (name + ".spv");
        std::string outputText;
        const bool succeeded = runGlslc(sceneShader.path, output, outputText, variant);
        if (!succeeded) {
            const std::string message = trimError(outputText.empty() ? "glslc failed without output" : outputText);
            errors_[name] = message;
            logging::error("Shader variant '%s' failed to compile:\n%s", name.c_str(), message.c_str());
            allOk = false;
            continue;
        }
        std::vector<uint32_t> compiled;
        if (!readSpirv(output, compiled)) {
            errors_[name] = "Could not read the generated SPIR-V file.";
            logging::error("Shader variant '%s': generated SPIR-V is missing or invalid.", name.c_str());
            allOk = false;
            continue;
        }
        spirv_[name] = std::move(compiled);
        errors_.erase(name);
        if (!outputText.empty()) {
            logging::warn("Shader variant '%s' compiler output:\n%s", name.c_str(), trimError(outputText).c_str());
        }
    }
    if (allOk) {
        logging::info("Shader compiled: scene accelerator variants (DDA/Octree/VDB/SDF)");
    }
    return allOk;
}

void ShaderCompiler::setMtime(ShaderFile& shader) {
    std::error_code ec;
    const auto mtime = fs::last_write_time(shader.path, ec);
    if (!ec) {
        shader.mtime = mtime;
    }
}

bool ShaderCompiler::runGlslc(const fs::path& source, const fs::path& output, std::string& outputText,
                              int accelVariant) const {
    SECURITY_ATTRIBUTES securityAttributes = {};
    securityAttributes.nLength = sizeof(securityAttributes);
    securityAttributes.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (CreatePipe(&readPipe, &writePipe, &securityAttributes, 0) == FALSE) {
        outputText = "CreatePipe failed: " + lastErrorMessage(GetLastError());
        return false;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW startupInfo = {};
    startupInfo.cb = sizeof(startupInfo);
    startupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startupInfo.wShowWindow = SW_HIDE;
    startupInfo.hStdOutput = writePipe;
    startupInfo.hStdError = writePipe;
    startupInfo.hStdInput = nullptr;

    std::wstring commandLine = quotePath(glslcPath_);
    if (accelVariant > 0) {
        commandLine += L" -DBVH_ACCEL_VARIANT=" + std::to_wstring(accelVariant);
    }
    commandLine += L" " + quotePath(source) + L" -o " + quotePath(output) +
                   L" --target-env=vulkan1.3 -g -I " + quotePath(sourceDirectory_);

    PROCESS_INFORMATION processInfo = {};
    std::wstring mutableCommandLine = commandLine;
    const BOOL created =
        CreateProcessW(glslcPath_.c_str(), mutableCommandLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                       sourceDirectory_.c_str(), &startupInfo, &processInfo);

    CloseHandle(writePipe);

    if (created == FALSE) {
        CloseHandle(readPipe);
        outputText = "CreateProcessW failed: " + lastErrorMessage(GetLastError());
        return false;
    }

    char buffer[4096];
    DWORD bytesRead = 0;
    while (ReadFile(readPipe, buffer, static_cast<DWORD>(sizeof(buffer)), &bytesRead, nullptr) != FALSE &&
           bytesRead > 0) {
        outputText.append(buffer, bytesRead);
        if (outputText.size() > 128 * 1024) {
            outputText.resize(128 * 1024);
            outputText += "\n[output truncated]";
            break;
        }
    }
    CloseHandle(readPipe);

    const DWORD waitResult = WaitForSingleObject(processInfo.hProcess, 15000);
    if (waitResult == WAIT_TIMEOUT) {
        TerminateProcess(processInfo.hProcess, 1);
        outputText += "\nglslc timed out.";
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(processInfo.hProcess, &exitCode);
    CloseHandle(processInfo.hThread);
    CloseHandle(processInfo.hProcess);

    return exitCode == 0;
}

bool ShaderCompiler::readSpirv(const fs::path& path, std::vector<uint32_t>& out) const {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        return false;
    }

    const std::streamsize size = stream.tellg();
    if (size <= 0 || (size % 4) != 0) {
        return false;
    }

    out.resize(static_cast<size_t>(size) / sizeof(uint32_t));
    stream.seekg(0, std::ios::beg);
    stream.read(reinterpret_cast<char*>(out.data()), size);
    return stream.good() || stream.eof();
}

const std::vector<uint32_t>* ShaderCompiler::spirv(const std::string& fileName) const {
    const auto it = spirv_.find(fileName);
    return it == spirv_.end() ? nullptr : &it->second;
}

bool ShaderCompiler::hasRequiredShaders() const {
    static const char* required[] = {"scene.vert", "scene.frag", "sky.vert", "sky.frag",
                                     "cloud.frag", "text.vert", "text.frag"};
    for (const char* name : required) {
        if (spirv_.find(name) == spirv_.end()) {
            return false;
        }
    }
    return true;
}

std::string ShaderCompiler::firstError() const {
    if (errors_.empty()) {
        return {};
    }
    return errors_.begin()->first + ": " + trimError(errors_.begin()->second, 300);
}

bool ShaderCompiler::isShaderExtension(const std::string& extension) {
    static const char* extensions[] = {".vert", ".frag", ".comp", ".geom", ".tesc", ".tese"};
    return std::any_of(std::begin(extensions), std::end(extensions),
                       [&](const char* candidate) { return extension == candidate; });
}

bool ShaderCompiler::isPipelineShader(const std::string& name) {
    return name == "scene.vert" || name == "scene.frag" || name == "sky.vert" || name == "sky.frag" ||
           name == "cloud.frag" || name == "rdr2_clouds.frag" || name == "cloud_composite.frag" ||
           name == "rdr2_clouds_v2.frag" || name == "rdr2_clouds_v2_temporal.frag" ||
           name == "rdr2_clouds_v2_composite.frag" || name == "sky_view_lut.frag" || name == "text.vert" ||
           name == "text.frag";
}
