add_executable(VulkanFramework
    main.cpp
)

target_link_libraries(VulkanFramework PRIVATE engine_core)
target_include_directories(VulkanFramework PRIVATE
    ${CMAKE_SOURCE_DIR}/engine/src
    ${CMAKE_SOURCE_DIR}/engine/include
    ${CMAKE_BINARY_DIR}/generated
)

fw_stage_runtime(VulkanFramework)
