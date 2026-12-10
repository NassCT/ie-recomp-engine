# Toolchain: Windows x64 through llvm-mingw (clang with libc++). It is the toolchain the
# launcher downloads to compile the game on the player's PC. LLVM_MINGW, as a CMake variable
# or in the environment, is the llvm-mingw installation folder.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT LLVM_MINGW)
    set(LLVM_MINGW "$ENV{LLVM_MINGW}")
    if(NOT LLVM_MINGW)
        message(FATAL_ERROR "Set LLVM_MINGW to the llvm-mingw folder")
    endif()
endif()
# Forward slashes: a Windows path given on the command line may hold backslashes.
file(TO_CMAKE_PATH "${LLVM_MINGW}" LLVM_MINGW)
# Forward LLVM_MINGW to try_compile projects, which see only the variables listed here.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LLVM_MINGW)

set(_ntr_llvm_mingw_tool ${LLVM_MINGW}/bin/x86_64-w64-mingw32)
# .exe on a Windows host (a Windows-hosted llvm-mingw), nothing on Linux.
set(CMAKE_C_COMPILER ${_ntr_llvm_mingw_tool}-clang${CMAKE_HOST_EXECUTABLE_SUFFIX})
set(CMAKE_CXX_COMPILER ${_ntr_llvm_mingw_tool}-clang++${CMAKE_HOST_EXECUTABLE_SUFFIX})
set(CMAKE_RC_COMPILER ${_ntr_llvm_mingw_tool}-windres${CMAKE_HOST_EXECUTABLE_SUFFIX})

# Headers, libraries and CMake packages come from the target sysroot only; programs from the host.
set(CMAKE_FIND_ROOT_PATH ${LLVM_MINGW}/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Link libc++ and the unwinder statically: one self-contained .exe.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
