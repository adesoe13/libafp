#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

struct PmanEntry {
    std::uint32_t crc = 0;
    std::uint32_t entry_no = 0;
    std::uint32_t name_offset = 0;
    std::string name;
};

struct PmanTable {
    Endian endian = Endian::Little;
    std::uint32_t flags1 = 0;
    std::uint32_t flags2 = 0;
    std::uint32_t flags3 = 0;
    std::vector<PmanEntry> entries;
    std::vector<std::string> ordered_names;
};

[[nodiscard]] std::uint32_t pman_crc32(ByteSpan bytes) noexcept;
[[nodiscard]] std::uint32_t pman_crc32(std::string_view name) noexcept;

[[nodiscard]] Result<PmanTable> parse_pman(
    ByteSpan container_data,
    std::size_t pman_offset,
    bool text_obfuscated = false,
    bool validate_crc = true);

}
