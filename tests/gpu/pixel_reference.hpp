#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

namespace pixel_ref {

using Rgba = std::array<double, 4>;
using Bytes = std::array<std::uint8_t, 4>;

struct Point {
    double x, y;
};

struct Rect {
    double x, y, width, height;

    bool contains(Point p) const {
        return p.x >= x && p.x <= x + width && p.y >= y && p.y <= y + height;
    }
};

inline Point center(unsigned x, unsigned y, unsigned width, unsigned height, Rect logical) {
    return {logical.x + (x + 0.5) / width * logical.width,
            logical.y + (y + 0.5) / height * logical.height};
}

struct Affine {
    double xx = 1, xy = 0, yx = 0, yy = 1, tx = 0, ty = 0;

    Point operator()(Point p) const {
        return {xx * p.x + xy * p.y + tx, yx * p.x + yy * p.y + ty};
    }
};

struct Projection {
    Affine numerator;
    double wx = 0, wy = 0, w0 = 1;

    Point operator()(Point p) const {
        const auto n = numerator(p);
        const auto w = wx * p.x + wy * p.y + w0;
        return {n.x / w, n.y / w};
    }
};

inline Point cubic(const std::array<Point, 4>& p, double t) {
    const double u = 1 - t;
    const std::array weights{u*u*u, 3*u*u*t, 3*u*t*t, t*t*t};
    Point q{};
    for (std::size_t i = 0; i < p.size(); ++i) {
        q.x += weights[i] * p[i].x;
        q.y += weights[i] * p[i].y;
    }
    return q;
}

inline bool inside(Point p, std::span<const Point> polygon) {
    bool odd = false;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto a = polygon[i], b = polygon[(i + 1) % polygon.size()];
        if ((a.y > p.y) != (b.y > p.y) &&
            p.x < std::lerp(a.x, b.x, (p.y - a.y) / (b.y - a.y))) {
            odd = !odd;
        }
    }
    return odd;
}

inline bool near_edge(Point p, std::span<const Point> polygon, double distance) {
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto a = polygon[i], b = polygon[(i + 1) % polygon.size()];
        const double dx = b.x - a.x, dy = b.y - a.y;
        const double t = std::clamp(((p.x - a.x)*dx + (p.y - a.y)*dy) / (dx*dx + dy*dy), 0.0, 1.0);
        if (std::hypot(p.x - std::lerp(a.x, b.x, t), p.y - std::lerp(a.y, b.y, t)) <= distance) return true;
    }
    return false;
}

inline double area(Point a, Point b, Point c) {
    return (a.x - c.x) * (b.y - c.y) - (a.y - c.y) * (b.x - c.x);
}

inline std::array<double, 3> barycentric(Point p, const std::array<Point, 3>& v) {
    const double total = area(v[0], v[1], v[2]);
    return {area(p, v[1], v[2]) / total, area(v[0], p, v[2]) / total, area(v[0], v[1], p) / total};
}

inline Rgba interpolate(const std::array<double, 3>& weights, const std::array<Rgba, 3>& colors) {
    Rgba result{};
    for (std::size_t i = 0; i < weights.size(); ++i)
        for (std::size_t c = 0; c < result.size(); ++c) result[c] += weights[i] * colors[i][c];
    return result;
}

inline Rgba normalized(Bytes bytes) {
    Rgba result{};
    for (std::size_t c = 0; c < bytes.size(); ++c) result[c] = bytes[c] / 255.0;
    return result;
}

inline double unit(double x) { return std::clamp(x, 0.0, 1.0); }

inline Bytes quantize(Rgba value) {
    Bytes result{};
    for (std::size_t c = 0; c < value.size(); ++c)
        result[c] = static_cast<std::uint8_t>(std::lround(255 * unit(value[c])));
    return result;
}

inline Rgba lerp(Rgba a, Rgba b, double t) {
    for (std::size_t c = 0; c < a.size(); ++c) a[c] = std::lerp(a[c], b[c], t);
    return a;
}

struct Texture {
    std::span<const Bytes> texels;
    int width, height;
    bool repeat_u = false, repeat_v = false;

