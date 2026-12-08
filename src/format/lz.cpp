#include "libafp/format/lz.hpp"

#include <algorithm>
#include <array>
#include <cstdint>

namespace afp::format {

namespace {

constexpr std::size_t kRingSize = 4096;
constexpr std::size_t kRingMask = kRingSize - 1;
constexpr std::size_t kLegacyInitPos = 0xFEE;
constexpr std::size_t kMinMatch = 3;
constexpr std::size_t kMaxMatch = 18;
constexpr std::size_t kMaxDecompressedBytes = 64u * 1024u * 1024u;

void append_be32(std::vector<std::byte>& out, std::uint32_t v) {
    out.push_back(static_cast<std::byte>((v >> 24u) & 0xFFu));
    out.push_back(static_cast<std::byte>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<std::byte>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<std::byte>(v & 0xFFu));
}

}

Result<std::vector<std::byte>> decompress_avslz(
    ByteSpan compressed_stream,
    std::optional<std::size_t> expected_size) {
    BinaryReader reader(compressed_stream);
    std::array<std::byte, kRingSize> ring{};
    std::size_t write_pos = 0;

    std::vector<std::byte> out;
    if (expected_size.has_value()) {
        if (*expected_size > kMaxDecompressedBytes) {
            return Result<std::vector<std::byte>>::failure(
                ErrorCode::CorruptData, "avslz declared expected_size exceeds safety budget");
        }
        const std::size_t safe_hint = std::min<std::size_t>(
            *expected_size,
            std::min<std::size_t>(kMaxDecompressedBytes, compressed_stream.size() * 16u + 4096u));
        out.reserve(safe_hint);
    }

    while (!reader.eof()) {
        std::uint8_t ctrl = 0;
        if (!reader.read_u8(ctrl)) {
            break;
        }

        for (unsigned bit = 0; bit < 8u; ++bit) {
            if ((ctrl & (1u << bit)) != 0u) {
                std::uint8_t lit = 0;
                if (!reader.read_u8(lit)) {
                    return Result<std::vector<std::byte>>::failure(
                        ErrorCode::UnexpectedEof, "avslz truncated literal byte");
                }
                const auto b = static_cast<std::byte>(lit);
                if (out.size() >= kMaxDecompressedBytes) {
                    return Result<std::vector<std::byte>>::failure(
                        ErrorCode::CorruptData, "avslz output exceeds safety budget");
                }
                out.push_back(b);
                ring[write_pos & kRingMask] = b;
                ++write_pos;
            } else {
                std::uint8_t hi = 0;
                std::uint8_t lo = 0;
                if (!reader.read_u8(hi) || !reader.read_u8(lo)) {
                    return Result<std::vector<std::byte>>::failure(
                        ErrorCode::UnexpectedEof, "avslz truncated backreference");
                }
                const std::size_t copy_pos =
                    (static_cast<std::size_t>(hi) << 4u) | (static_cast<std::size_t>(lo) >> 4u);
                if (copy_pos == 0u) {
                    return Result<std::vector<std::byte>>::success(std::move(out));
                }
                const std::size_t copy_len = (static_cast<std::size_t>(lo) & 0x0Fu) + kMinMatch;
                if (copy_len > kMaxDecompressedBytes - out.size()) {
                    return Result<std::vector<std::byte>>::failure(
                        ErrorCode::CorruptData, "avslz output exceeds safety budget");
                }
                for (std::size_t i = 0; i < copy_len; ++i) {
                    const std::byte b = ring[(write_pos - copy_pos) & kRingMask];
                    out.push_back(b);
                    ring[write_pos & kRingMask] = b;
                    ++write_pos;
                }
            }
        }
    }

    return Result<std::vector<std::byte>>::success(std::move(out));
}

Result<std::vector<std::byte>> decompress_avslz_framed(
    ByteSpan framed_data,
    bool ifs_uncompressed_fallback) {
    if (framed_data.size() < 8u) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::UnexpectedEof, "avslz framed buffer shorter than 8-byte header");
    }

    const std::uint32_t uncompressed_len = load_u32_be(framed_data, 0u);
    const std::uint32_t compressed_len = load_u32_be(framed_data, 4u);

    if (framed_data.size() == static_cast<std::size_t>(compressed_len) + 8u) {
        return decompress_avslz(
            framed_data.subspan(8u, compressed_len),
            static_cast<std::size_t>(uncompressed_len));
    }

    if (ifs_uncompressed_fallback) {

        std::vector<std::byte> out;
        out.reserve(framed_data.size());
        out.insert(out.end(), framed_data.begin() + 8, framed_data.end());
        out.insert(out.end(), framed_data.begin(), framed_data.begin() + 8);
        return Result<std::vector<std::byte>>::success(std::move(out));
    }

    return Result<std::vector<std::byte>>::failure(
        ErrorCode::CorruptData, "avslz framed compressed_len mismatch");
}

