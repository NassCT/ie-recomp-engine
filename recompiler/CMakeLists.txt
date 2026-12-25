if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.28)
    project(ntr-recomp LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

add_executable(ntr-recomp
    src/main.cpp
    src/cartridge.cpp
    src/program.cpp
    src/rom_file.cpp
    src/image.cpp
    src/decode.cpp
    src/translate.cpp
    src/to_c.cpp
)
target_compile_options(ntr-recomp PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
if(WIN32)
    target_link_libraries(ntr-recomp PRIVATE shell32)  # CommandLineToArgvW
endif()
