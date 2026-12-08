#include "libafp/format/txp2.hpp"

#include "libafp/format/bsi.hpp"
#include "libafp/format/lz.hpp"

namespace afp::format {

namespace {

[[nodiscard]] Result<std::vector<Txp2BlobEntry>> read_blob_table(
    ByteSpan data,
    Endian endian,
    std::uint32_t count,
    std::uint32_t offset,
    bool text_obfuscated) {
    std::vector<Txp2BlobEntry> out;
    if (count == 0u || offset == 0u) {
        return Result<std::vector<Txp2BlobEntry>>::success(std::move(out));
    }
    if (offset > data.size() || count > (data.size() - offset) / 12u) {
        return Result<std::vector<Txp2BlobEntry>>::failure(
            ErrorCode::UnexpectedEof, "TXP2 blob descriptor table exceeds file bounds");
    }
    out.reserve(count);

    BinaryReader reader(data, offset);
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t name_off = 0;
        std::uint32_t blob_len = 0;
        std::uint32_t blob_off = 0;
        if (!reader.read_u32(endian, name_off) ||
            !reader.read_u32(endian, blob_len) ||
            !reader.read_u32(endian, blob_off)) {
            return Result<std::vector<Txp2BlobEntry>>::failure(
                ErrorCode::UnexpectedEof, "truncated TXP2 blob table entry");
        }

        Txp2BlobEntry entry;
        entry.data_offset = blob_off;
        entry.data_length = blob_len;
        if (name_off != 0u) {
            ByteSpan name_span;
            if (!reader.read_cstr_span(name_off, name_span)) {
                return Result<std::vector<Txp2BlobEntry>>::failure(
                    ErrorCode::CorruptData, "TXP2 blob name_offset out of bounds");
            }
            entry.name = descramble_txp2_text(name_span, text_obfuscated);
        }
        out.push_back(std::move(entry));
    }

    return Result<std::vector<Txp2BlobEntry>>::success(std::move(out));
}

}

