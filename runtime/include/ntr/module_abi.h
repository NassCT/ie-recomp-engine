// Dynamic game module ABI (roadmap 2.7.e, decision 0010).
//
// On Android, IE Recomp is a single signed host application (io.github.nassct.ierecomp)
// without any game code or game data. Each game built on the player's PC from their own
// cartridge is packaged as a private module (.iemod) containing its shared library
// (libie1.so, libie2.so, ...) and data package. Only the host application loads these
// libraries via dlopen/dlsym, verifies this ABI and engine version, and invokes
// ntr_module_run() with a validated NtrHostContext.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NTR_MODULE_ABI_VERSION 1u
#define NTR_MODULE_FORMAT_VERSION 1u
#define NTR_MODULE_MAGIC 0x4D52544Eu  /* 'N','T','R','M' */
#define NTR_HOST_APP_ID "io.github.nassct.ierecomp"

#ifndef NTR_ENGINE_VERSION
#define NTR_ENGINE_VERSION "0.0.0"
#endif

#ifndef NTR_SDL3_VERSION
#define NTR_SDL3_VERSION "3.4.18"
#endif

#define NTR_MODULE_DESCRIBE_SYMBOL "ntr_module_describe"
#define NTR_MODULE_RUN_SYMBOL "ntr_module_run"

#if defined(_WIN32)
#define NTR_MODULE_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#define NTR_MODULE_EXPORT __attribute__((visibility("default")))
#else
#define NTR_MODULE_EXPORT
#endif

typedef enum NtrModuleFlags {
    NTR_MODULE_FLAG_NONE = 0u,
    /* Module requires execution inside the single IE Recomp host app (decision 0010). */
    NTR_MODULE_FLAG_HOST_ONLY = 1u << 0
} NtrModuleFlags;

typedef enum NtrHostFlags {
    NTR_HOST_FLAG_NONE = 0u,
    /* Preserve [game] suspend_state = true default on backgrounding. */
    NTR_HOST_FLAG_SUSPEND_STATE = 1u << 0,
    /* Preserve [video] layout = phone and touch control defaults on mobile. */
    NTR_HOST_FLAG_PHONE_LAYOUT = 1u << 1
} NtrHostFlags;

/* Static descriptor returned by ntr_module_describe() in every game module library. */
typedef struct NtrModuleInfo {
    uint32_t magic;             /* Must be NTR_MODULE_MAGIC. */
    uint32_t struct_size;       /* Must be >= sizeof(NtrModuleInfo). */
    uint32_t abi_version;       /* Must match NTR_MODULE_ABI_VERSION. */
    uint32_t flags;             /* Bitmask of NtrModuleFlags. */
    const char* engine_version; /* Engine version string (VERSION), e.g. "0.1.62". */
    const char* sdl_version;    /* SDL3 version string, e.g. "3.4.18". */
    const char* game_id;        /* Engine game config id, e.g. "ie1", "ie2fr". */
    const char* lib_stem;       /* Library stem ("ie1" -> libie1.so, "ie2" -> libie2.so). */
    const char* title;          /* Display title of the game. */
    const char* game_codes;     /* Comma-separated supported 4-char NDS game codes. */
} NtrModuleInfo;

/* Launch context supplied exclusively by the single host application to ntr_module_run(). */
typedef struct NtrHostContext {
    uint32_t magic;             /* Must be NTR_MODULE_MAGIC. */
    uint32_t struct_size;       /* Must be >= sizeof(NtrHostContext). */
    uint32_t abi_version;       /* Must match NTR_MODULE_ABI_VERSION. */
    uint32_t flags;             /* Bitmask of NtrHostFlags. */
    const char* host_app_id;    /* Must match NTR_HOST_APP_ID ("io.github.nassct.ierecomp"). */
    const char* engine_version; /* Host engine version string; must match the module's. */
    const char* module_dir;     /* Private unpacked module folder (.pak, achievements/). */
    const char* data_dir;       /* Writable player data folder (.ini, saves/, savestates/, mods/). */
    const char* pak_path;       /* Optional explicit .pak path; null/empty searches module_dir. */
    const char* game_code;      /* Optional 4-char NDS game code selecting the version. */
    int argc;                   /* Extra arguments passed to the module. */
    char** argv;
    void (*on_log)(const char* message, void* user_data); /* Optional host log sink. */
    void* user_data;
} NtrHostContext;

typedef const NtrModuleInfo* (*NtrModuleDescribeFn)(void);
typedef int (*NtrModuleRunFn)(const NtrHostContext* host);

#ifdef __cplusplus
}
#endif
