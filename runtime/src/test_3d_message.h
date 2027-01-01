// What the 3D test puts in the clipboard (host_native3d.cpp): its result as one message of Discord, 2,000 characters at most, in a
// block of code so that its columns stay in line. The file has all of it.
#pragma once

#include <string>
#include <string_view>

namespace ntr {

inline constexpr size_t kLongest3dMessage = 1900;

// `summary`: the line to read first. `result`: the lines of this test.
inline std::string test_3d_message(std::string_view summary, std::string_view result) {
    std::string out = "```\n";
    out.append(summary.substr(0, 400)) += '\n';
    while (!result.empty()) {
        const size_t end = result.find('\n');
        std::string line(result.substr(0, end));
        result.remove_prefix(end == std::string_view::npos ? result.size() : end + 1);
        if (line.empty() || line.starts_with("  screen ")) continue;  // the pictures that differ, one by one
        for (char& c : line)
            if (c == '`') c = '\'';  // the name of a driver does not end the block
        if (out.size() + line.size() + 1 + 3 > kLongest3dMessage) break;
        out += line + '\n';
    }
    return out + "```";
}

}  // namespace ntr
