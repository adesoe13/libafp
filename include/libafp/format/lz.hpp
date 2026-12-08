#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

[[nodiscard]] Result<std::vector<std::byte>> decompress_avslz(
    ByteSpan compressed_stream,
    std::optional<std::size_t> expected_size = std::nullopt);

[[nodiscard]] Result<std::vector<std::byte>> decompress_avslz_framed(
    ByteSpan framed_data,
    bool ifs_uncompressed_fallback = true);

[[nodiscard]] std::vector<std::byte> compress_avslz(ByteSpan raw_data);
[[nodiscard]] std::vector<std::byte> compress_avslz_framed(ByteSpan raw_data);

[[nodiscard]] Result<std::vector<std::byte>> decompress_legacy_lzss(
    ByteSpan compressed_stream,
    std::size_t expected_size);

[[nodiscard]] Result<std::vector<std::byte>> decompress_legacy_lzss_framed(ByteSpan framed_data);

[[nodiscard]] std::vector<std::byte> compress_legacy_lzss(ByteSpan raw_data);
[[nodiscard]] std::vector<std::byte> compress_legacy_lzss_framed(ByteSpan raw_data);

}
