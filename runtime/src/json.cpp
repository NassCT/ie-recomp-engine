// JSON reading and writing for the project's own files (see ntr/json.h).
#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <ntr/json.h>

namespace ntr {

// --- Json value accessors ---------------------------------------------------------------

const std::string& Json::as_string() const {
    static const std::string kNoString;
    if (type_ != Type::String) return kNoString;
    return string_;
}

void Json::push(Json value) {
    if (!is_array()) *this = array();
    items_.push_back(std::move(value));
}

const Json& Json::get(const std::string& key) const {
    static const Json kMissing;
    for (const auto& [name, member] : members_) {
        if (name == key) return member;
    }
    return kMissing;
}

void Json::set(const std::string& key, Json value) {
    if (!is_object()) *this = object();
    for (auto& [name, member] : members_) {
        if (name != key) continue;
        member = std::move(value);
        return;
    }
    members_.emplace_back(key, std::move(value));
}

namespace {

constexpr int kMaxDepth = 64;

bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Appends code point `cp` as UTF-8. Values past U+10FFFF are not rejected; their lead
// byte is simply truncated to 8 bits.
void append_utf8(std::string& dst, uint32_t cp) {
    if (cp < 0x80) {
        dst.push_back(char(cp));
        return;
    }
    if (cp < 0x800) {
        dst.push_back(char(0xC0 | (cp >> 6)));
    } else if (cp < 0x10000) {
        dst.push_back(char(0xE0 | (cp >> 12)));
        dst.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
    } else {
        dst.push_back(char(0xF0 | (cp >> 18)));
        dst.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
        dst.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
    }
    dst.push_back(char(0x80 | (cp & 0x3F)));
}

// Recursive-descent reader. Errors carry the line of the cursor when they are raised;
// only the first one is kept.
class Reader {
public:
    explicit Reader(const std::string& src) : src_(src) {
        static const char kBom[] = "\xEF\xBB\xBF";  // left by some Windows editors
        if (src_.compare(0, 3, kBom) == 0) pos_ = 3;
    }

    bool document(Json& result, std::string& message) {
        Json root;
        bool good = parse_value(root, 0);
        if (good) {
            skip_blanks();
            if (pos_ != src_.size()) good = error("text after the value");
        }
        if (!good) {
            message = message_;
            return false;
        }
        result = std::move(root);
        return true;
    }

private:
    const std::string& src_;
    size_t pos_ = 0;
    std::string message_;

    bool at_end() const { return pos_ >= src_.size(); }
    bool next_is(char c) const { return pos_ < src_.size() && src_[pos_] == c; }

    bool error(const char* what) {
        if (!message_.empty()) return false;
        int line = 1;
        for (size_t i = 0; i < pos_ && i < src_.size(); i++) {
            if (src_[i] == '\n') line++;
        }
        message_ = "line " + std::to_string(line) + ": " + what;
        return false;
    }

    void skip_blanks() {
        while (pos_ < src_.size() && is_blank(src_[pos_])) pos_++;
    }

    bool accept(const char* word) {
        const size_t len = std::char_traits<char>::length(word);
        if (src_.compare(pos_, len, word) != 0) return false;
        pos_ += len;
        return true;
    }

    // Four hex digits after "\u". The cursor moves past each digit before it is checked.
    bool parse_hex4(uint32_t& unit) {
        if (pos_ + 4 > src_.size()) return error("bad \\u escape");
        unit = 0;
        for (int n = 0; n < 4; n++) {
            const int digit = hex_digit(src_[pos_++]);
            if (digit < 0) return error("bad \\u escape");
            unit = (unit << 4) | uint32_t(digit);
        }
        return true;
    }

