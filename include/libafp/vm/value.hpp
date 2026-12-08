#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <variant>

namespace afp::vm {

struct Undefined {};
struct Null {};
struct Nan {};

struct ObjectRef {
    std::uint64_t id = 0;
    constexpr bool operator==(const ObjectRef&) const noexcept = default;
    [[nodiscard]] constexpr bool valid() const noexcept { return id != 0; }
};

struct ClipHandle {
    std::uint64_t id = 0;
    constexpr bool operator==(const ClipHandle&) const noexcept = default;
    [[nodiscard]] constexpr bool valid() const noexcept { return id != 0; }
};

struct BuiltinId {
    std::uint16_t id = 0;
    constexpr bool operator==(const BuiltinId&) const noexcept = default;
};

enum class ValueType : std::uint8_t {
    Undefined = 0,
    Null,
    Nan,
    Bool,
    Int32,
    Int64,
    Float,
    Double,
    String,
    Object,
    Clip,
    Builtin,
};

class Value {
public:
    using StringPtr = std::shared_ptr<const std::string>;
    using Storage = std::variant<
        Undefined, Null, Nan, bool, std::int32_t, std::int64_t, float, double,
        StringPtr, ObjectRef, ClipHandle, BuiltinId>;

    Value() = default;
    explicit Value(Null) : data_(Null{}) {}
    explicit Value(Nan) : data_(Nan{}) {}
    explicit Value(bool b) : data_(b) {}
    explicit Value(std::int32_t v) : data_(v) {}
    explicit Value(std::int64_t v) : data_(v) {}
    explicit Value(float v) : data_(v) {}
    explicit Value(double v) : data_(v) {}
    explicit Value(std::string s) : data_(std::make_shared<const std::string>(std::move(s))) {}
    explicit Value(ObjectRef ref) : data_(ref) {}
    explicit Value(ClipHandle h) : data_(h) {}
    explicit Value(BuiltinId b) : data_(b) {}

    [[nodiscard]] static Value undefined() { return Value{}; }
    [[nodiscard]] static Value null() { return Value{Null{}}; }
    [[nodiscard]] static Value nan() { return Value{Nan{}}; }
    [[nodiscard]] static Value boolean(bool b) { return Value{b}; }
    [[nodiscard]] static Value number(double d) { return Value{d}; }
    [[nodiscard]] static Value string(std::string s) { return Value{std::move(s)}; }
    [[nodiscard]] static Value shared_string(StringPtr s) {
        Value value;
        if (s) value.data_ = std::move(s);
        return value;
    }
    [[nodiscard]] static Value object(ObjectRef ref) { return Value{ref}; }
    [[nodiscard]] static Value clip(ClipHandle h) { return Value{h}; }
    [[nodiscard]] static Value builtin(std::uint16_t id) { return Value{BuiltinId{id}}; }

    [[nodiscard]] ValueType type() const noexcept {
        return static_cast<ValueType>(data_.index());
    }

    [[nodiscard]] bool is_undefined() const noexcept { return std::holds_alternative<Undefined>(data_); }
    [[nodiscard]] bool is_null() const noexcept { return std::holds_alternative<Null>(data_); }
    [[nodiscard]] bool is_nan() const noexcept {
        if (std::holds_alternative<Nan>(data_)) return true;
        if (const auto* d = std::get_if<double>(&data_)) return std::isnan(*d);
        if (const auto* f = std::get_if<float>(&data_)) return std::isnan(*f);
        return false;
    }
    [[nodiscard]] bool is_bool() const noexcept { return std::holds_alternative<bool>(data_); }
    [[nodiscard]] bool is_int() const noexcept {
        return std::holds_alternative<std::int32_t>(data_) || std::holds_alternative<std::int64_t>(data_);
    }
    [[nodiscard]] bool is_number() const noexcept {
        return is_int() || std::holds_alternative<float>(data_) ||
               std::holds_alternative<double>(data_) || std::holds_alternative<Nan>(data_);
    }
    [[nodiscard]] bool is_string() const noexcept { return std::holds_alternative<StringPtr>(data_); }
    [[nodiscard]] bool is_object() const noexcept { return std::holds_alternative<ObjectRef>(data_); }
    [[nodiscard]] bool is_clip() const noexcept { return std::holds_alternative<ClipHandle>(data_); }
    [[nodiscard]] bool is_builtin() const noexcept { return std::holds_alternative<BuiltinId>(data_); }

    [[nodiscard]] bool as_bool() const noexcept { return std::get<bool>(data_); }
    [[nodiscard]] std::int64_t as_int() const noexcept {
        if (const auto* v = std::get_if<std::int32_t>(&data_)) return *v;
        return std::get<std::int64_t>(data_);
    }
    [[nodiscard]] double as_double() const noexcept {
        if (std::holds_alternative<Nan>(data_)) return std::numeric_limits<double>::quiet_NaN();
        if (const auto* v = std::get_if<double>(&data_)) return *v;
        if (const auto* v = std::get_if<float>(&data_)) return static_cast<double>(*v);
        if (const auto* v = std::get_if<std::int32_t>(&data_)) return static_cast<double>(*v);
        return static_cast<double>(std::get<std::int64_t>(data_));
    }
    [[nodiscard]] const std::string& as_string() const noexcept { return *std::get<StringPtr>(data_); }
    [[nodiscard]] ObjectRef as_object() const noexcept { return std::get<ObjectRef>(data_); }
    [[nodiscard]] ClipHandle as_clip() const noexcept { return std::get<ClipHandle>(data_); }
    [[nodiscard]] std::uint16_t as_builtin() const noexcept { return std::get<BuiltinId>(data_).id; }

