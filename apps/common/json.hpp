#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afp_apps::json {

class Value {
public:
    enum class Type : std::uint8_t { Null = 0, Bool, Number, String, Array, Object };
    using Array = std::vector<Value>;
    struct Member;
    using Object = std::vector<Member>;

    Type type = Type::Null;
    bool boolean = false;

    bool integral = false;
    std::int64_t integer = 0;
    double number = 0.0;
    std::string text;
    Array items;
    Object members;

    Value();
    Value(const Value&);
    Value(Value&&) noexcept;
    Value& operator=(const Value&);
    Value& operator=(Value&&) noexcept;
    ~Value();

    [[nodiscard]] static Value null() { return {}; }
    [[nodiscard]] static Value of(bool value) {
        Value v;
        v.type = Type::Bool;
        v.boolean = value;
        return v;
    }
    [[nodiscard]] static Value of(std::int64_t value) {
        Value v;
        v.type = Type::Number;
        v.integral = true;
        v.integer = value;
        v.number = static_cast<double>(value);
        return v;
    }
    [[nodiscard]] static Value of(int value) { return of(static_cast<std::int64_t>(value)); }
    [[nodiscard]] static Value of(std::uint32_t value) { return of(static_cast<std::int64_t>(value)); }
    [[nodiscard]] static Value of(std::uint64_t value) {
        if (value <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return of(static_cast<std::int64_t>(value));
        }
        return of(static_cast<double>(value));
    }
    [[nodiscard]] static Value of(double value) {
        Value v;
        v.type = Type::Number;
        v.integral = false;
        v.number = value;
        return v;
    }
    [[nodiscard]] static Value str(std::string value) {
        Value v;
        v.type = Type::String;
        v.text = std::move(value);
        return v;
    }
    [[nodiscard]] static Value array() {
        Value v;
        v.type = Type::Array;
        return v;
    }
    [[nodiscard]] static Value object() {
        Value v;
        v.type = Type::Object;
        return v;
    }

    Value& push(Value value) & {
        items.push_back(std::move(value));
        return *this;
    }
    Value& set(std::string key, Value value) &;
    Value push(Value value) && {
        items.push_back(std::move(value));
        return std::move(*this);
    }
    Value set(std::string key, Value value) &&;

    [[nodiscard]] bool is(Type expected) const noexcept { return type == expected; }
    [[nodiscard]] const Value* find(std::string_view key) const noexcept;
    [[nodiscard]] Value* find(std::string_view key) noexcept {
        return const_cast<Value*>(static_cast<const Value*>(this)->find(key));
    }

    [[nodiscard]] std::int64_t as_int() const noexcept {
        if (type != Type::Number) return 0;
        if (integral) return integer;
        if (!(number >= -9.2e18 && number <= 9.2e18)) return 0;
        return static_cast<std::int64_t>(number);
    }
    [[nodiscard]] double as_double() const noexcept { return type == Type::Number ? number : 0.0; }
    [[nodiscard]] bool as_bool() const noexcept {
        return type == Type::Bool ? boolean : type == Type::Number && number != 0.0;
    }
    [[nodiscard]] const std::string& as_string() const noexcept {
        static const std::string empty;
        return type == Type::String ? text : empty;
    }
    [[nodiscard]] const Array& as_array() const noexcept {
        static const Array empty;
        return type == Type::Array ? items : empty;
    }
};

struct Value::Member {
    std::string key;
    Value value;
};

// Define the special members after the vector's element type is complete.
inline Value::Value() = default;
inline Value::Value(const Value&) = default;
inline Value::Value(Value&&) noexcept = default;
inline Value& Value::operator=(const Value&) = default;
inline Value& Value::operator=(Value&&) noexcept = default;
inline Value::~Value() = default;

inline Value& Value::set(std::string key, Value value) & {
    members.emplace_back(std::move(key), std::move(value));
    return *this;
}

inline Value Value::set(std::string key, Value value) && {
    set(std::move(key), std::move(value));
    return std::move(*this);
}