    // Called with the cursor on the opening quote.
    bool parse_string(std::string& text) {
        pos_++;
        while (!at_end()) {
            const char ch = src_[pos_++];
            if (ch == '"') return true;
            if (uint8_t(ch) < 0x20) return error("control character in a string");
            if (ch != '\\') {
                text.push_back(ch);
                continue;
            }
            if (at_end()) break;
            const char esc = src_[pos_++];
            switch (esc) {
                case '"':
                case '\\':
                case '/': text.push_back(esc); break;
                case 'b': text.push_back('\b'); break;
                case 'f': text.push_back('\f'); break;
                case 'n': text.push_back('\n'); break;
                case 'r': text.push_back('\r'); break;
                case 't': text.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parse_hex4(cp)) return false;
                    // Surrogate pairs must consist of a high surrogate (D800..DBFF) followed
                    // by a low surrogate (DC00..DFFF); unpaired surrogates are rejected.
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (!accept("\\u")) return error("unpaired high surrogate");
                        uint32_t low = 0;
                        if (!parse_hex4(low)) return false;
                        if (low < 0xDC00 || low > 0xDFFF) return error("bad surrogate pair");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return error("unpaired low surrogate");
                    }
                    append_utf8(text, cp);
                    break;
                }
                default: return error("bad escape in a string");
            }
        }
        return error("unterminated string");
    }

    // RFC 8259 number grammar, parsed independently of the active C locale.
    bool parse_number(Json& result) {
        size_t p = pos_;
        if (p < src_.size() && src_[p] == '-') p++;
        if (p >= src_.size() || src_[p] < '0' || src_[p] > '9') return error("bad number");
        if (src_[p] == '0') {
            p++;
        } else {
            while (p < src_.size() && src_[p] >= '0' && src_[p] <= '9') p++;
        }
        size_t dot = std::string::npos;
        if (p < src_.size() && src_[p] == '.') {
            dot = p - pos_;
            p++;
            if (p >= src_.size() || src_[p] < '0' || src_[p] > '9') return error("bad number");
            while (p < src_.size() && src_[p] >= '0' && src_[p] <= '9') p++;
        }
        if (p < src_.size() && (src_[p] == 'e' || src_[p] == 'E')) {
            p++;
            if (p < src_.size() && (src_[p] == '+' || src_[p] == '-')) p++;
            if (p >= src_.size() || src_[p] < '0' || src_[p] > '9') return error("bad number");
            while (p < src_.size() && src_[p] >= '0' && src_[p] <= '9') p++;
        }
        double number = 0.0;
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
        const auto res = std::from_chars(src_.data() + pos_, src_.data() + p, number);
        if (res.ec != std::errc{} || res.ptr != src_.data() + p || !std::isfinite(number)) return error("bad number");
#else
        std::string token(src_, pos_, p - pos_);
        if (dot != std::string::npos) {
            const char* dp = std::localeconv()->decimal_point;
            if (dp && dp[0] && (dp[0] != '.' || dp[1] != '\0')) token.replace(dot, 1, dp);
        }
        char* last = nullptr;
        number = std::strtod(token.c_str(), &last);
        if (last != token.c_str() + token.size() || !std::isfinite(number)) return error("bad number");
#endif
        (void)dot;
        pos_ = p;
        result = Json(number);
        return true;
    }

    bool parse_object(Json& result, int depth) {
        pos_++;
        result = Json::object();
        skip_blanks();
        if (next_is('}')) {
            pos_++;
            return true;
        }
        while (true) {
            skip_blanks();
            if (!next_is('"')) return error("expected a key");
            std::string key;
            if (!parse_string(key)) return false;
            skip_blanks();
            if (!next_is(':')) return error("expected ':'");
            pos_++;
            Json member;
            if (!parse_value(member, depth + 1)) return false;
            result.set(key, std::move(member));
            skip_blanks();
            if (next_is(',')) {
                pos_++;
            } else if (next_is('}')) {
                pos_++;
                return true;
            } else {
                return error("expected ',' or '}'");
            }
        }
    }

    bool parse_array(Json& result, int depth) {
        pos_++;
        result = Json::array();
        skip_blanks();
        if (next_is(']')) {
            pos_++;
            return true;
        }
        while (true) {
            Json element;
            if (!parse_value(element, depth + 1)) return false;
            result.push(std::move(element));
            skip_blanks();
            if (next_is(',')) {
                pos_++;
            } else if (next_is(']')) {
                pos_++;
                return true;
            } else {
                return error("expected ',' or ']'");
            }
        }
    }

    bool parse_value(Json& result, int depth) {
        if (depth > kMaxDepth) return error("nested too deep");
        skip_blanks();
        if (at_end()) return error("expected a value");
        const char lead = src_[pos_];
        switch (lead) {
            case '{': return parse_object(result, depth);
            case '[': return parse_array(result, depth);
            case '"': {
                std::string text;
                if (!parse_string(text)) return false;
                result = Json(std::move(text));
                return true;
            }
            default: break;
        }
        if (accept("true")) {
            result = Json(true);
            return true;
        }
        if (accept("false")) {
            result = Json(false);
            return true;
        }
        if (accept("null")) {
            result = Json();
            return true;
        }
        if (lead == '-' || (lead >= '0' && lead <= '9')) return parse_number(result);
        return error("unexpected character");
    }
};