std::vector<std::byte> compress_avslz(ByteSpan raw_data) {
    std::vector<std::byte> out;
    std::array<std::byte, kRingSize> ring{};
    std::size_t write_pos = 0;
    std::size_t src = 0;

    while (src < raw_data.size()) {
        const std::size_t ctrl_index = out.size();
        out.push_back(std::byte{0});
        std::uint8_t ctrl = 0;

        for (unsigned bit = 0; bit < 8u; ++bit) {
            if (src >= raw_data.size()) {

                out.push_back(std::byte{0});
                out.push_back(std::byte{0});
                out[ctrl_index] = static_cast<std::byte>(ctrl);
                return out;
            }

            std::size_t best_len = 0;
            std::size_t best_dist = 0;
            const std::size_t max_dist = std::min<std::size_t>(write_pos, kRingSize - 1u);
            const std::size_t max_len = std::min<std::size_t>(kMaxMatch, raw_data.size() - src);

            if (max_len >= kMinMatch && max_dist > 0u) {
                for (std::size_t dist = 1; dist <= max_dist; ++dist) {
                    std::size_t match_len = 0;
                    while (match_len < max_len) {
                        const std::byte cand =
                            (match_len < dist)
                                ? ring[(write_pos - dist + match_len) & kRingMask]
                                : raw_data[src + match_len - dist];
                        if (cand != raw_data[src + match_len]) {
                            break;
                        }
                        ++match_len;
                    }
                    if (match_len >= kMinMatch && match_len > best_len) {
                        best_len = match_len;
                        best_dist = dist;
                        if (best_len == max_len) {
                            break;
                        }
                    }
                }
            }

            if (best_len >= kMinMatch) {
                const auto hi = static_cast<std::uint8_t>((best_dist >> 4u) & 0xFFu);
                const auto lo = static_cast<std::uint8_t>(
                    ((best_dist & 0x0Fu) << 4u) | ((best_len - kMinMatch) & 0x0Fu));
                out.push_back(static_cast<std::byte>(hi));
                out.push_back(static_cast<std::byte>(lo));
                for (std::size_t i = 0; i < best_len; ++i) {
                    ring[write_pos & kRingMask] = raw_data[src + i];
                    ++write_pos;
                }
                src += best_len;
            } else {
                ctrl |= static_cast<std::uint8_t>(1u << bit);
                const std::byte b = raw_data[src++];
                out.push_back(b);
                ring[write_pos & kRingMask] = b;
                ++write_pos;
            }
        }

        out[ctrl_index] = static_cast<std::byte>(ctrl);
    }

    out.push_back(std::byte{0});
    out.push_back(std::byte{0});
    out.push_back(std::byte{0});
    return out;
}

std::vector<std::byte> compress_avslz_framed(ByteSpan raw_data) {
    const std::vector<std::byte> payload = compress_avslz(raw_data);
    std::vector<std::byte> framed;
    framed.reserve(8u + payload.size());
    append_be32(framed, static_cast<std::uint32_t>(raw_data.size()));
    append_be32(framed, static_cast<std::uint32_t>(payload.size()));
    framed.insert(framed.end(), payload.begin(), payload.end());
    return framed;
}

Result<std::vector<std::byte>> decompress_legacy_lzss(
    ByteSpan compressed_stream,
    std::size_t expected_size) {
    BinaryReader reader(compressed_stream);
    std::array<std::byte, kRingSize> ring{};
    std::size_t write_pos = kLegacyInitPos;

    if (expected_size > kMaxDecompressedBytes) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::CorruptData, "legacy LZSS expected_size exceeds safety budget");
    }

    std::vector<std::byte> out;
    const std::size_t safe_hint = std::min<std::size_t>(
        expected_size,
        std::min<std::size_t>(kMaxDecompressedBytes, compressed_stream.size() * 16u + 4096u));
    out.reserve(safe_hint);

    while (out.size() < expected_size && !reader.eof()) {
        std::uint8_t ctrl = 0;
        if (!reader.read_u8(ctrl)) {
            break;
        }

        for (unsigned bit = 0; bit < 8u && out.size() < expected_size; ++bit) {
            if ((ctrl & (1u << bit)) != 0u) {
                std::uint8_t lit = 0;
                if (!reader.read_u8(lit)) {
                    return Result<std::vector<std::byte>>::failure(
                        ErrorCode::UnexpectedEof, "legacy LZSS truncated literal");
                }
                const auto b = static_cast<std::byte>(lit);
                out.push_back(b);
                ring[write_pos & kRingMask] = b;
                write_pos = (write_pos + 1u) & kRingMask;
            } else {
                std::uint8_t b0 = 0;
                std::uint8_t b1 = 0;
                if (!reader.read_u8(b0) || !reader.read_u8(b1)) {
                    return Result<std::vector<std::byte>>::failure(
                        ErrorCode::UnexpectedEof, "legacy LZSS truncated backreference");
                }
                const std::size_t slide_off =
                    (((static_cast<std::size_t>(b1) & 0xF0u) << 4u) | static_cast<std::size_t>(b0)) & kRingMask;
                const std::size_t slide_len = (static_cast<std::size_t>(b1) & 0x0Fu) + kMinMatch;

                for (std::size_t i = 0; i < slide_len && out.size() < expected_size; ++i) {
                    const std::byte b = ring[(slide_off + i) & kRingMask];
                    out.push_back(b);
                    ring[write_pos & kRingMask] = b;
                    write_pos = (write_pos + 1u) & kRingMask;
                }
            }
        }
    }

    if (out.size() < expected_size) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::UnexpectedEof, "legacy LZSS stream ended before expected_size");
    }

    return Result<std::vector<std::byte>>::success(std::move(out));
}