inline const Value* Value::find(std::string_view key) const noexcept {
    if (type != Type::Object) return nullptr;
    for (const auto& [name, value] : members) {
        if (name == key) return &value;
    }
    return nullptr;
}

struct ParseResult {
    bool ok = false;
    std::string error;
    std::size_t offset = 0;
    Value value;
};

namespace detail {

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    bool parse(Value& out) {
        skip_ws();
        if (!parse_value(out, 0)) return false;
        skip_ws();
        if (pos_ != text_.size()) return fail("trailing content after the JSON value");
        return true;
    }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }
    [[nodiscard]] std::size_t offset() const noexcept { return error_offset_; }

private:
    static constexpr int kMaxDepth = 200;

    bool fail(const char* message) {
        if (error_.empty()) {
            error_ = message;
            error_offset_ = pos_;
        }
        return false;
    }
    void skip_ws() noexcept {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++pos_;
        }
    }
    [[nodiscard]] char peek() const noexcept { return pos_ < text_.size() ? text_[pos_] : '\0'; }
    [[nodiscard]] static bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

    bool parse_value(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("nesting deeper than 200 levels");
        switch (peek()) {
            case '{': return parse_object(out, depth);
            case '[': return parse_array(out, depth);
            case '"': {
                out = Value::str({});
                return parse_string(out.text);
            }
            case 't': return parse_literal("true", Value::of(true), out);
            case 'f': return parse_literal("false", Value::of(false), out);
            case 'n': return parse_literal("null", Value::null(), out);
            default: return parse_number(out);
        }
    }
    bool parse_literal(std::string_view word, Value value, Value& out) {
        if (text_.substr(pos_, word.size()) != word) return fail("invalid literal");
        pos_ += word.size();
        out = std::move(value);
        return true;
    }
    bool parse_object(Value& out, int depth) {
        out = Value::object();
        ++pos_;
        skip_ws();
        if (peek() == '}') {
            ++pos_;
            return true;
        }
        for (;;) {
            skip_ws();
            if (peek() != '"') return fail("expected a quoted object key");
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (peek() != ':') return fail("expected ':' after an object key");
            ++pos_;
            skip_ws();
            Value item;
            if (!parse_value(item, depth + 1)) return false;
            out.members.emplace_back(std::move(key), std::move(item));
            skip_ws();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                return true;
            }
            return fail("expected ',' or '}' in an object");
        }
    }
    bool parse_array(Value& out, int depth) {
        out = Value::array();
        ++pos_;
        skip_ws();
        if (peek() == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            skip_ws();
            Value item;
            if (!parse_value(item, depth + 1)) return false;
            out.items.push_back(std::move(item));
            skip_ws();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                return true;
            }
            return fail("expected ',' or ']' in an array");
        }
    }
    bool parse_string(std::string& out) {
        ++pos_;
        while (pos_ < text_.size()) {
            const auto c = static_cast<unsigned char>(text_[pos_]);
            if (c == '"') {
                ++pos_;
                return true;
            }
            if (c == '\\') {
                ++pos_;
                if (!parse_escape(out)) return false;
                continue;
            }
            if (c < 0x20u) return fail("raw control character inside a string");
            out.push_back(text_[pos_]);
            ++pos_;
        }
        return fail("unterminated string");
    }
    bool parse_escape(std::string& out) {
        if (pos_ >= text_.size()) return fail("unterminated escape sequence");
        switch (text_[pos_]) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': return parse_unicode_escape(out);
            default: return fail("unknown escape sequence");
        }
        ++pos_;
        return true;
    }
    bool parse_hex4(std::uint32_t& out) {
        if (text_.size() - pos_ < 4u) return fail("truncated \\u escape");
        std::uint32_t value = 0;
        for (std::size_t k = 0; k < 4u; ++k) {
            const char c = text_[pos_ + k];
            std::uint32_t digit;
            if (c >= '0' && c <= '9') digit = static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') digit = static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digit = static_cast<std::uint32_t>(c - 'A' + 10);
            else return fail("invalid hex digit in \\u escape");
            value = (value << 4u) | digit;
        }
        pos_ += 4u;
        out = value;
        return true;
    }
    bool parse_unicode_escape(std::string& out) {
        ++pos_;
        std::uint32_t unit = 0;
        if (!parse_hex4(unit)) return false;

        if (unit >= 0xDC80u && unit <= 0xDCFFu) {
            out.push_back(static_cast<char>(unit - 0xDC80u));
            return true;
        }
        std::uint32_t code = unit;
        if (unit >= 0xD800u && unit <= 0xDBFFu) {
            code = 0xFFFDu;
            if (text_.size() - pos_ >= 6u && text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
                pos_ += 2u;
                std::uint32_t low = 0;
                if (!parse_hex4(low)) return false;
                if (low >= 0xDC00u && low <= 0xDFFFu) {
                    code = 0x10000u + ((unit - 0xD800u) << 10u) + (low - 0xDC00u);
                }
            }
        } else if (unit >= 0xDC00u && unit <= 0xDFFFu) {
            code = 0xFFFDu;
        }
        if (code < 0x80u) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (code >> 6u)));
            out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
        } else if (code < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (code >> 12u)));
            out.push_back(static_cast<char>(0x80u | ((code >> 6u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (code >> 18u)));
            out.push_back(static_cast<char>(0x80u | ((code >> 12u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((code >> 6u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
        }
        return true;
    }
    bool parse_number(Value& out) {
        const std::size_t start = pos_;
        const bool negative = peek() == '-';
        if (negative) ++pos_;
        std::uint64_t mantissa = 0;
        bool overflow = false;

        const auto step = [&] {
            const auto digit = static_cast<std::uint64_t>(peek() - '0');
            if (mantissa > (std::numeric_limits<std::uint64_t>::max() - digit) / 10u) overflow = true;
            else mantissa = mantissa * 10u + digit;
            ++pos_;
        };
        if (peek() == '0') {
            ++pos_;
        } else if (is_digit(peek())) {
            while (is_digit(peek())) step();
        } else {
            pos_ = start;
            return fail("invalid number");
        }
        int fraction_digits = 0;
        if (peek() == '.') {
            ++pos_;
            if (!is_digit(peek())) return fail("digit expected after '.'");
            while (is_digit(peek())) {
                step();
                ++fraction_digits;
            }
        }
        int exponent = 0;
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            int sign = 1;
            if (peek() == '+' || peek() == '-') {
                if (peek() == '-') sign = -1;
                ++pos_;
            }
            if (!is_digit(peek())) return fail("digit expected in the exponent");
            int value = 0;
            while (is_digit(peek())) {
                if (value < 100000) value = value * 10 + (peek() - '0');
                ++pos_;
            }
            exponent = sign * value;
        }
        const std::uint64_t int64_limit =
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) + (negative ? 1u : 0u);
        if (fraction_digits == 0 && exponent == 0 && !overflow && mantissa <= int64_limit) {
            out = Value::of(negative ? -static_cast<std::int64_t>(mantissa)
                                     : static_cast<std::int64_t>(mantissa));
            return true;
        }
        const double value = static_cast<double>(mantissa) *
                             std::pow(10.0, static_cast<double>(exponent - fraction_digits));
        out = Value::of(negative ? -value : value);
        return true;
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    std::string error_;
    std::size_t error_offset_ = 0;
};

[[nodiscard]] inline bool valid_utf8(std::string_view s) noexcept {
    for (std::size_t i = 0; i < s.size();) {
        const auto lead = static_cast<unsigned char>(s[i]);
        std::size_t length;
        std::uint32_t code;
        std::uint32_t minimum;
        if (lead < 0x80u) {
            ++i;
            continue;
        } else if ((lead & 0xE0u) == 0xC0u) {
            length = 2; code = lead & 0x1Fu; minimum = 0x80u;
        } else if ((lead & 0xF0u) == 0xE0u) {
            length = 3; code = lead & 0x0Fu; minimum = 0x800u;
        } else if ((lead & 0xF8u) == 0xF0u) {
            length = 4; code = lead & 0x07u; minimum = 0x10000u;
        } else {
            return false;
        }
        if (s.size() - i < length) return false;
        for (std::size_t k = 1; k < length; ++k) {
            const auto continuation = static_cast<unsigned char>(s[i + k]);
            if ((continuation & 0xC0u) != 0x80u) return false;
            code = (code << 6u) | (continuation & 0x3Fu);
        }
        if (code < minimum || code > 0x10FFFFu || (code >= 0xD800u && code <= 0xDFFFu)) return false;
        i += length;
    }
    return true;
}

inline void write_hex2(std::string& out, unsigned value) {
    static constexpr char digits[] = "0123456789abcdef";
    out.push_back(digits[(value >> 4u) & 0xFu]);
    out.push_back(digits[value & 0xFu]);
}

inline void write_string(std::string& out, const std::string& s) {
    out.push_back('"');
    const bool utf8 = valid_utf8(s);
    for (const char raw : s) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    out += "\\u00";
                    write_hex2(out, c);
                } else if (c >= 0x80u && !utf8) {

                    out += "\\udc";
                    write_hex2(out, c & 0x7Fu);
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    out.push_back('"');
}

inline void write_number(std::string& out, const Value& v) {
    if (v.integral) {
        out += std::to_string(v.integer);
        return;
    }
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.17g", v.number);
    out += buffer;
}

constexpr std::size_t kInlineArrayLimit = 96;

inline void write_value(std::string& out, const Value& v, std::size_t indent) {
    const std::string pad(indent, ' ');
    const std::string inner_pad(indent + 2u, ' ');
    switch (v.type) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.boolean ? "true" : "false"; break;
        case Value::Type::Number: write_number(out, v); break;
        case Value::Type::String: write_string(out, v.text); break;
        case Value::Type::Array: {
            if (v.items.empty()) {
                out += "[]";
                break;
            }
            std::vector<std::string> cells;
            cells.reserve(v.items.size());
            std::size_t total = indent + 2u;
            const bool scalars = std::all_of(v.items.begin(), v.items.end(), [](const Value& item) {
                return item.type != Value::Type::Array && item.type != Value::Type::Object;
            });
            if (scalars) {
                for (const auto& item : v.items) {
                    cells.emplace_back();
                    write_value(cells.back(), item, indent + 2u);
                    total += cells.back().size() + 2u;
                }
                if (total <= kInlineArrayLimit) {
                    out.push_back('[');
                    for (std::size_t i = 0; i < cells.size(); ++i) {
                        if (i != 0u) out += ", ";
                        out += cells[i];
                    }
                    out.push_back(']');
                    break;
                }
            }
            out += "[\n";
            for (std::size_t i = 0; i < v.items.size(); ++i) {
                out += inner_pad;
                if (scalars) out += cells[i];
                else write_value(out, v.items[i], indent + 2u);
                out += i + 1u < v.items.size() ? ",\n" : "\n";
            }
            out += pad;
            out.push_back(']');
            break;
        }
        case Value::Type::Object: {
            if (v.members.empty()) {
                out += "{}";
                break;
            }
            out += "{\n";
            for (std::size_t i = 0; i < v.members.size(); ++i) {
                out += inner_pad;
                write_string(out, v.members[i].key);
                out += ": ";
                write_value(out, v.members[i].value, indent + 2u);
                out += i + 1u < v.members.size() ? ",\n" : "\n";
            }
            out += pad;
            out.push_back('}');
            break;
        }
        default: out += "null"; break;
    }
}

}

[[nodiscard]] inline ParseResult parse(std::string_view text) {
    ParseResult result;
    detail::Parser parser(text);
    result.ok = parser.parse(result.value);
    if (!result.ok) {
        result.error = parser.error();
        result.offset = parser.offset();
        result.value = Value::null();
    }
    return result;
}

[[nodiscard]] inline std::string serialize(const Value& value) {
    std::string out;
    detail::write_value(out, value, 0u);
    return out;
}

}
