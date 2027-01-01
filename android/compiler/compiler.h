// The C compiler of the phone (roadmap 2.7.e, decision 0015): Clang and LLD in one library, called
// inside a process of the app. Android 10 and later refuse to run a downloaded program, but an
// app may load a library from its private folder.
//
// Only what tools/phone.py needs: C files made by `ntr-recomp --emit-c` to ARM64 objects, then one
// shared library. Several files may be compiled at once, from as many threads.
//
// Load it in a process of its own (:compiler), never with a game, and never unload it: LLVM
// installs its signal handlers for the whole process, to survive a crash of the compiler.
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// The arguments of clang (without its name) for one C file: --target=... -O1 ... -c in.c -o out.o.
// Returns 0 when the object is written; otherwise `message` receives what the compiler said, cut
// at `size` bytes with its final zero. The object appears whole or not at all, also when the disk
// is full. After a crash of the compiler, told as such, the other files go on.
__attribute__((visibility("default")))
int ie_cc_compile(const char *const *args, int count, char *message, size_t size);

// The arguments of ld.lld (without its name). Returns 0 when the library is written, 1 on an
// error, 2 when the process must be replaced before any other call (LLD's memory is not safe).
// One link at a time, and no compilation beside it: they share LLVM's options. The library is
// written from memory: count twice its size.
__attribute__((visibility("default")))
int ie_cc_link(const char *const *args, int count, char *message, size_t size);

// What makes the objects: LLVM's version and target, and the file that calls it. Two libraries that
// say the same compile the same C to the same object, whatever else changed in them. Empty when it
// was not told at build time: then only the same library is known to do the same.
__attribute__((visibility("default")))
const char *ie_cc_id(void);

#ifdef __cplusplus
}
#endif