Result<std::vector<std::byte>> decompress_legacy_lzss_framed(ByteSpan framed_data) {
    if (framed_data.size() < 8u) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::UnexpectedEof, "legacy LZSS framed buffer shorter than 8-byte header");
    }

    const std::uint32_t decomp_len = load_u32_be(framed_data, 0u);
    const std::uint32_t comp_len = load_u32_be(framed_data, 4u);

    if (comp_len == 0u) {

        if (framed_data.size() < 8u + static_cast<std::size_t>(decomp_len)) {
            return Result<std::vector<std::byte>>::failure(
                ErrorCode::UnexpectedEof, "legacy LZSS uncompressed payload truncated");
        }
        std::vector<std::byte> out(
            framed_data.begin() + 8,
            framed_data.begin() + 8 + static_cast<std::ptrdiff_t>(decomp_len));
        return Result<std::vector<std::byte>>::success(std::move(out));
    }

    if (framed_data.size() < 8u + static_cast<std::size_t>(comp_len)) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::UnexpectedEof, "legacy LZSS compressed payload truncated");
    }

    return decompress_legacy_lzss(
        framed_data.subspan(8u, comp_len),
        static_cast<std::size_t>(decomp_len));
}

std::vector<std::byte> compress_legacy_lzss(ByteSpan raw_data) {
    std::vector<std::byte> out;
    std::array<std::byte, kRingSize> ring{};
    std::size_t write_pos = kLegacyInitPos;
    std::size_t written_total = 0;
    std::size_t src = 0;

    while (src < raw_data.size()) {
        const std::size_t ctrl_index = out.size();
        out.push_back(std::byte{0});
        std::uint8_t ctrl = 0;

        for (unsigned bit = 0; bit < 8u && src < raw_data.size(); ++bit) {
            std::size_t best_len = 0;
            std::size_t best_abs_off = 0;
            const std::size_t max_dist = std::min<std::size_t>(written_total, kRingSize - 1u);
            const std::size_t max_len = std::min<std::size_t>(kMaxMatch, raw_data.size() - src);

            if (max_len >= kMinMatch && max_dist > 0u) {
                for (std::size_t dist = 1; dist <= max_dist; ++dist) {
                    const std::size_t cand_off = (write_pos + kRingSize - dist) & kRingMask;
                    std::size_t match_len = 0;
                    while (match_len < max_len) {
                        const std::byte cand =
                            (match_len < dist)
                                ? ring[(cand_off + match_len) & kRingMask]
                                : raw_data[src + match_len - dist];
                        if (cand != raw_data[src + match_len]) {
                            break;
                        }
                        ++match_len;
                    }
                    if (match_len >= kMinMatch && match_len > best_len) {
                        best_len = match_len;
                        best_abs_off = cand_off;
                        if (best_len == max_len) {
                            break;
                        }
                    }
                }
            }

            if (best_len >= kMinMatch) {
                const auto b0 = static_cast<std::uint8_t>(best_abs_off & 0xFFu);
                const auto b1 = static_cast<std::uint8_t>(
                    (((best_abs_off >> 8u) & 0x0Fu) << 4u) | ((best_len - kMinMatch) & 0x0Fu));
                out.push_back(static_cast<std::byte>(b0));
                out.push_back(static_cast<std::byte>(b1));
                for (std::size_t i = 0; i < best_len; ++i) {
                    ring[write_pos & kRingMask] = raw_data[src + i];
                    write_pos = (write_pos + 1u) & kRingMask;
                }
                written_total += best_len;
                src += best_len;
            } else {
                ctrl |= static_cast<std::uint8_t>(1u << bit);
                const std::byte b = raw_data[src++];
                out.push_back(b);
                ring[write_pos & kRingMask] = b;
                write_pos = (write_pos + 1u) & kRingMask;
                ++written_total;
            }
        }

        out[ctrl_index] = static_cast<std::byte>(ctrl);
    }

    return out;
}

std::vector<std::byte> compress_legacy_lzss_framed(ByteSpan raw_data) {
    const std::vector<std::byte> payload = compress_legacy_lzss(raw_data);
    std::vector<std::byte> framed;
    framed.reserve(8u + payload.size());
    append_be32(framed, static_cast<std::uint32_t>(raw_data.size()));
    append_be32(framed, static_cast<std::uint32_t>(payload.size()));
    framed.insert(framed.end(), payload.begin(), payload.end());
    return framed;
}

}
