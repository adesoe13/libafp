#include "libafp/format/texture_decode.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace afp::format {
namespace {

using Pixel = std::array<std::uint8_t, 4>;
using Pixels = Result<std::vector<std::uint8_t>>;

constexpr std::uint8_t expand(unsigned value, unsigned mask) {
    return static_cast<std::uint8_t>((value * 255u + mask / 2u) / mask);
}

constexpr Pixel rgb565(unsigned word) {
    return {expand((word >> 11) & 31u, 31), expand((word >> 5) & 63u, 63),
            expand(word & 31u, 31), 255};
}

Pixel unpack(ByteSpan data, std::size_t at, std::uint8_t id) {
    const auto byte = [&](std::size_t offset) { return std::to_integer<std::uint8_t>(data[at + offset]); };
    const auto nibble = [](unsigned value) { return expand(value & 15u, 15); };
    switch (id) {
        case 0x01: return {255, 255, 255, byte(0)};
        case 0x03: return {byte(0), byte(0), byte(0), byte(0)};
        case 0x05: return {byte(0), byte(0), byte(0), 255};
        case 0x0E: return {byte(0), byte(1), byte(2), 255};
        case 0x10: return {byte(0), byte(1), byte(2), byte(3)};
        case 0x14: return {byte(1), byte(2), byte(3), 255};
        case 0x15: return {byte(1), byte(2), byte(3), byte(0)};
        case 0x20: return {byte(2), byte(1), byte(0), byte(3)};
        case 0x1B: return {byte(0), byte(0), byte(0), byte(1)};
        case 0x1E: return {byte(1), byte(1), byte(1), byte(0)};
        default: break;
    }
    unsigned word = byte(0) | (static_cast<unsigned>(byte(1)) << 8);
    if (id >= 0x22) word = ((word & 0xFFu) << 8) | (word >> 8);
    switch (id) {
        case 0x0B:
        case 0x23: return rgb565(word);
        case 0x0D:
        case 0x22: return {nibble(word >> 12), nibble(word >> 8), nibble(word >> 4), nibble(word)};
        case 0x13: return {expand((word >> 10) & 31u, 31), expand((word >> 5) & 31u, 31),
                           expand(word & 31u, 31), expand(word >> 15, 1)};
        case 0x1F: return {nibble(word >> 8), nibble(word >> 4), nibble(word), nibble(word >> 12)};
        case 0x24: return {expand((word >> 11) & 31u, 31), expand((word >> 6) & 31u, 31),
                           expand((word >> 1) & 31u, 31), expand(word & 1u, 1)};
        default: return {};
    }
}

std::array<Pixel, 16> unpack_block(ByteSpan data, std::uint8_t id, bool swap_words) {
    const auto bits = [&](std::size_t start, std::size_t length) {
        std::uint64_t result = 0;
        for (std::size_t i = 0; i < length; ++i) {
            const auto at = (start + i) ^ static_cast<std::size_t>(swap_words);
            result |= std::to_integer<std::uint64_t>(data[at]) << (8 * i);
        }
        return result;
    };
    const auto offset = id == 0x16 ? 0u : 8u;
    const auto c0 = static_cast<unsigned>(bits(offset, 2));
    const auto c1 = static_cast<unsigned>(bits(offset + 2, 2));
    const bool four = id != 0x16 || c0 > c1;
    std::array<Pixel, 4> colors{rgb565(c0), rgb565(c1), Pixel{0, 0, 0, 255}, Pixel{}};
    for (std::size_t c = 0; c < 3; ++c) {
        colors[2][c] = static_cast<std::uint8_t>(four ? (2u * colors[0][c] + colors[1][c]) / 3u
                                                     : (colors[0][c] + colors[1][c]) / 2u);
        if (four) colors[3][c] = static_cast<std::uint8_t>((colors[0][c] + 2u * colors[1][c]) / 3u);
    }
    if (four) colors[3][3] = 255;
    const auto color_indices = bits(offset + 4, 4);
    const auto alpha_indices = bits(0, 8);
    std::array<std::uint8_t, 8> alphas{};
    if (id == 0x1A) {
        alphas[0] = static_cast<std::uint8_t>(alpha_indices);
        alphas[1] = static_cast<std::uint8_t>(alpha_indices >> 8);
        const unsigned div = alphas[0] > alphas[1] ? 7u : 5u;
        for (unsigned i = 1; i < div; ++i) {
            alphas[i + 1] = static_cast<std::uint8_t>(((div - i) * alphas[0] + i * alphas[1]) / div);
        }
        if (div == 5) alphas[7] = 255;
    }
    std::array<Pixel, 16> out;
    for (std::size_t i = 0; i < out.size(); ++i) {
        auto& p = out[i];
        p = colors[(color_indices >> (i * 2)) & 3u];
        if (id == 0x18) p[3] = expand(static_cast<unsigned>((alpha_indices >> (i * 4)) & 15u), 15);
        if (id == 0x1A) p[3] = alphas[(alpha_indices >> (16 + i * 3)) & 7u];
    }
    return out;
}

std::size_t texel_size(std::uint8_t id) {
    switch (id) {
        case 0x01: case 0x03: case 0x05: return 1;
        case 0x0B: case 0x0D: case 0x13: case 0x1B: case 0x1E: case 0x1F:
        case 0x22: case 0x23: case 0x24: return 2;
        case 0x0E: return 3;
        case 0x10: case 0x14: case 0x15: case 0x20: return 4;
        default: return 0;
    }
}

}