    Rgba sample_linear(Point uv) const {
        const double x = uv.x * width - 0.5, y = uv.y * height - 0.5;
        const auto x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
        const auto index = [](int i, int size, bool repeat) {
            return repeat ? ((i % size) + size) % size : std::clamp(i, 0, size - 1);
        };
        const auto tap = [&](int i, int j) {
            return normalized(texels[static_cast<std::size_t>(
                index(j, height, repeat_v) * width + index(i, width, repeat_u))]);
        };
        return lerp(lerp(tap(x0, y0), tap(x0 + 1, y0), x - x0),
                    lerp(tap(x0, y0 + 1), tap(x0 + 1, y0 + 1), x - x0), y - y0);
    }
};

inline Rgba transform(Rgba in, Rgba scale, Rgba offset = {}) {
    for (std::size_t c = 0; c < in.size(); ++c) in[c] = in[c] * scale[c] + offset[c];
    return in;
}

using Matrix = std::array<Rgba, 4>;

inline Rgba matrix(Rgba in, const Matrix& coefficients, Rgba bias = {}, bool include_alpha = false) {
    auto result = in;
    const std::size_t n = include_alpha ? 4u : 3u;
    for (std::size_t row = 0; row < n; ++row) {
        result[row] = include_alpha ? bias[row] : 0;
        for (std::size_t column = 0; column < n; ++column)
            result[row] += coefficients[row][column] * in[column];
    }
    return result;
}

inline Rgba hsv(Rgba c, double degrees, double saturation_percent, double value_percent, bool mono = false) {
    const auto peak = std::max_element(c.begin(), c.begin() + 3);
    const double value = *peak, delta = value - *std::min_element(c.begin(), c.begin() + 3);
    const auto channel = static_cast<std::size_t>(peak - c.begin());
    const double hue = delta == 0 ? 0 : 2.0 * static_cast<double>(channel) +
        (c[(channel + 1) % 3] - c[(channel + 2) % 3]) / delta;
    const double turns = (hue - degrees / 60) / 6;
    const double h = (turns - std::floor(turns)) * 6;
    const auto sector = static_cast<std::size_t>(h);
    const double v = unit(value * (1 + value_percent / 100));
    const double s = mono || value <= 0 ? 0 : unit((delta / value) * (1 + saturation_percent / 100));
    const double low = v * (1 - s);
    const double rising = std::lerp(low, v, h - std::floor(h));
    const double falling = std::lerp(v, low, h - std::floor(h));
    const std::array<Rgba, 6> sectors{{
        {v, rising, low, c[3]}, {falling, v, low, c[3]}, {low, v, rising, c[3]},
        {low, falling, v, c[3]}, {rising, low, v, c[3]}, {v, low, falling, c[3]},
    }};
    return sectors[sector % sectors.size()];
}

using Curve = std::span<const std::uint8_t>;

inline Rgba lookup(Rgba input, const std::array<Curve, 4>& curves) {
    const auto entries = quantize(input);
    for (std::size_t c = 0; c < input.size(); ++c) {
        const auto curve = curves[c];
        input[c] = curve.empty() ? unit(input[c]) :
            curve[std::min<std::size_t>(entries[c], curve.size() - 1)] / 255.0;
    }
    return input;
}

inline Rgba shared_rgb_lookup(Rgba input, Curve curve) {
    return lookup(input, {curve, curve, curve, {}});
}

enum class Blend { Normal, Add, Subtract, Multiply, Screen, Lighten, Darken, Overlay, Exclusion };

inline Rgba composite(Rgba source, Rgba destination, Blend mode = Blend::Normal) {
    const double a = unit(source[3]);
    for (std::size_t c = 0; c < 3; ++c) {
        const double s = unit(source[c]), d = destination[c], contribution = a * s;
        switch (mode) {
            case Blend::Normal: destination[c] = contribution + (1 - a) * d; break;
            case Blend::Add: destination[c] = d + contribution; break;
            case Blend::Subtract: destination[c] = d - contribution; break;
            case Blend::Multiply: destination[c] = d * std::lerp(1.0, s, a); break;
            case Blend::Screen: destination[c] = 1 - (1 - s) * (1 - d); break;
            case Blend::Lighten: destination[c] = std::max(d, contribution); break;
            case Blend::Darken: destination[c] = std::min(d, contribution); break;
            case Blend::Overlay: destination[c] = 2 * s * d; break;
            case Blend::Exclusion: destination[c] = s + d - 2 * s * d; break;
        }
    }
    destination[3] = std::max(destination[3], a);
    return destination;
}

}
