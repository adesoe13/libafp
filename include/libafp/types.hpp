#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "libafp/core/dialect.hpp"
#include "libafp/version.hpp"

namespace afp {

enum class ErrorCode : std::uint32_t {
    Ok = 0,
    InvalidArgument,
    UnexpectedEof,
    UnsupportedFormat,
    UnsupportedDialect,
    CorruptData,
    VmFault,
    NotImplemented,
};

struct Error {
    ErrorCode code = ErrorCode::Ok;
    std::string message;

    [[nodiscard]] constexpr bool ok() const noexcept { return code == ErrorCode::Ok; }
};

template <typename T>
struct Result {
    std::optional<T> value;
    Error error;

    [[nodiscard]] bool ok() const noexcept { return error.ok() && value.has_value(); }

    static Result success(T v) {
        Result r;
        r.value = std::move(v);
        r.error.code = ErrorCode::Ok;
        return r;
    }

    static Result failure(ErrorCode code, std::string msg) {
        Result r;
        r.error.code = code;
        r.error.message = std::move(msg);
        return r;
    }
};

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct Color4 {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

struct ColorTransform {
    Color4 mul{1.0f, 1.0f, 1.0f, 1.0f};
    Color4 add{0.0f, 0.0f, 0.0f, 0.0f};

    [[nodiscard]] static constexpr ColorTransform identity() noexcept { return {}; }

    [[nodiscard]] static constexpr ColorTransform compose(
        const ColorTransform& parent,
        const ColorTransform& child) noexcept {
        return ColorTransform{
            Color4{
                parent.mul.r * child.mul.r,
                parent.mul.g * child.mul.g,
                parent.mul.b * child.mul.b,
                parent.mul.a * child.mul.a,
            },
            Color4{
                parent.mul.r * child.add.r + parent.add.r,
                parent.mul.g * child.add.g + parent.add.g,
                parent.mul.b * child.add.b + parent.add.b,
                parent.mul.a * child.add.a + parent.add.a,
            },
        };
    }
};

struct Mat2x3 {
    float a = 1.0f;
    float b = 0.0f;
    float c = 0.0f;
    float d = 1.0f;
    float tx = 0.0f;
    float ty = 0.0f;

    [[nodiscard]] static constexpr Mat2x3 identity() noexcept { return {}; }

    [[nodiscard]] constexpr Vec2 transform_point(Vec2 p) const noexcept {
        return Vec2{a * p.x + c * p.y + tx, b * p.x + d * p.y + ty};
    }

    [[nodiscard]] static constexpr Mat2x3 multiply(const Mat2x3& lhs, const Mat2x3& rhs) noexcept {
        return Mat2x3{
            lhs.a * rhs.a + lhs.c * rhs.b,
            lhs.b * rhs.a + lhs.d * rhs.b,
            lhs.a * rhs.c + lhs.c * rhs.d,
            lhs.b * rhs.c + lhs.d * rhs.d,
            lhs.a * rhs.tx + lhs.c * rhs.ty + lhs.tx,
            lhs.b * rhs.tx + lhs.d * rhs.ty + lhs.ty,
        };
    }
};

struct Mat4 {
    std::array<float, 16> m{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };

    [[nodiscard]] static constexpr Mat4 identity() noexcept { return {}; }
};

}
