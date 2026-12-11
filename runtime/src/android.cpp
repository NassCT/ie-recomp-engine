// What only Android needs (roadmap 2.7.e): the app's folders and its package file. Empty on
// every other system.
//
// The game runs as libmain.so inside the app (SDL's SDLActivity calls SDL_main). Its files go
// to the app's own folder on the shared storage (Android/data/<app>/files/), which a PC sees
// over USB, so saves can be copied in and out; the internal folder is the fallback. The data
// package and the achievements come inside the app's package (the APK, under assets/game/)
// and are unpacked there on the first launch (bundle.cpp).
#ifdef __ANDROID__

#include <jni.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

#include <string>

#include <ntr/bundle.h>
#include <ntr/runtime.h>

#include "runtime.h"

namespace ntr {

std::string android_files_dir() {
    static const std::string dir = [] {
        const char* path = nullptr;
        if (SDL_GetAndroidExternalStorageState() & SDL_ANDROID_EXTERNAL_STORAGE_WRITE)
            path = SDL_GetAndroidExternalStoragePath();
        if (!path) path = SDL_GetAndroidInternalStoragePath();
        std::string out = path ? path : ".";
        if (out.back() != '/') out += '/';
        return out;
    }();
    return dir;
}

// The installed APK (Context.getPackageCodePath()), through JNI.
std::string android_package_path() {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return "";
    std::string out;
    jclass cls = env->GetObjectClass(activity);
    jmethodID method = env->GetMethodID(cls, "getPackageCodePath", "()Ljava/lang/String;");
    if (method) {
        auto path = static_cast<jstring>(env->CallObjectMethod(activity, method));
        if (path) {
            const char* chars = env->GetStringUTFChars(path, nullptr);
            out = chars ? chars : "";
            env->ReleaseStringUTFChars(path, chars);
            env->DeleteLocalRef(path);
        }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return out;
}

void host_unpack_bundle() {
    const std::string apk = android_package_path();
    if (apk.empty()) {
        NTR_LOG("[android] the app's package was not found\n");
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

}  // namespace ntr

#else

namespace ntr {
void host_unpack_bundle() {}
}  // namespace ntr

#endif  // __ANDROID__
