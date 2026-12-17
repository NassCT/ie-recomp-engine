#pragma once

// A small stand-in for std::format, for the recompiler's generated code: only text and integers,
// with "{}", "{N}", "{:x}", "{:0Wx}" and the "{{" / "}}" escapes. std::format cannot be used in
// a kit for macOS 11: Apple's libc++ marks it unavailable before macOS 13.3 (its formatter for
// floating-point numbers needs std::to_chars, which older macOS does not have), even when no
// number is a float. Same output as std::format for what it accepts.

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace xlat {

namespace text_format_detail {

inline std::string piece(std::string_view s, std::string_view spec) {
    if (!spec.empty()) throw std::logic_error("text_format: no spec for text");
    return std::string(s);
}

template <std::integral T>
std::string piece(T v, std::string_view spec) {
    if constexpr (std::same_as<T, bool>) {
        if (!spec.empty()) throw std::logic_error("text_format: no spec for bool");
        return v ? "true" : "false";
    } else if constexpr (std::same_as<T, char>) {
        if (!spec.empty()) throw std::logic_error("text_format: no spec for char");
        return std::string(1, v);
    } else {
        // Optional '0' fill, width, then 'd' (or nothing), 'x' or 'X'.
        constexpr size_t kMaxWidth = 1024;
        bool zero = false;
        size_t width = 0;
        size_t k = 0;
        if (k < spec.size() && spec[k] == '0') { zero = true; k++; }
        while (k < spec.size() && spec[k] >= '0' && spec[k] <= '9') {
            width = width * 10 + size_t(spec[k++] - '0');
            if (width > kMaxWidth) throw std::logic_error("text_format: width too large");
        }
        int base = 10;
        bool upper = false;
        if (k < spec.size()) {
            if (spec[k] == 'x') base = 16;
            else if (spec[k] == 'X') { base = 16; upper = true; }
            else if (spec[k] != 'd') throw std::logic_error("text_format: unsupported spec");
            k++;
        }
        if (k != spec.size()) throw std::logic_error("text_format: unsupported spec");

        bool negative = false;
        unsigned long long u;
        if constexpr (std::is_signed_v<T>) {
            negative = v < 0;
            u = negative ? 0ull - static_cast<unsigned long long>(v) : static_cast<unsigned long long>(v);
        } else {
            u = static_cast<unsigned long long>(v);
        }
        const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
        char buf[32];
        size_t pos = sizeof(buf);
        do {
            buf[--pos] = digits[u % unsigned(base)];
            u /= unsigned(base);
        } while (u);
        std::string_view d(buf + pos, sizeof(buf) - pos);
        std::string sign = negative ? "-" : "";
        size_t len = sign.size() + d.size();
        if (len >= width) return sign + std::string(d);
        if (zero) return sign + std::string(width - len, '0') + std::string(d);
        return std::string(width - len, ' ') + sign + std::string(d);  // right-aligned, as std::format does
    }
}

}  // namespace text_format_detail

template <class... A>
std::string fmt(std::string_view f, const A&... args) {
    std::string out;
    out.reserve(f.size() + 16 * sizeof...(A));
    size_t next = 0;
    for (size_t i = 0; i < f.size(); i++) {
        char ch = f[i];
        if (ch == '}') {
            if (i + 1 < f.size() && f[i + 1] == '}') { out += '}'; i++; continue; }
            throw std::logic_error("text_format: lone '}'");
        }
        if (ch != '{') { out += ch; continue; }
        if (i + 1 < f.size() && f[i + 1] == '{') { out += '{'; i++; continue; }
        size_t end = f.find('}', i);
        if (end == std::string_view::npos) throw std::logic_error("text_format: unclosed '{'");
        std::string_view field = f.substr(i + 1, end - i - 1);
        size_t colon = field.find(':');
        std::string_view id = field.substr(0, colon);
        std::string_view spec = colon == std::string_view::npos ? std::string_view() : field.substr(colon + 1);
        size_t index = 0;
        if (id.empty()) {
            index = next++;
        } else {
            for (char c : id) {
                if (c < '0' || c > '9') throw std::logic_error("text_format: invalid argument index");
                if (index > sizeof...(A)) throw std::logic_error("text_format: argument index out of range");
                index = index * 10 + size_t(c - '0');
            }
        }
        if (index >= sizeof...(A)) throw std::logic_error("text_format: missing argument");
        size_t k = 0;
        ((k++ == index ? (out += text_format_detail::piece(args, spec), 0) : 0), ...);
        i = end;
    }
    return out;
}

}  // namespace xlat
