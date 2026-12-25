#include "to_c.h"

#include <cctype>
#include <stdexcept>
#include <string_view>

namespace xlat {

namespace {

bool word_char(char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; }

// `out` ends with "if (condition) ": puts the condition in NTR_UNLIKELY.
void wrap_condition(std::string& out) {
    size_t end = out.find_last_not_of(' ');
    if (end == std::string::npos || out[end] != ')') throw std::logic_error("to_c: [[unlikely]] without a condition");
    int depth = 0;
    for (size_t k = end + 1; k-- > 0;) {
        if (out[k] == ')') depth++;
        else if (out[k] == '(' && --depth == 0) {
            if (k < 3 || out.compare(k - 3, 3, "if ") != 0) break;
            out.insert(end, ")");
            out.insert(k + 1, "NTR_UNLIKELY(");
            return;
        }
    }
    throw std::logic_error("to_c: [[unlikely]] is not after an if");
}

}  // namespace

std::string to_c(const std::string& cpp, std::set<std::string>& names, std::set<std::string>& hooks) {
    const std::string_view in = cpp;
    std::string out;
    out.reserve(in.size() + in.size() / 8);
    auto at = [&](size_t i, std::string_view text) { return in.substr(i, text.size()) == text; };
    bool qualified = false;  // the name comes after "ntr::"
    for (size_t i = 0; i < in.size();) {
        size_t end = i + 1;
        if (at(i, "/*") || at(i, "//")) {
            const std::string_view close = in[i + 1] == '*' ? "*/" : "\n";
            end = in.find(close, i + 2);
            end = end == std::string_view::npos ? in.size() : end + close.size();
        } else if (in[i] == '"') {
            while (end < in.size() && in[end] != '"') end += in[end] == '\\' ? 2 : 1;
            end++;
        } else if (at(i, "[[unlikely]] ")) {
            i += std::string_view("[[unlikely]] ").size();
            if (!at(i, "default:")) wrap_condition(out);
            continue;
        } else if (at(i, "using namespace ntr;")) {
            i += std::string_view("using namespace ntr;").size();
            continue;
        } else if (word_char(in[i])) {
            while (end < in.size() && word_char(in[end])) end++;
            const std::string_view word = in.substr(i, end - i);
            if (word == "ntr" && at(end, "::")) {
                i = end + 2;
                qualified = true;
                continue;
            }
            out += word;
            const bool member = i > 0 && in[i - 1] == '.';
            if (word == "c" && !member && at(end, ".")) {
                out += "->";
                end++;
            } else if (word == "Cpu" && at(end, "&")) {
                out += "*";
                end++;
            } else if (!member && !std::isdigit(static_cast<unsigned char>(word[0]))) {
                (qualified && word.substr(0, 4) == "hle_" ? hooks : names).emplace(word);
            }
            qualified = false;
            i = end;
            continue;
        }
        out += in.substr(i, end - i);
        i = end;
    }
    return out;
}

}  // namespace xlat
