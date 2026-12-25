/* What every Android library starts with, in place of the NDK's crtbegin_so.o: a phone links the
   game from our pack alone (tools/phone.py), without a file of the NDK. */
extern void *__dso_handle __attribute__((visibility("hidden")));
void *__dso_handle = &__dso_handle;

extern void __cxa_finalize(void *);
extern int __cxa_atexit(void (*)(void *), void *, void *);

/* Unloading the library runs its destructors and forgets its handlers. */
__attribute__((destructor)) static void on_unload(void) { __cxa_finalize(&__dso_handle); }

/* Last of all: no thread may come back here, when it ends, for its C++ exceptions' data. */
extern void __emutls_unregister_key(void) __attribute__((weak, visibility("hidden")));
#pragma clang diagnostic ignored "-Wprio-ctor-dtor"
__attribute__((destructor(0))) static void on_unload_late(void) {
    if (__emutls_unregister_key) __emutls_unregister_key();
}

static void call(void *f) { ((void (*)(void))f)(); }
/* The libc's own atexit() is for programs: a library's handlers must go with it. */
__attribute__((visibility("hidden"))) int atexit(void (*f)(void)) { return __cxa_atexit(call, (void *)f, &__dso_handle); }