Result<Txp2Archive> parse_txp2(ByteSpan data) {
    if (data.size() < 24u) {
        return Result<Txp2Archive>::failure(
            ErrorCode::UnexpectedEof, "TXP2 buffer shorter than 24-byte header");
    }

    const std::uint32_t magic_be = load_u32_be(data, 0u);
    Endian endian = Endian::Little;
    if (magic_be == 0x32505854u) {
        endian = Endian::Little;
    } else if (magic_be == 0x54585032u) {
        endian = Endian::Big;
    } else {
        return Result<Txp2Archive>::failure(
            ErrorCode::UnsupportedFormat, "invalid TXP2/2PXT magic");
    }

    Txp2Archive archive;
    archive.endian = endian;
    for (std::size_t i = 0; i < 8u; ++i) {
        archive.file_flags[i] = std::to_integer<std::uint8_t>(data[4u + i]);
    }

    BinaryReader hr(data, 12u);
    if (!hr.read_u32(endian, archive.file_length) ||
        !hr.read_u32(endian, archive.header_length) ||
        !hr.read_u32(endian, archive.feature_mask)) {
        return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 header");
    }

    if (archive.file_length > data.size()) {
        return Result<Txp2Archive>::failure(
            ErrorCode::UnexpectedEof, "TXP2 file_length exceeds buffer size");
    }

    const std::uint32_t fm = archive.feature_mask;
    archive.legacy_lz = (fm & 0x00004u) != 0u;
    archive.text_obfuscated = (fm & 0x00020u) != 0u;
    archive.modern_lz = (fm & 0x40000u) != 0u;

    if ((fm & 0x00001u) != 0u) {
        std::uint32_t count = 0;
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, count) || !hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x001 header");
        }
        auto res = read_blob_table(data, endian, count, off, archive.text_obfuscated);
        if (!res.ok()) {
            return Result<Txp2Archive>::failure(res.error.code, res.error.message);
        }
        archive.textures = std::move(*res.value);
    }

    if ((fm & 0x00002u) != 0u) {
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x002 header");
        }
        if (off != 0u) {
            auto pman = parse_pman(data, off, archive.text_obfuscated);
            if (!pman.ok()) {
                return Result<Txp2Archive>::failure(pman.error.code, pman.error.message);
            }
            archive.texture_map = std::move(*pman.value);
        }
    }

    if ((fm & 0x00008u) != 0u) {
        std::uint32_t count = 0;
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, count) || !hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x008 header");
        }
        if (count > 0u && off != 0u) {
            const std::size_t bytes = static_cast<std::size_t>(count) * 10u;
            if (off > data.size() || bytes > data.size() - off) {
                return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "TXP2 regions out of bounds");
            }
            BinaryReader rr(data, off);
            archive.regions.reserve(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                Txp2RegionEntry reg;
                if (!rr.read_u16(endian, reg.texture_no) ||
                    !rr.read_u16(endian, reg.left) ||
                    !rr.read_u16(endian, reg.top) ||
                    !rr.read_u16(endian, reg.right) ||
                    !rr.read_u16(endian, reg.bottom)) {
                    return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 region");
                }
                archive.regions.push_back(reg);
            }
        }
    }

    if ((fm & 0x00010u) != 0u) {
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x010 header");
        }
        if (off != 0u) {
            auto pman = parse_pman(data, off, archive.text_obfuscated);
            if (!pman.ok()) {
                return Result<Txp2Archive>::failure(pman.error.code, pman.error.message);
            }
            archive.region_map = std::move(*pman.value);
        }
    }

    if ((fm & 0x00040u) != 0u) {
        if (!hr.skip(8u)) return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x040");
    }
    if ((fm & 0x00080u) != 0u) {
        if (!hr.skip(4u)) return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x080");
    }
    if ((fm & 0x00100u) != 0u) {
        if (!hr.skip(8u)) return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x100");
    }
    if ((fm & 0x00200u) != 0u) {
        if (!hr.skip(4u)) return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x200");
    }
    if ((fm & 0x00400u) != 0u) {
        if (!hr.skip(4u)) return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x400");
    }

    if ((fm & 0x00800u) != 0u) {
        std::uint32_t count = 0;
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, count) || !hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x800 header");
        }
        auto res = read_blob_table(data, endian, count, off, archive.text_obfuscated);
        if (!res.ok()) {
            return Result<Txp2Archive>::failure(res.error.code, res.error.message);
        }
        archive.ap2_clips = std::move(*res.value);
    }

    if ((fm & 0x01000u) != 0u) {
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x1000 header");
        }
        if (off != 0u) {
            auto pman = parse_pman(data, off, archive.text_obfuscated);
            if (!pman.ok()) {
                return Result<Txp2Archive>::failure(pman.error.code, pman.error.message);
            }
            archive.ap2_map = std::move(*pman.value);
        }
    }

    if ((fm & 0x02000u) != 0u) {
        std::uint32_t count = 0;
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, count) || !hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x2000 header");
        }
        auto res = read_blob_table(data, endian, count, off, archive.text_obfuscated);
        if (!res.ok()) {
            return Result<Txp2Archive>::failure(res.error.code, res.error.message);
        }
        archive.ge2d_shapes = std::move(*res.value);
    }

    if ((fm & 0x04000u) != 0u) {
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x4000 header");
        }
        if (off != 0u) {
            auto pman = parse_pman(data, off, archive.text_obfuscated);
            if (!pman.ok()) {
                return Result<Txp2Archive>::failure(pman.error.code, pman.error.message);
            }
            archive.ge2d_map = std::move(*pman.value);
        }
    }

    if ((fm & 0x08000u) != 0u) {
        if (!hr.skip(4u)) return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x8000");
    }

    if ((fm & 0x10000u) != 0u) {
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x10000 header");
        }
        if (off != 0u && off + 12u <= data.size()) {
            BinaryReader fr(data, off);
            std::uint32_t expect_zero = 0;
            std::uint32_t len = 0;
            std::uint32_t payload_off = 0;
            if (fr.read_u32(endian, expect_zero) &&
                fr.read_u32(endian, len) &&
                fr.read_u32(endian, payload_off)) {
                archive.font_table_offset = payload_off;
                archive.font_table_length = len;
            }
        }
    }

    if ((fm & 0x20000u) != 0u) {
        std::uint32_t off = 0;
        if (!hr.read_u32(endian, off)) {
            return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 0x20000 header");
        }
        if (off != 0u && !archive.ap2_clips.empty()) {
            const std::size_t bytes = archive.ap2_clips.size() * 12u;
            if (off > data.size() || bytes > data.size() - off) {
                return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "TXP2 BSI table out of bounds");
            }
            BinaryReader br(data, off);
            archive.bsi_headers.reserve(archive.ap2_clips.size());
            for (std::size_t i = 0; i < archive.ap2_clips.size(); ++i) {
                std::uint32_t expect_zero = 0;
                std::uint32_t bsi_len = 0;
                std::uint32_t bsi_off = 0;
                if (!br.read_u32(endian, expect_zero) ||
                    !br.read_u32(endian, bsi_len) ||
                    !br.read_u32(endian, bsi_off)) {
                    return Result<Txp2Archive>::failure(ErrorCode::UnexpectedEof, "truncated TXP2 BSI entry");
                }
                Txp2BlobEntry bsi;
                bsi.name = archive.ap2_clips[i].name;
                bsi.data_offset = bsi_off;
                bsi.data_length = bsi_len;
                archive.bsi_headers.push_back(std::move(bsi));
            }
        }
    }

    if ((fm & 0xFFF00000u) != 0u) {
        archive.warnings.push_back("TXP2 has unknown upper feature_mask bits");
    }

    return Result<Txp2Archive>::success(std::move(archive));
}

Result<std::vector<std::byte>> extract_txp2_texture(
    ByteSpan txp2_data,
    const Txp2Archive& archive,
    std::size_t texture_index) {
    if (texture_index >= archive.textures.size()) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::InvalidArgument, "TXP2 texture_index out of range");
    }
    const Txp2BlobEntry& entry = archive.textures[texture_index];
    if (entry.data_offset == 0u || entry.data_length == 0u) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::CorruptData, "TXP2 texture entry has zero offset or length");
    }
    if (entry.data_offset > txp2_data.size() || entry.data_length > txp2_data.size() - entry.data_offset) {
        return Result<std::vector<std::byte>>::failure(
            ErrorCode::UnexpectedEof, "TXP2 texture data out of bounds");
    }

    const ByteSpan span = txp2_data.subspan(entry.data_offset, entry.data_length);
    if (archive.legacy_lz) {
        return decompress_legacy_lzss_framed(span);
    }
    if (archive.modern_lz) {
        return decompress_avslz_framed(span, false);
    }

    if (span.size() >= 4u) {
        const std::uint32_t m = load_u32_be(span, 0u);
        if (m == 0x54445854u || m == 0x54584454u) {
            return Result<std::vector<std::byte>>::success(
                std::vector<std::byte>(span.begin(), span.end()));
        }
    }
    if (span.size() >= 8u) {
        const std::uint32_t payload_len = load_u32_be(span, 4u);
        if (static_cast<std::size_t>(payload_len) + 8u == span.size()) {
            return Result<std::vector<std::byte>>::success(
                std::vector<std::byte>(span.begin() + 8, span.end()));
        }
    }
    return Result<std::vector<std::byte>>::success(
        std::vector<std::byte>(span.begin(), span.end()));
}

}
