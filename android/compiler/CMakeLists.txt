# The phone's C compiler, built inside LLVM's own build (tools/phone_compiler.py passes this folder
# as an external project), so that only the parts it uses are compiled.
include_directories(${LLVM_MAIN_SRC_DIR}/../clang/include ${LLVM_BINARY_DIR}/tools/clang/include
                    ${LLVM_MAIN_SRC_DIR}/../lld/include)
set(LLVM_LINK_COMPONENTS AArch64AsmParser AArch64CodeGen AArch64Desc AArch64Info Support)
# The preparation of a whole game around it: the engine's translator and hashes.
set(ENGINE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
include_directories(${ENGINE}/recompiler/src ${ENGINE}/runtime/include)
file(GLOB TRANSLATOR ${ENGINE}/recompiler/src/*.cpp)
list(REMOVE_ITEM TRANSLATOR ${ENGINE}/recompiler/src/main.cpp)
# Its own standard and exceptions, which LLVM's build turns off.
add_library(ie_prepare OBJECT prepare.cpp prepare_cache.cpp pak.cpp ${TRANSLATOR}
            ${ENGINE}/runtime/src/hash.cpp ${ENGINE}/runtime/src/json.cpp)
target_compile_features(ie_prepare PRIVATE cxx_std_20)
target_compile_options(ie_prepare PRIVATE -fexceptions -frtti -fPIC -w)
set(PHONE_CC_LIBS clangAST clangBasic clangCodeGen clangDriver clangFrontend lldCommon lldELF)

# The library the app loads. 16 KiB pages: Android 15's.
add_llvm_library(ie_compiler SHARED compiler.cpp jni.cpp $<TARGET_OBJECTS:ie_prepare> PARTIAL_SOURCES_INTENDED DISABLE_LLVM_LINK_LLVM_DYLIB)
target_link_libraries(ie_compiler PRIVATE ${PHONE_CC_LIBS})
target_link_options(ie_compiler PRIVATE -Wl,-z,max-page-size=16384 -Wl,--gc-sections
                    -Wl,--exclude-libs,ALL -Wl,-s)

# The same calls from a command line, static: a PC can run it without Android (qemu-aarch64).
add_llvm_executable(phone-cc main.cpp compiler.cpp $<TARGET_OBJECTS:ie_prepare> PARTIAL_SOURCES_INTENDED DISABLE_LLVM_LINK_LLVM_DYLIB)
target_link_libraries(phone-cc PRIVATE ${PHONE_CC_LIBS})
if(ANDROID)
  target_link_options(phone-cc PRIVATE -static)
endif()

# ie_cc_id: LLVM's own version, and a hash of what is ours around it: compiler.cpp, and the options
# LLVM is built with. LLVM's patches, were there any, must change IE_CC_PATCHES.
set(IE_CC_PATCHES "" CACHE STRING "Identifies changes made to LLVM's published source")
file(SHA256 ${CMAKE_CURRENT_SOURCE_DIR}/compiler.cpp CC_SOURCE)
file(SHA256 ${ENGINE}/tools/phone_compiler.py CC_OPTIONS)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/compiler.cpp
             ${ENGINE}/tools/phone_compiler.py)
if(NOT PACKAGE_VERSION OR NOT LLVM_TARGETS_TO_BUILD OR NOT LLVM_DEFAULT_TARGET_TRIPLE)
  message(FATAL_ERROR "the compiler cannot say what it is")
endif()
set_source_files_properties(compiler.cpp PROPERTIES COMPILE_DEFINITIONS
  "IE_CC_ID=\"llvm ${PACKAGE_VERSION} ${LLVM_TARGETS_TO_BUILD} ${LLVM_DEFAULT_TARGET_TRIPLE} ${IE_CC_PATCHES} ${CC_SOURCE} ${CC_OPTIONS}\"")
