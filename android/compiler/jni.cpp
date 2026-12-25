// What the app calls (PhonePreparer.java): prepare.h, for Java.
#include "prepare.h"

#include <cstring>

#include <jni.h>

namespace {

struct Listener {
    JNIEnv *env;
    jobject object;
    jmethodID progress;
};

int tell(void *user, int step, int done) {
    auto *l = static_cast<Listener *>(user);
    const jboolean go_on = l->env->CallBooleanMethod(l->object, l->progress, step, done);
    // An exception stops everything, and Java gets it when this call returns.
    return l->env->ExceptionCheck() || !go_on;
}

}  // namespace

// `message` receives UTF-8, ended by a zero.
extern "C" JNIEXPORT jint JNICALL Java_io_github_nassct_ierecomp_PhonePreparer_prepare(
    JNIEnv *env, jclass, jstring pack, jint cartridge, jstring work, jint jobs, jobject listener, jbyteArray message) {
    const jmethodID progress = env->GetMethodID(env->GetObjectClass(listener), "onProgress", "(II)Z");
    if (!progress) return IE_FAILED;
    const char *pack_path = env->GetStringUTFChars(pack, nullptr);
    const char *work_path = pack_path ? env->GetStringUTFChars(work, nullptr) : nullptr;
    int code = IE_FAILED;
    if (work_path) {
        Listener user{env, listener, progress};
        const IePrepare what{pack_path, nullptr, cartridge, work_path, jobs, tell, &user};
        char said[4096] = "";
        code = ie_prepare(&what, said, sizeof said);
        if (!env->ExceptionCheck()) {
            const jsize room = env->GetArrayLength(message), size = jsize(std::strlen(said)) + 1;
            env->SetByteArrayRegion(message, 0, size < room ? size : room, reinterpret_cast<const jbyte *>(said));
        }
        env->ReleaseStringUTFChars(work, work_path);
    }
    if (pack_path) env->ReleaseStringUTFChars(pack, pack_path);
    return code;
}
