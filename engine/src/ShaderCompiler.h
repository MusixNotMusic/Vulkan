#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

// Compiles GLSL shaders at runtime with glslc.exe from the Vulkan SDK and
// tracks file timestamps so the engine can rebuild pipelines when a shader is
// edited. A failed compilation never discards the last working SPIR-V.
class ShaderCompiler {
public:
    struct PollResult {
        bool compiledAny = false;
        bool compiledRelevant = false;  // mesh.vert / mesh.frag, i.e. pipeline input
    };

    bool init(const std::filesystem::path& sourceDirectory, const std::filesystem::path& cacheDirectory);
    bool compileAll();     // compile every shader; returns false if anything failed
    bool recompileAll();   // force recompilation (used by F5)
    PollResult pollChanges();

    const std::vector<uint32_t>* spirv(const std::string& fileName) const;
    bool hasRequiredShaders() const;
    bool hasErrors() const { return !errors_.empty(); }
    std::string firstError() const;
    size_t errorCount() const { return errors_.size(); }

    const std::filesystem::path& sourceDirectory() const { return sourceDirectory_; }
    const std::filesystem::path& glslcPath() const { return glslcPath_; }

private:
    struct ShaderFile {
        std::filesystem::path path;
        std::string name;
        std::filesystem::file_time_type mtime = {};
    };

    void refreshFileList();
    bool refreshIncludeList();
    bool compileFile(ShaderFile& shader);
    bool compileSceneVariants(const ShaderFile& sceneShader);
    bool runGlslc(const std::filesystem::path& source, const std::filesystem::path& output,
                  std::string& outputText, int accelVariant = -1) const;
    bool readSpirv(const std::filesystem::path& path, std::vector<uint32_t>& out) const;
    void setMtime(ShaderFile& shader);

    static bool isShaderExtension(const std::string& extension);
    static bool isPipelineShader(const std::string& name);

    std::filesystem::path sourceDirectory_;
    std::filesystem::path cacheDirectory_;
    std::filesystem::path glslcPath_;

    std::vector<ShaderFile> files_;
    std::unordered_map<std::string, std::filesystem::file_time_type> includeMtimes_;
    std::unordered_map<std::string, std::vector<uint32_t>> spirv_;
    std::map<std::string, std::string> errors_;
};
