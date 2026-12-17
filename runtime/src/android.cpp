// What only Android needs (roadmap 2.7.e, decision 0010): the app's folders, JNI helpers for
// GameActivity, and legacy APK bundle unpacking (transitional fallback only).
//
// In the Decision 0010 architecture, IE Recomp is a single signed host app that unpacks each
// .iemod game module into its private files/modules/<id>/ folder and loads libie1.so / libie2.so
// via dlopen/dlsym (ntr_module_run), passing module_dir and data_dir directly. In that mode
// host_unpack_bundle() is a no-op because the host app already verified and unpacked the module.
#ifdef __ANDROID__
#include <jni.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

#include <ntr/bundle.h>
#endif

#include <string>

#include <ntr/runtime.h>

#include "runtime.h"

namespace ntr {

namespace {
bool g_android_module_mode = false;
}  // namespace

void android_set_module_mode(bool enabled) { g_android_module_mode = enabled; }
bool android_is_module_mode() { return g_android_module_mode; }

#ifdef __ANDROID__

namespace {

std::string call_activity_string(const char* method_name) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return "";
    std::string out;
    jclass cls = env->GetObjectClass(activity);
    jmethodID method = cls ? env->GetMethodID(cls, method_name, "()Ljava/lang/String;") : nullptr;
    if (method) {
        auto text = static_cast<jstring>(env->CallObjectMethod(activity, method));
        if (text && !env->ExceptionCheck()) {
            const char* chars = env->GetStringUTFChars(text, nullptr);
            if (chars) {
                out = chars;
                env->ReleaseStringUTFChars(text, chars);
            }
        }
        if (text) env->DeleteLocalRef(text);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return out;
}

}  // namespace

std::string android_files_dir() {
    static const std::string dir = [] {
        const char* path = nullptr;
        // Prefer internal private storage in module mode (decision 0010), falling back to external
        // app folder for legacy single-game transition APKs.
        if (g_android_module_mode) {
            path = SDL_GetAndroidInternalStoragePath();
        }
        if (!path && (SDL_GetAndroidExternalStorageState() & SDL_ANDROID_EXTERNAL_STORAGE_WRITE))
            path = SDL_GetAndroidExternalStoragePath();
        if (!path) path = SDL_GetAndroidInternalStoragePath();
        std::string out = (path && *path) ? path : ".";
        if (out.back() != '/') out += '/';
        return out;
    }();
    return dir;
}

// The installed APK (Context.getPackageCodePath()), through JNI.
std::string android_package_path() { return call_activity_string("getPackageCodePath"); }

// A string extra from the intent that opened the app (e.g. RL_SESSION for Recomp Achievements).
std::string android_intent_extra(const char* name) {
    if (!name || !*name) return "";
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return "";
    std::string out;
    jclass cls = env->GetObjectClass(activity);
    jmethodID get_intent = cls ? env->GetMethodID(cls, "getIntent", "()Landroid/content/Intent;") : nullptr;
    jobject intent = get_intent ? env->CallObjectMethod(activity, get_intent) : nullptr;
    if (intent && !env->ExceptionCheck()) {
        jclass icls = env->GetObjectClass(intent);
        jmethodID get_extra =
            icls ? env->GetMethodID(icls, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;") : nullptr;
        jstring key = get_extra ? env->NewStringUTF(name) : nullptr;
        auto value = key ? static_cast<jstring>(env->CallObjectMethod(intent, get_extra, key)) : nullptr;
        if (value && !env->ExceptionCheck()) {
            const char* chars = env->GetStringUTFChars(value, nullptr);
            if (chars) {
                out = chars;
                env->ReleaseStringUTFChars(value, chars);
            }
        }
        if (value) env->DeleteLocalRef(value);
        if (key) env->DeleteLocalRef(key);
        if (icls) env->DeleteLocalRef(icls);
    }
    if (intent) env->DeleteLocalRef(intent);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return out;
}

void host_unpack_bundle() {
    if (g_android_module_mode) {
        // Host app already validated and unpacked the game module into module_dir.
        return;
    }
    // Also detect direct launch from GameActivity (module mode before ntr_module_run).
    const std::string launched_dir = call_activity_string("getLaunchModuleDir");
    if (!launched_dir.empty()) {
        g_android_module_mode = true;
        const std::string data_dir = call_activity_string("getLaunchDataDir");
        host_set_paths(launched_dir, data_dir.empty() ? android_files_dir() : data_dir);
        return;
    }
    const std::string apk = android_package_path();
    if (apk.empty()) {
        NTR_LOG("[android] the app's package path is empty\n");
        return;
    }
    std::string error;
    int last = -1;
    const BundleResult r = unpack_bundle(apk, android_files_dir(), [&last](double p) {
        const int percent = int(p * 100);
        if (percent / 10 != last / 10) NTR_LOG("[android] unpacking the game's files: %d %%\n", percent);
        last = percent;
    }, error);
    if (r == BundleResult::Failed) NTR_LOG("[android] cannot unpack the game's files: %s\n", error.c_str());
}

#else

std::string android_intent_extra(const char*) { return ""; }
void host_unpack_bundle() {}

#endif  // __ANDROID__

}  // namespace ntr
