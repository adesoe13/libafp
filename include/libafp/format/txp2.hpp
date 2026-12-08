#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "libafp/core/dialect.hpp"
#include "libafp/format/binary_reader.hpp"
#include "libafp/format/pman.hpp"
#include "libafp/format/tdxt.hpp"
#include "libafp/types.hpp"

namespace afp::format {

struct Txp2BlobEntry {
    std::string name;
    std::uint32_t data_offset = 0;
    std::uint32_t data_length = 0;
};

struct Txp2RegionEntry {
    std::uint16_t texture_no = 0;

    std::uint16_t left = 0;
    std::uint16_t top = 0;
    std::uint16_t right = 0;
    std::uint16_t bottom = 0;
};

struct Txp2Archive {
    Endian endian = Endian::Little;
    std::array<std::uint8_t, 8> file_flags{};
    std::uint32_t file_length = 0;
    std::uint32_t header_length = 0;
    std::uint32_t feature_mask = 0;

    bool text_obfuscated = false;
    bool legacy_lz = false;
    bool modern_lz = false;

    std::vector<Txp2BlobEntry> textures;
    std::optional<PmanTable> texture_map;

    std::vector<Txp2RegionEntry> regions;
    std::optional<PmanTable> region_map;

    std::vector<Txp2BlobEntry> ap2_clips;
    std::optional<PmanTable> ap2_map;

    std::vector<Txp2BlobEntry> ge2d_shapes;
    std::optional<PmanTable> ge2d_map;

    std::vector<Txp2BlobEntry> bsi_headers;

    std::uint32_t font_table_offset = 0;
    std::uint32_t font_table_length = 0;

    std::vector<std::string> warnings;
};

[[nodiscard]] Result<Txp2Archive> parse_txp2(ByteSpan data);

[[nodiscard]] Result<std::vector<std::byte>> extract_txp2_texture(
    ByteSpan txp2_data,
    const Txp2Archive& archive,
    std::size_t texture_index);

}
