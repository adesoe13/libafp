#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

struct IfsHeader {
    std::uint16_t version = 0;
    std::uint16_t version_crc = 0;
    std::uint32_t pack_time = 0;
    std::uint32_t unpacked_header_size = 0;
    std::uint32_t data_index = 0;
    bool has_md5 = false;
    std::array<std::uint8_t, 16> md5{};
};

struct IfsEntry {
    std::string path;
    std::string raw_path;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
    std::uint32_t pack_time = 0;
    bool is_avslz_compressed = false;
    std::optional<std::string> super_ref;
};

struct IfsAfpMetadata {
    std::string name;
    std::vector<std::uint32_t> geo_ids;
};

struct IfsTextureImageMetadata {
    std::string name;
    bool has_imgrect = false;
    bool has_uvrect = false;

    std::array<std::int32_t, 4> imgrect_2x{};
    std::array<std::int32_t, 4> uvrect_2x{};
    std::string path;
};

struct IfsTextureCanvasMetadata {
    std::string format;
    std::string filter;
    std::string wrap_s;
    std::string wrap_t;
    std::vector<IfsTextureImageMetadata> images;
    std::string path;
    std::array<std::int32_t, 2> size{};
};

struct IfsTextureListMetadata {
    bool compress_avslz = false;
    std::vector<IfsTextureCanvasMetadata> canvases;
};

struct IfsArchive {
    IfsHeader header;
    std::vector<IfsEntry> entries;
    std::vector<std::string> super_archives;
    std::vector<IfsAfpMetadata> afp_list;
    std::optional<IfsTextureListMetadata> texture_list;
    std::vector<std::string> warnings;

    [[nodiscard]] const IfsEntry* find_entry(std::string_view logical_path) const noexcept;
};

[[nodiscard]] std::string md5_hex(ByteSpan data);
[[nodiscard]] std::string md5_hex(std::string_view text);

[[nodiscard]] Result<IfsArchive> parse_ifs(ByteSpan ifs_data);

[[nodiscard]] Result<std::vector<std::byte>> extract_ifs_entry(
    ByteSpan ifs_data,
    const IfsEntry& entry,
    bool auto_decompress = true);

}
