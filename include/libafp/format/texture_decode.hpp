#pragma once

#include <vector>

#include "libafp/format/tdxt.hpp"

namespace afp::format {

[[nodiscard]] Result<std::vector<std::uint8_t>> decode_texture_rgba8(
    ByteSpan pixels, std::uint16_t width, std::uint16_t height, std::uint8_t format_id,
    TextureFormatDialect dialect = TextureFormatDialect::Standard,
    Endian container_endian = Endian::Little);

[[nodiscard]] Result<std::vector<std::uint8_t>> decode_tdxt_rgba8(
    ByteSpan data, const TdxtHeader& header,
    TextureFormatDialect dialect = TextureFormatDialect::Standard);

}
