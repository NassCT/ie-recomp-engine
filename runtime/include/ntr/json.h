// Minimal JSON value with a parser and a writer, enough for the project's own files
// (achievement definitions and per-save achievement state). Object members stay in the
// order they were read or added, so rewriting a file preserves its layout.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace ntr {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), bool_(b) {}
    Json(double n) : type_(Type::Number), number_(n) {}
    Json(int n) : type_(Type::Number), number_(n) {}
    Json(const char* s) : type_(Type::String), string_(s) {}
    Json(std::string s) : type_(Type::String), string_(std::move(s)) {}
    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_object() const { return type_ == Type::Object; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_string() const { return type_ == Type::String; }

    // Typed accessors; a value of any other type yields `fallback`.
    bool as_bool(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
    double as_number(double fallback = 0) const { return type_ == Type::Number ? number_ : fallback; }
    const std::string& as_string() const;  // empty string for a non-string

    // Array access; items() is empty for a non-array.
    const std::vector<Json>& items() const { return items_; }
    void push(Json value);

    // Object access. get() returns a null value for a missing key or a non-object; set()
    // overwrites an existing key in place or appends a new one.
    const std::vector<std::pair<std::string, Json>>& members() const { return members_; }
    const Json& get(const std::string& key) const;
    void set(const std::string& key, Json value);

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Json> items_;
    std::vector<std::pair<std::string, Json>> members_;
};

// Parses `text` into `out`. On a syntax error returns false with a message such as
// "line 3: expected ':'".
bool json_parse(const std::string& text, Json& out, std::string& error);
// Serializes with two-space indentation, UTF-8 left untouched, and a trailing newline.
std::string json_write(const Json& value);
// Serializes on one line with no extra whitespace or trailing newline (line-framed IPC).
std::string json_write_compact(const Json& value);

}  // namespace ntr
