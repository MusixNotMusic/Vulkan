cmake_minimum_required(VERSION 3.24)

project(VulkanHotFramework VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(MSVC)
    add_compile_options(/utf-8 /W4 /permissive- /Zc:__cplusplus)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _WIN32_WINNT=0x0A00 _CRT_SECURE_NO_WARNINGS)
endif()

find_package(Vulkan REQUIRED)
find_program(GLSLC_EXECUTABLE NAMES glslc HINTS "$ENV{VULKAN_SDK}/Bin" DOC "glslang compiler shipped with the Vulkan SDK")
if(NOT GLSLC_EXECUTABLE)
    message(FATAL_ERROR "glslc was not found. Install the Vulkan SDK and make sure VULKAN_SDK is set.")
endif()

file(TO_CMAKE_PATH "${GLSLC_EXECUTABLE}" GLSLC_CMAKE_PATH)
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/shaders" SHADER_SOURCE_CMAKE_PATH)

include("${CMAKE_SOURCE_DIR}/cmake/ProjectHelpers.cmake")

# ---------------------------------------------------------------------------
# Scene project registry
# ---------------------------------------------------------------------------
set(FW_PROJECT_MANIFEST "${CMAKE_SOURCE_DIR}/projects/projects.manifest")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FW_PROJECT_MANIFEST}")
file(STRINGS "${FW_PROJECT_MANIFEST}" FW_PROJECT_LINES)

set(FW_PROJECT_IDS "")
set(FW_PROJECT_NAMES "")
set(FW_PROJECT_ROWS "")
foreach(line IN LISTS FW_PROJECT_LINES)
    string(STRIP "${line}" line)
    if(line STREQUAL "" OR line MATCHES "^#")
        continue()
    endif()
    string(FIND "${line}" "|" separator)
    if(separator LESS 0)
        message(FATAL_ERROR "Invalid project manifest line: ${line} (expected id|Display Name)")
    endif()
    string(SUBSTRING "${line}" 0 ${separator} project_id)
    math(EXPR name_offset "${separator} + 1")
    string(SUBSTRING "${line}" ${name_offset} -1 project_name)
    string(STRIP "${project_id}" project_id)
    string(STRIP "${project_name}" project_name)
    if(project_id STREQUAL "" OR project_name STREQUAL "")
        message(FATAL_ERROR "Invalid project manifest line: ${line}")
    endif()
    list(APPEND FW_PROJECT_IDS "${project_id}")
    list(APPEND FW_PROJECT_NAMES "${project_name}")
    string(APPEND FW_PROJECT_ROWS "    {\"${project_id}\", \"${project_name}\", \"${project_id}.dll\"},\n")
endforeach()

if(NOT FW_PROJECT_IDS)
    message(FATAL_ERROR "projects/projects.manifest does not contain any scene projects.")
endif()

list(GET FW_PROJECT_IDS 0 FW_DEFAULT_PROJECT)
set(FW_PROJECT_ROWS "${FW_PROJECT_ROWS}")
configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/ProjectRegistry.h.in"
    "${CMAKE_BINARY_DIR}/generated/ProjectRegistry.h"
    @ONLY
)

# ---------------------------------------------------------------------------
# Targets
# ---------------------------------------------------------------------------
add_subdirectory(engine)
add_subdirectory(runner)

foreach(project_id IN LISTS FW_PROJECT_IDS)
    add_subdirectory(
        "${CMAKE_SOURCE_DIR}/projects/${project_id}"
        "${CMAKE_BINARY_DIR}/projects/${project_id}"
    )
    add_dependencies(VulkanFramework ${project_id})
endforeach()

add_subdirectory(projects/standalone_demo)
