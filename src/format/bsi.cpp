#include "libafp/format/bsi.hpp"

#include <algorithm>
#include <string>

namespace afp::format {

Error apply_bsi(std::span<std::byte> buffer, ByteSpan bsi_script) {
    if (bsi_script.empty()) {
        return Error{};
    }

    BinaryReader reader(bsi_script);
    std::size_t cursor = 0;

    while (reader.remaining() >= 2u) {
        std::uint16_t word = 0;
        if (!reader.read_u16_le(word)) {
            break;
        }
        if (word == 0x0000u) {
            return Error{};
        }

        const std::size_t skip_bytes = static_cast<std::size_t>(word & 0x7Fu) * 2u;
        const std::size_t loops = static_cast<std::size_t>((word >> 7u) & 0x3Fu);
        const std::uint32_t swap_type = static_cast<std::uint32_t>((word >> 13u) & 0x7u);

        cursor += skip_bytes;
        if (cursor > buffer.size()) {
            return Error{ErrorCode::UnexpectedEof, "BSI skip advances past end of AP2 buffer"};
        }

        if (swap_type == 0u) {
            cursor += loops * 256u;
            if (cursor > buffer.size()) {
                return Error{ErrorCode::UnexpectedEof, "BSI type-0 jump advances past end of AP2 buffer"};
            }
            continue;
        }

        std::size_t elem_size = 0;
        switch (swap_type) {
            case 1u: elem_size = 2u; break;
            case 2u: elem_size = 4u; break;
            case 3u: elem_size = 8u; break;
            default:
                return Error{
                    ErrorCode::CorruptData,
                    "unknown BSI byte order data type (" + std::to_string(swap_type) + ")"};
        }

        const std::size_t count = loops + 1u;
        const std::size_t span_bytes = count * elem_size;
        if (span_bytes > buffer.size() - cursor) {
            return Error{ErrorCode::UnexpectedEof, "BSI byteswap range exceeds AP2 buffer"};
        }

        for (std::size_t i = 0; i < count; ++i) {
            std::reverse(
                buffer.begin() + static_cast<std::ptrdiff_t>(cursor),
                buffer.begin() + static_cast<std::ptrdiff_t>(cursor + elem_size));
            cursor += elem_size;
        }
    }

    return Error{};
}

bool deobfuscate_ap2_string_table(
    std::span<std::byte> string_table,
    std::uint16_t data_version) noexcept {
    if (data_version == 1u || string_table.empty()) {
        return false;
    }
    if (std::to_integer<std::uint8_t>(string_table[0]) != 0x80u) {
        return false;
    }

    for (std::size_t i = 0; i < string_table.size(); ++i) {
        const auto cur = std::to_integer<std::uint8_t>(string_table[i]);
        const auto sub = static_cast<std::uint8_t>((0x80u + i) & 0xFFu);
        string_table[i] = static_cast<std::byte>(static_cast<std::uint8_t>(cur - sub));
    }
    return true;
}

Result<std::uint16_t> encode_packed_string_ref(std::uint32_t offset) {
    if ((offset & 0x3u) != 0u || offset >= (1u << 18u)) {
        return Result<std::uint16_t>::failure(
            ErrorCode::InvalidArgument,
            "packed AP2 string offset must be 4-byte aligned and < 262144");
    }
    const auto packed = static_cast<std::uint16_t>(
        (offset & 0xFFFCu) | ((offset >> 16u) & 0x3u));
    return Result<std::uint16_t>::success(packed);
}

std::string descramble_txp2_text(ByteSpan raw_bytes, bool obfuscated) {
    if (raw_bytes.empty()) {
        return {};
    }

    const std::uint8_t b0 = std::to_integer<std::uint8_t>(raw_bytes[0]);
    const bool flip = obfuscated && (static_cast<std::uint8_t>(b0 - 0x20u) > 0x7Fu);

    std::string out;
    out.reserve(raw_bytes.size());
    for (std::byte b : raw_bytes) {
        std::uint8_t ch = std::to_integer<std::uint8_t>(b);
        if (flip) {
            ch = static_cast<std::uint8_t>((ch + 0x80u) & 0xFFu);
        }
        out.push_back(static_cast<char>(ch));
    }
    return out;
}

}
