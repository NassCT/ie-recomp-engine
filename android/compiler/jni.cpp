// What the app calls (PhonePreparer.java): prepare.h, for Java.
#include "prepare.h"

#include <cstring>
#include <limits>

#include <jni.h>

namespace {

struct Listener {
    JNIEnv *env;
    jobject object;
    jmethodID progress;
    jmethodID measured;
};

int tell(void *user, int step, int done) {
    auto *l = static_cast<Listener *>(user);
    const jboolean go_on = l->env->CallBooleanMethod(l->object, l->progress, step, done);
    // An exception stops everything, and Java gets it when this call returns.
    return l->env->ExceptionCheck() || !go_on;
}

int measured(void *user, int attempt, uint64_t completed, uint64_t total, uint64_t reused,
             uint64_t bytes_done, uint64_t bytes_total) {
    auto *l = static_cast<Listener *>(user);
    if (!l->measured) return 0;
    if (total > uint64_t(std::numeric_limits<jint>::max()) ||
        bytes_total > uint64_t(std::numeric_limits<jlong>::max())) return 0;
    const jboolean go_on = l->env->CallBooleanMethod(l->object, l->measured,
        jint(attempt), jint(completed), jint(total), jint(reused), jlong(bytes_done),
        jlong(bytes_total), jboolean(JNI_TRUE)); // DS cache validates full source/object hashes
    return l->env->ExceptionCheck() || !go_on;
}

}  // namespace

// `message` receives UTF-8, ended by a zero.
extern "C" JNIEXPORT jint JNICALL Java_io_github_nassct_ierecomp_PhonePreparer_prepare(
    JNIEnv *env, jclass, jstring pack, jint cartridge, jstring work, jint jobs, jobject listener, jbyteArray message) {
    const jclass type = env->GetObjectClass(listener);
    const jmethodID progress = env->GetMethodID(type, "onProgress", "(II)Z");
    if (!progress) return IE_FAILED;
    const jmethodID detail = env->GetMethodID(type, "onCompileProgress", "(IIIIJJZ)Z");
    if (!detail && env->ExceptionCheck()) {
        // Only a missing optional method is expected on an older app.
        jthrowable error = env->ExceptionOccurred();
        env->ExceptionClear();
        const jclass missing = env->FindClass("java/lang/NoSuchMethodError");
        if (!missing || !env->IsInstanceOf(error, missing)) {
            if (!env->ExceptionCheck()) env->Throw(error);
            return IE_FAILED;
        }
        env->DeleteLocalRef(error);
        env->DeleteLocalRef(missing);
    }
    const char *pack_path = env->GetStringUTFChars(pack, nullptr);
    const char *work_path = pack_path ? env->GetStringUTFChars(work, nullptr) : nullptr;
    int code = IE_FAILED;
    if (work_path) {
        Listener user{env, listener, progress, detail};
        const IePrepare what{pack_path, nullptr, cartridge, work_path, jobs, tell, &user};
        char said[4096] = "";
        code = ie_prepare_measured(&what, detail ? measured : nullptr, said, sizeof said);
        if (!env->ExceptionCheck()) {
            const jsize room = env->GetArrayLength(message), size = jsize(std::strlen(said)) + 1;
            env->SetByteArrayRegion(message, 0, size < room ? size : room, reinterpret_cast<const jbyte *>(said));
        }
        env->ReleaseStringUTFChars(work, work_path);
    }
    if (pack_path) env->ReleaseStringUTFChars(pack, pack_path);
    return code;
}
