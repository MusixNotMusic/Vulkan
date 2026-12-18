# Helpers shared by all projects in this hybrid repository.

function(fw_add_scene_project PROJECT_ID)
    add_library(${PROJECT_ID} SHARED ${ARGN})
    target_include_directories(${PROJECT_ID} PRIVATE "${CMAKE_SOURCE_DIR}/engine/include")
    set_target_properties(${PROJECT_ID} PROPERTIES
        OUTPUT_NAME "${PROJECT_ID}"
        PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )
    # Scene projects only use the public AppApi/Math headers. All Vulkan work
    # stays inside the shared runner and engine_core.
endfunction()

function(fw_stage_runtime TARGET_NAME)
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/shaders"
            "$<TARGET_FILE_DIR:${TARGET_NAME}>/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/assets"
            "$<TARGET_FILE_DIR:${TARGET_NAME}>/assets"
        COMMENT "Staging shaders and assets for ${TARGET_NAME}"
    )
endfunction()
