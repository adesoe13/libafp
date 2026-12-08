#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "libafp/core/dialect.hpp"
#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

enum class TextureFormatClass : std::uint16_t {
    Uncompressed = 0,
    Paletted = 1,
    BlockCompressed = 2,
    Float = 3,
    MobileCompressed = 4,
};

struct TextureFormatInfo {
    std::uint8_t id = 0;
    std::string_view name;
    std::int16_t bpp = 0;
    TextureFormatClass format_class = TextureFormatClass::Uncompressed;

    bool swap_16bit_words_on_be = false;
};

inline constexpr std::size_t kTextureFormatCount = 61;

[[nodiscard]] const std::array<TextureFormatInfo, kTextureFormatCount>& texture_format_table() noexcept;

[[nodiscard]] std::optional<TextureFormatInfo> lookup_texture_format(
    std::uint8_t id,
    TextureFormatDialect dialect = TextureFormatDialect::Standard) noexcept;

struct TdxtHeader {
    Endian endian = Endian::Little;
    std::uint32_t header_flags1 = 0;
    std::uint32_t header_flags2 = 0;
    std::uint32_t raw_length = 0;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    std::uint8_t format_id = 0;
    std::uint32_t fmt_flags = 0;
    std::uint32_t header_flags3 = 0;
    bool length_includes_header = false;
    std::size_t pixel_data_offset = 64;
    std::size_t pixel_data_size = 0;
    std::optional<TextureFormatInfo> format_info;
};

[[nodiscard]] Result<TdxtHeader> parse_tdxt(
    ByteSpan data,
    TextureFormatDialect dialect = TextureFormatDialect::Standard);

}
