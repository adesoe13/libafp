#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

[[nodiscard]] Error apply_bsi(std::span<std::byte> buffer, ByteSpan bsi_script);

[[nodiscard]] bool deobfuscate_ap2_string_table(
    std::span<std::byte> string_table,
    std::uint16_t data_version) noexcept;

[[nodiscard]] constexpr std::uint32_t decode_packed_string_ref(std::uint16_t raw_ref) noexcept {
    return (static_cast<std::uint32_t>(raw_ref) & 0xFFFCu) |
           ((static_cast<std::uint32_t>(raw_ref) & 0x3u) << 16u);
}

[[nodiscard]] Result<std::uint16_t> encode_packed_string_ref(std::uint32_t offset);

[[nodiscard]] std::string descramble_txp2_text(ByteSpan raw_bytes, bool obfuscated);

}
