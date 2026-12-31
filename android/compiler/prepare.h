// A game prepared on the phone, from the player's cartridge file to a module ready to install, in
// one call (roadmap 2.7.e, decision 0015). Called inside the process of compiler.h, whose rules
// apply.
#pragma once
#include "compiler.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    IE_DONE = 0,
    IE_FAILED = 1,             // the message says why
    IE_STOPPED = 2,            // progress asked for it; the next call goes on from there
    IE_UNKNOWN_CARTRIDGE = 3,  // not a cartridge of this pack's game, or a modified one
    IE_NO_ROOM = 4,            // the message is the number of MiB to free
    // Code 5 is reserved for the application’s incompatible kit result.
    IE_LOCAL_FILE_REQUIRED = 6,  // the document provider supplied a stream, not a seekable file
};

enum { IE_STEP_READ, IE_STEP_TRANSLATE, IE_STEP_COMPILE, IE_STEP_LINK, IE_STEP_FINISH };

typedef struct {
    const char *pack;       // the unpacked folder of tools/phone.py pack
    const char *cartridge;  // the .nds file, or null: then an open file, which stays the caller's
    int cartridge_fd;
    // A folder for this game only. When the call returns IE_DONE, the module is
    // <work>/module-<its id>, to be moved elsewhere; the rest is for the next call.
    const char *work;
    int jobs;  // files compiled at once
    // Called on the caller's thread, several times a second: the step and how much of it is done,
    // out of 1000. Anything but 0 stops soon after, once the files being compiled are done.
    int (*progress)(void *user, int step, int done);
    void *user;
} IePrepare;

// After IE_DONE or a failure of the link, start a new process for the next game.
__attribute__((visibility("default")))
int ie_prepare(const IePrepare *what, char *message, size_t size);

// Optional measured compile-stage detail, on the same caller thread.
// attempt=1 initially, 2 when a failed link triggers one fresh-object retry.
// Counts include ONLY successful/fully validated reused objects; source bytes
// are the size of the associated completed C files, not a time estimate.
// Like progress, nonzero requests cancellation. The original IePrepare layout
// and ie_prepare export remain unchanged for older callers.
typedef int (*IeCompileProgress)(void *user, int attempt,
                                 uint64_t completed, uint64_t total, uint64_t reused,
                                 uint64_t source_bytes_done, uint64_t source_bytes_total);
__attribute__((visibility("default")))
int ie_prepare_measured(const IePrepare *what, IeCompileProgress measured,
                        char *message, size_t size);


#ifdef __cplusplus
}
#endif
