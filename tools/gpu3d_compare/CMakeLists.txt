# Draws kept frames with both 3D renderers and compares them (docs/graphics/NATIVE-3D.md).
# Only on demand: cmake --build <dir> --target gpu3d_compare
add_executable(gpu3d_compare EXCLUDE_FROM_ALL
    gpu3d_compare.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/frame_dump.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/gpu2d.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/art2d.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/gpu3d.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/gpu3d_native.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/pool.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/traced_letter.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/word_picture.cpp
    ${CMAKE_SOURCE_DIR}/tools/tests/cpp/no_control_words.cpp)
target_include_directories(gpu3d_compare PRIVATE ${CMAKE_SOURCE_DIR}/runtime/include ${CMAKE_SOURCE_DIR}/runtime/src)
target_link_libraries(gpu3d_compare PRIVATE SDL3::SDL3)
