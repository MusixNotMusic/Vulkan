add_library(engine_core STATIC
    src/Engine.cpp
    src/FileWatcher.cpp
    src/HotModule.cpp
    src/ImageIO.cpp
    src/Log.cpp
    src/Renderer.cpp
    src/ShaderCompiler.cpp
    src/Swapchain.cpp
    src/TextRenderer.cpp
    src/TextureCache.cpp
    src/VulkanContext.cpp
    src/Window.cpp
)

target_include_directories(engine_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(engine_core
    PUBLIC
        Vulkan::Vulkan
        windowscodecs
        ole32
)

target_compile_definitions(engine_core
    PUBLIC
        VK_USE_PLATFORM_WIN32_KHR
    PRIVATE
        FW_GLSLC_PATH="${GLSLC_CMAKE_PATH}"
        FW_SHADER_SOURCE_DIR="${SHADER_SOURCE_CMAKE_PATH}"
        FW_ASSET_SOURCE_DIR="${CMAKE_SOURCE_DIR}/assets"
)