    [[nodiscard]] bool to_bool() const noexcept {
        if (is_undefined() || is_null() || std::holds_alternative<Nan>(data_)) return false;
        if (const auto* b = std::get_if<bool>(&data_)) return *b;
        if (is_number()) {
            const double d = as_double();
            return d != 0.0 && !std::isnan(d);
        }
        if (const auto* s = std::get_if<StringPtr>(&data_)) return !(*s)->empty();
        return true;
    }

    [[nodiscard]] double to_number() const noexcept {
        if (const auto* b = std::get_if<bool>(&data_)) return *b ? 1.0 : 0.0;
        if (is_null()) return 0.0;
        if (is_number()) return as_double();
        if (const auto* s = std::get_if<StringPtr>(&data_)) return parse_number(**s);
        return std::numeric_limits<double>::quiet_NaN();
    }

    [[nodiscard]] std::string to_string() const {
        if (is_undefined()) return "undefined";
        if (is_null()) return "null";
        if (std::holds_alternative<Nan>(data_)) return "NaN";
        if (const auto* b = std::get_if<bool>(&data_)) return *b ? "true" : "false";
        if (const auto* s = std::get_if<StringPtr>(&data_)) return **s;
        if (is_int()) return std::to_string(as_int());
        if (is_number()) return format_number(as_double());
        if (is_clip()) return "clip" + std::to_string(as_clip().id);
        if (is_builtin()) return "builtin" + std::to_string(as_builtin());
        return "object" + std::to_string(as_object().id);
    }

    [[nodiscard]] const char* type_name() const noexcept {
        switch (type()) {
            case ValueType::Undefined: return "undefined";
            case ValueType::Null: return "null";
            case ValueType::Bool: return "boolean";
            case ValueType::String: return "string";
            case ValueType::Object: return "object";
            case ValueType::Clip: return "movieclip";
            case ValueType::Builtin: return "function";
            default: return "number";
        }
    }

    [[nodiscard]] bool strict_equals(const Value& other) const noexcept {
        if (is_number() && other.is_number()) {
            const double a = as_double();
            const double b = other.as_double();
            return !std::isnan(a) && !std::isnan(b) && a == b;
        }
        if (type() != other.type()) return false;
        if (is_undefined() || is_null()) return true;
        if (is_bool()) return as_bool() == other.as_bool();
        if (is_string()) return as_string() == other.as_string();
        if (is_object()) return as_object() == other.as_object();
        if (is_clip()) return as_clip() == other.as_clip();
        if (is_builtin()) return as_builtin() == other.as_builtin();
        return false;
    }

    [[nodiscard]] bool loose_equals(const Value& other) const noexcept {
        if ((is_null() || is_undefined()) && (other.is_null() || other.is_undefined())) return true;
        if (is_number() && other.is_number()) {
            const double a = as_double();
            const double b = other.as_double();
            return !std::isnan(a) && !std::isnan(b) && a == b;
        }
        if (is_string() && other.is_string()) return as_string() == other.as_string();
        if (is_bool()) return Value{to_number()}.loose_equals(other);
        if (other.is_bool()) return loose_equals(Value{other.to_number()});
        if (is_number() && other.is_string()) {
            const double b = other.to_number();
            const double a = as_double();
            return !std::isnan(a) && !std::isnan(b) && a == b;
        }
        if (is_string() && other.is_number()) return other.loose_equals(*this);
        if (type() == other.type()) return strict_equals(other);
        return false;
    }

    [[nodiscard]] const Storage& raw() const noexcept { return data_; }

    [[nodiscard]] static std::int32_t to_int32(double d) noexcept {
        if (std::isnan(d) || std::isinf(d) || d == 0.0) return 0;
        const double m = std::fmod(std::trunc(d), 4294967296.0);
        const auto u = static_cast<std::uint32_t>(m < 0.0 ? m + 4294967296.0 : m);
        return static_cast<std::int32_t>(u);
    }

    [[nodiscard]] static double parse_number(std::string_view s) noexcept {

        std::size_t b = 0;
        std::size_t e = s.size();
        while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\n' || s[b] == '\r')) ++b;
        while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\n' || s[e - 1] == '\r')) --e;
        if (b >= e) return 0.0;
        const std::string_view t = s.substr(b, e - b);
        double out = 0.0;
        const auto* first = t.data();
        const auto* last = t.data() + t.size();

        if (t.size() > 2u && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
            unsigned long long v = 0;
            const auto r = std::from_chars(first + 2, last, v, 16);
            if (r.ec == std::errc{} && r.ptr == last) return static_cast<double>(v);
            return std::numeric_limits<double>::quiet_NaN();
        }
        const auto r = std::from_chars(first, last, out);
        if (r.ec == std::errc{} && r.ptr == last) return out;
        return std::numeric_limits<double>::quiet_NaN();
    }

    [[nodiscard]] static std::string format_number(double d) {
        if (std::isnan(d)) return "NaN";
        if (std::isinf(d)) return d > 0.0 ? "Infinity" : "-Infinity";
        if (d == std::trunc(d) && std::fabs(d) < 1e15) {
            return std::to_string(static_cast<std::int64_t>(d));
        }
        char buf[64];
        const auto r = std::to_chars(buf, buf + sizeof(buf), d);
        if (r.ec == std::errc{}) return std::string(buf, r.ptr);
        std::snprintf(buf, sizeof(buf), "%.17g", d);
        return std::string(buf);
    }

private:
    Storage data_{Undefined{}};
};

static_assert(sizeof(Value) <= 24, "afp::vm::Value must stay compact (<= 24 bytes)");

}
