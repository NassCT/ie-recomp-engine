#include "compiler.h"

#include "clang/CodeGen/CodeGenAction.h"
#include "clang/Driver/Compilation.h"
#include "clang/Driver/Driver.h"
#include "clang/Driver/Tool.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Frontend/CompilerInvocation.h"
#include "clang/Frontend/TextDiagnosticPrinter.h"
#include "lld/Common/Driver.h"
#include "llvm/Support/CrashRecoveryContext.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Support/VirtualFileSystem.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/TargetParser/Host.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <unistd.h>

LLD_HAS_DRIVER(elf)

namespace {

// Where the call running on this thread tells what went wrong.
thread_local llvm::raw_ostream *t_said = nullptr;

void prepare() {
    static std::once_flag once;
    std::call_once(once, [] {
        LLVMInitializeAArch64TargetInfo();
        LLVMInitializeAArch64Target();
        LLVMInitializeAArch64TargetMC();
        LLVMInitializeAArch64AsmPrinter();
        LLVMInitializeAArch64AsmParser();
        llvm::CrashRecoveryContext::Enable();
        // LLVM ends the program on an error it cannot return (a full disk). Here that would be
        // the app: go back to the call instead, with the reason.
        llvm::install_fatal_error_handler([](void *, const char *reason, bool) {
            if (t_said) *t_said << reason << '\n';
            if (auto *guard = llvm::CrashRecoveryContext::GetCurrent()) guard->HandleExit(1);
        });
    });
}

// Clang expects the main thread's stack; an app's other threads have an eighth of it.
constexpr unsigned kStack = 8u << 20;

void tell(const std::string &text, char *message, size_t size) {
    if (!message || !size) return;
    // Always readable text: a damaged file's names come here as they are, and Java refuses them.
    std::string clean = llvm::json::fixUTF8(text.substr(0, size / 3));
    size_t n = std::min(clean.size(), size - 1);
    std::memcpy(message, clean.data(), n);
    message[n] = 0;
}

std::vector<const char *> named(const char *name, const char *const *args, int count) {
    std::vector<const char *> all{name};
    all.insert(all.end(), args, args + count);
    return all;
}

bool write_whole(llvm::StringRef data, const std::string &path, llvm::raw_ostream &said) {
    const std::string part = path + ".part";
    FILE *f = std::fopen(part.c_str(), "wb");
    bool ok = f && std::fwrite(data.data(), 1, data.size(), f) == data.size();
    // On the disk before it has its name: a phone may run out of battery half-way through a game.
    ok = ok && std::fflush(f) == 0 && fsync(fileno(f)) == 0;
    int why = errno;
    if (f && std::fclose(f) != 0 && ok) {
        ok = false;
        why = errno;
    }
    if (ok && std::rename(part.c_str(), path.c_str()) != 0) {
        ok = false;
        why = errno;
    }
    if (!ok) {
        std::remove(part.c_str());
        said << path << ": " << std::strerror(why) << '\n';
    }
    return ok;
}

bool compile(llvm::ArrayRef<const char *> args, llvm::raw_ostream &said) {
    auto files = llvm::vfs::getRealFileSystem();
    clang::DiagnosticOptions shown;
    auto printer = [&] { return new clang::TextDiagnosticPrinter(said, shown); };

    // Like the clang command: its driver turns the arguments into those of the real compiler.
    auto noticed = clang::CompilerInstance::createDiagnostics(*files, shown, printer());
    clang::driver::Driver driver(args[0], llvm::sys::getDefaultTargetTriple(), *noticed, "clang", files);
    driver.setCheckInputsExist(false);
    std::unique_ptr<clang::driver::Compilation> plan(driver.BuildCompilation(args));
    if (!plan || noticed->hasErrorOccurred()) return false;
    const auto &jobs = plan->getJobs();
    if (jobs.size() != 1 || llvm::StringRef(jobs.begin()->getCreator().getName()) != "clang") {
        said << "one C file to one object only\n";
        return false;
    }
    auto what = std::make_shared<clang::CompilerInvocation>();
    if (!clang::CompilerInvocation::CreateFromArgs(*what, jobs.begin()->getArguments(), *noticed, args[0]))
        return false;
    // A command that ends may leave its memory to the system; the app goes on to the next file.
    what->getFrontendOpts().DisableFree = false;
    what->getCodeGenOpts().DisableFree = false;

    clang::CompilerInstance compiler(what);
    compiler.createDiagnostics(*files, printer());
    // In memory first: LLVM's own temporary files are all removed when one compilation crashes,
    // those of the other threads too.
    llvm::SmallVector<char, 0> made;
    compiler.setOutputStream(std::make_unique<llvm::raw_svector_ostream>(made));
    const std::string out = compiler.getFrontendOpts().OutputFile;
    clang::EmitObjAction object;
    if (!compiler.ExecuteAction(object) || compiler.getDiagnostics().hasErrorOccurred()) return false;
    return write_whole(llvm::StringRef(made.data(), made.size()), out, said);
}

}  // namespace

int ie_cc_compile(const char *const *args, int count, char *message, size_t size) {
    prepare();
    std::string text;
    llvm::raw_string_ostream said(text);
    bool done = false;
    llvm::CrashRecoveryContext guard;
    if (!guard.RunSafelyOnThread([&] {
            t_said = &said;
            done = compile(named("clang", args, count), said);
        }, kStack)) {
        said << "the compiler crashed\n";
        done = false;
    }
    tell(said.str(), message, size);
    return done ? 0 : 1;
}

int ie_cc_link(const char *const *args, int count, char *message, size_t size) {
    prepare();
    std::string text;
    llvm::raw_string_ostream said(text);
    std::vector<const char *> all = named("ld.lld", args, count);
    // One thread: LLD ends the program when an error comes from another. Not through a mapped
    // file, where a full disk is a crash (LLVM 21 has this option upside down: this one means
    // "in memory, then written").
    all.insert(all.end(), {"--threads=1", "--mmap-output-file"});
    lld::Result result{1, false};
    llvm::CrashRecoveryContext guard;
    bool returned = guard.RunSafelyOnThread([&] {
        t_said = &said;
        result = lld::lldMain(all, said, said, {{lld::Gnu, &lld::elf::link}});
    }, kStack);
    if (!returned) said << "the linker crashed\n";
    tell(said.str(), message, size);
    return !returned || !result.canRunAgain ? 2 : result.retCode ? 1 : 0;
}

#ifndef IE_CC_ID
#define IE_CC_ID ""
#endif
const char *ie_cc_id(void) { return IE_CC_ID; }
