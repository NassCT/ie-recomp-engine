// Files that come inside the Android app (runtime/src/bundle.cpp).
#pragma once

#include <functional>
#include <string>

namespace ntr {

enum class BundleResult { Nothing, UpToDate, Unpacked, Failed };

// Unpacks assets/game/** of the app package `apk_path` (a zip) into `dir`, unless `dir`
// already holds those very files. `progress` gets 0..1; `error` says what failed.
BundleResult unpack_bundle(const std::string& apk_path, const std::string& dir,
                           const std::function<void(double)>& progress, std::string& error);

}  // namespace ntr