Pixels decode_texture_rgba8(ByteSpan pixels, std::uint16_t width, std::uint16_t height,
                           std::uint8_t id, TextureFormatDialect dialect, Endian container_endian) {
    if (dialect == TextureFormatDialect::Mga && id == 0x01) id = 0x05;
    if (dialect == TextureFormatDialect::Ddr && id == 0x1F) id = 0x0B;
    const std::size_t count = static_cast<std::size_t>(width) * height;
    if (count == 0 || count > std::numeric_limits<std::size_t>::max() / 4) {
        return Pixels::failure(ErrorCode::InvalidArgument, "invalid texture dimensions");
    }
    const auto stride = texel_size(id);
    const bool block = id == 0x16 || id == 0x18 || id == 0x1A;
    if (stride == 0 && !block) {
        return Pixels::failure(ErrorCode::UnsupportedFormat, "unsupported texture format " + std::to_string(id));
    }
    const std::size_t blocks_x = (static_cast<std::size_t>(width) + 3) / 4;
    const std::size_t blocks_y = (static_cast<std::size_t>(height) + 3) / 4;
    const std::size_t block_size = id == 0x16 ? 8u : 16u;
    if (pixels.size() < (block ? blocks_x * blocks_y * block_size : count * stride)) {
        return Pixels::failure(ErrorCode::UnexpectedEof, "truncated texture payload");
    }
    std::vector<std::uint8_t> out(count * 4);
    const auto put = [&](std::size_t index, const Pixel& p) {
        std::copy(p.begin(), p.end(), out.data() + index * 4);
    };
    if (block) {
        for (std::size_t by = 0; by < blocks_y; ++by) {
            for (std::size_t bx = 0; bx < blocks_x; ++bx) {
                const auto decoded = unpack_block(pixels.subspan((by * blocks_x + bx) * block_size, block_size),
                                                  id, container_endian == Endian::Big);
                for (std::size_t y = 0; y < 4 && by * 4 + y < height; ++y) {
                    for (std::size_t x = 0; x < 4 && bx * 4 + x < width; ++x) {
                        put((by * 4 + y) * width + bx * 4 + x, decoded[y * 4 + x]);
                    }
                }
            }
        }
    } else {
        for (std::size_t i = 0; i < count; ++i) put(i, unpack(pixels, i * stride, id));
    }
    return Pixels::success(std::move(out));
}

Pixels decode_tdxt_rgba8(ByteSpan data, const TdxtHeader& header, TextureFormatDialect dialect) {
    if (header.pixel_data_offset > data.size() ||
        header.pixel_data_size > data.size() - header.pixel_data_offset) {
        return Pixels::failure(ErrorCode::UnexpectedEof, "invalid TDXT pixel range");
    }
    return decode_texture_rgba8(data.subspan(header.pixel_data_offset, header.pixel_data_size),
                                header.width, header.height, header.format_id, dialect, header.endian);
}

}
