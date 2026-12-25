// Rewrites a translated routine (translate.h) from C++ to C, for ntr-recomp --emit-c.
#pragma once

#include <set>
#include <string>

namespace xlat {

// The two languages come from the same text, so they cannot drift apart. The rewrite covers only
// the C++ that translate() writes:
//   ntr::Cpu& c             Cpu* c, and c.r[0] becomes c->r[0]
//   if (x) [[unlikely]] y   if (NTR_UNLIKELY(x)) y
//   ntr:: and "using namespace ntr;" are dropped
// Casts stay as they are: uint32_t(x) is a macro of ntr/guest_c.h.
// Names used by the text are added to `names`, those written ntr::hle_... to `hooks`: a C unit
// declares only what it calls.
std::string to_c(const std::string& cpp, std::set<std::string>& names, std::set<std::string>& hooks);

}  // namespace xlat
