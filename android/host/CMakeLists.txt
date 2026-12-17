# Single Android host app's native dynamic module loader (roadmap 2.7.e, decision 0010).
# Contains NO game code and NO game data: loads validated libie1.so / libie2.so modules from
# the app's private modules/ directory at runtime.
add_library(ie-recomp-host SHARED
    host_loader.cpp
)
set_target_properties(ie-recomp-host PROPERTIES OUTPUT_NAME ie_recomp_host)
target_link_libraries(ie-recomp-host PRIVATE ntr-common)
target_compile_options(ie-recomp-host PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

if(ANDROID)
    target_link_libraries(ie-recomp-host PRIVATE log)
    target_link_options(ie-recomp-host PRIVATE -Wl,-z,max-page-size=16384)
    target_link_options(ie-recomp-host PRIVATE $<$<CONFIG:Release,MinSizeRel>:-Wl,--strip-all>)
endif()
