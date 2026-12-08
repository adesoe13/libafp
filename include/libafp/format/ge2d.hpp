#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "libafp/core/dialect.hpp"
#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

struct Ge2dPrimitive {
    std::uint8_t kind = 0;
    std::uint8_t draw_flags = 0;
    std::uint8_t tex1 = 0xFF;
    std::uint8_t tex2 = 0xFF;
    std::uint16_t index_count = 0;
    std::uint16_t unk = 0;
    std::uint32_t raw_rgba = 0;
    Color4 rgba{};
    std::uint32_t index_offset = 0;
    std::vector<std::uint16_t> indices;
    std::optional<std::string> region_label;
};

struct Ge2dShape {
    Endian endian = Endian::Little;
    std::uint32_t version1 = 0;
    std::uint32_t version2 = 0;
    std::uint32_t file_size = 0;
    std::uint32_t file_flags = 0;
    std::uint16_t unk_count = 0;

    bool has_bounds_rect = false;

    std::array<float, 4> bounds_lrtb{0.0f, 0.0f, 0.0f, 0.0f};

    std::vector<Vec2> vertices;
    std::vector<Vec2> uvs;
    std::vector<Color4> colors;
    std::vector<std::string> labels;
    std::vector<Ge2dPrimitive> primitives;
    std::vector<std::string> warnings;
};

[[nodiscard]] constexpr Vec2 remap_ge2d_uv(Vec2 uv, Rect region, std::uint8_t flags,
                                          Ge2dUvRemapBehavior behavior) noexcept {
    if ((flags & 0x40u) != 0 && behavior == Ge2dUvRemapBehavior::RegionPercent) {
        return {region.x + region.width * uv.x, region.y + region.height * uv.y};
    }
    return uv;
}

[[nodiscard]] constexpr Vec2 remap_ge2d_uv(Vec2 uv, Rect region, std::uint8_t flags,
                                          const Dialect& dialect) noexcept {
    return remap_ge2d_uv(uv, region, flags, dialect.ge2d_uv_remap);
}

[[nodiscard]] Result<Ge2dShape> parse_ge2d(ByteSpan data, bool text_obfuscated = false);

}
