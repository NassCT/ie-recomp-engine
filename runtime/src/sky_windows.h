// The pictures of IE1's and IE2's towns that are window glass: what may light up at night (sky.h). By the hash of their
// texels, which NTR_TEXTURE_DUMP writes in the name of the files: each was looked at, among all those of the outdoor
// places. By color alone, blue signs, steel, roofs, the sea and the sky would light up too. A picture that is not here,
// a translated one for instance, stays dark.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace ntr::sky {

inline constexpr std::array<uint64_t, 42> kWindows = {
    0x04f2b273c013c5baull, 0x064e9fc4c6e9dc6eull, 0x26dc61eec64d4298ull, 0x2cc9a4a7cb8f3343ull, 0x3053a5a9c0700e6aull,
    0x354b82adae4632caull, 0x3f9cdec1366766c4ull, 0x441746022139e29bull, 0x52d9da00cc5c82dbull, 0x538d346d2dac2faaull,
    0x53eb16065a83f75bull, 0x59dbb7228b0cb111ull, 0x5aa2d842315b9dadull, 0x5ce5199cc10f6a43ull, 0x5e92b21a237c4db4ull,
    0x6d39ef034f0bebd4ull, 0x757a07b349f8eec8ull, 0x7e6d1b6893b79a8eull, 0x7ec1b0f0c763d5d3ull, 0x80e0cdaa1bdd9ac5ull,
    0x891b935148e6cedcull, 0x929f92385482c37dull, 0x953b425e1389acfaull, 0x9c967962b2bcb48full, 0xa04bf3555b8db99full,
    0xa17bc889c82021d9ull, 0xa7778704e6c6493aull, 0xa78ba119335532c1ull, 0xad76b5bf7dc7f1ddull, 0xaec9b786f1ca1c32ull,
    0xb5c82968861c067cull, 0xb7506ef8e3443b77ull, 0xbe2fa78a14943448ull, 0xccea4b8c7ba0fc14ull, 0xcf667dfa81e95dacull,
    0xd0242a793308c524ull, 0xd0ba1d7a87d30f3aull, 0xdb042fd9193bdd04ull, 0xe18707cad3beada6ull, 0xe1f08f7bb075769full,
    0xe7657d815c8270f3ull, 0xff76ecb1298f0b74ull,
};
inline bool window_picture(uint64_t hash) { return std::binary_search(kWindows.begin(), kWindows.end(), hash); }

}  // namespace ntr::sky