// --- writer -----------------------------------------------------------------------------

void emit_number(double n, std::string& dst) {
    if (!std::isfinite(n)) {
        dst += "null";
        return;
    }
    char buf[64];
    if (n == std::floor(n) && std::fabs(n) < 1e15) {
        const int64_t whole = (n == 0.0) ? 0 : int64_t(n);
        const auto res = std::to_chars(buf, buf + sizeof buf, whole);
        dst.append(buf, size_t(res.ptr - buf));
        return;
    }
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    const auto res = std::to_chars(buf, buf + sizeof buf, n);
    if (res.ec == std::errc{}) {
        dst.append(buf, size_t(res.ptr - buf));
        return;
    }
#endif
    std::snprintf(buf, sizeof buf, "%.17g", n);  // enough digits to read back exactly
    std::string out(buf);
    const char* dp = std::localeconv()->decimal_point;
    if (dp && dp[0] && (dp[0] != '.' || dp[1] != '\0')) {
        const size_t at = out.find(dp);
        if (at != std::string::npos) out.replace(at, std::strlen(dp), ".");
    }
    dst += out;
}

void emit_string(const std::string& text, std::string& dst) {
    dst.push_back('"');
    for (const char ch : text) {
        switch (ch) {
            case '"': dst += "\\\""; break;
            case '\\': dst += "\\\\"; break;
            case '\n': dst += "\\n"; break;
            case '\r': dst += "\\r"; break;
            case '\t': dst += "\\t"; break;
            default:
                if (uint8_t(ch) >= 0x20) {
                    dst.push_back(ch);
                } else {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", unsigned(uint8_t(ch)));
                    dst += buf;
                }
        }
    }
    dst.push_back('"');
}

void break_line(std::string& dst, int level) {
    dst.push_back('\n');
    dst.append(size_t(level) * 2, ' ');
}

void emit(const Json& node, std::string& dst, int level) {
    switch (node.type()) {
        case Json::Type::Null: dst += "null"; return;
        case Json::Type::Bool: dst += node.as_bool() ? "true" : "false"; return;
        case Json::Type::Number: emit_number(node.as_number(), dst); return;
        case Json::Type::String: emit_string(node.as_string(), dst); return;
        case Json::Type::Array: {
            const auto& list = node.items();
            if (list.empty()) {
                dst += "[]";
                return;
            }
            dst.push_back('[');
            bool first = true;
            for (const Json& element : list) {
                if (!first) dst.push_back(',');
                first = false;
                break_line(dst, level + 1);
                emit(element, dst, level + 1);
            }
            break_line(dst, level);
            dst.push_back(']');
            return;
        }
        case Json::Type::Object: {
            const auto& fields = node.members();
            if (fields.empty()) {
                dst += "{}";
                return;
            }
            dst.push_back('{');
            bool first = true;
            for (const auto& [name, member] : fields) {
                if (!first) dst.push_back(',');
                first = false;
                break_line(dst, level + 1);
                emit_string(name, dst);
                dst += ": ";
                emit(member, dst, level + 1);
            }
            break_line(dst, level);
            dst.push_back('}');
            return;
        }
    }
}

void emit_compact(const Json& node, std::string& dst) {
    switch (node.type()) {
        case Json::Type::Null: dst += "null"; return;
        case Json::Type::Bool: dst += node.as_bool() ? "true" : "false"; return;
        case Json::Type::Number: emit_number(node.as_number(), dst); return;
        case Json::Type::String: emit_string(node.as_string(), dst); return;
        case Json::Type::Array: {
            dst.push_back('[');
            bool first = true;
            for (const Json& element : node.items()) {
                if (!first) dst.push_back(',');
                first = false;
                emit_compact(element, dst);
            }
            dst.push_back(']');
            return;
        }
        case Json::Type::Object: {
            dst.push_back('{');
            bool first = true;
            for (const auto& [name, member] : node.members()) {
                if (!first) dst.push_back(',');
                first = false;
                emit_string(name, dst);
                dst.push_back(':');
                emit_compact(member, dst);
            }
            dst.push_back('}');
            return;
        }
    }
}

}  // namespace

bool json_parse(const std::string& text, Json& out, std::string& error) {
    Reader reader(text);
    return reader.document(out, error);
}

std::string json_write(const Json& value) {
    std::string text;
    emit(value, text, 0);
    text.push_back('\n');
    return text;
}

std::string json_write_compact(const Json& value) {
    std::string text;
    emit_compact(value, text);
    return text;
}

}  // namespace ntr
