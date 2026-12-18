add_executable(StandaloneDemo
    main.cpp
)

target_link_libraries(StandaloneDemo PRIVATE engine_core)
target_include_directories(StandaloneDemo PRIVATE
    ${CMAKE_SOURCE_DIR}/engine/src
    ${CMAKE_SOURCE_DIR}/engine/include
    ${CMAKE_BINARY_DIR}/generated
)

fw_stage_runtime(StandaloneDemo)
