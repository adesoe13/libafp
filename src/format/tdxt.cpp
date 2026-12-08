#include "libafp/format/tdxt.hpp"

namespace afp::format {

namespace {

using C = TextureFormatClass;

constexpr std::array<TextureFormatInfo, kTextureFormatCount> kStandardTable{{
    {0x00, "a4",           4,  C::Uncompressed,     false},
    {0x01, "a8",           8,  C::Uncompressed,     false},
    {0x02, "i4",           4,  C::Uncompressed,     false},
    {0x03, "i8",           8,  C::Uncompressed,     false},
    {0x04, "l4",           4,  C::Uncompressed,     false},
    {0x05, "l8",           8,  C::Uncompressed,     false},
    {0x06, "la44",         8,  C::Uncompressed,     false},
    {0x07, "la62",         8,  C::Uncompressed,     false},
    {0x08, "rgba2222",     8,  C::Uncompressed,     false},
    {0x09, "rgb332",       8,  C::Uncompressed,     false},
    {0x0A, "rgbx5551",     16, C::Uncompressed,     false},
    {0x0B, "rgb565",       16, C::Uncompressed,     false},
    {0x0C, "rgba5551",     16, C::Uncompressed,     false},
    {0x0D, "rgba4444",     16, C::Uncompressed,     false},
    {0x0E, "rgb888",       24, C::Uncompressed,     false},
    {0x0F, "rgbx8888",     32, C::Uncompressed,     false},
    {0x10, "rgba8888",     32, C::Uncompressed,     false},
    {0x11, "p4",           4,  C::Paletted,         false},
    {0x12, "p8",           8,  C::Paletted,         false},
    {0x13, "argb1555",     16, C::Uncompressed,     false},
    {0x14, "xrgb8888",     32, C::Uncompressed,     false},
    {0x15, "argb8888",     32, C::Uncompressed,     false},
    {0x16, "dxt1",         4,  C::BlockCompressed,  true},
    {0x17, "dxt2",         8,  C::BlockCompressed,  true},
    {0x18, "dxt3",         8,  C::BlockCompressed,  true},
    {0x19, "dxt4",         8,  C::BlockCompressed,  true},
    {0x1A, "dxt5",         8,  C::BlockCompressed,  true},
    {0x1B, "la88",         16, C::Uncompressed,     false},
    {0x1C, "al44",         8,  C::Uncompressed,     false},
    {0x1D, "al26",         8,  C::Uncompressed,     false},
    {0x1E, "al88",         16, C::Uncompressed,     false},
    {0x1F, "argb4444",     16, C::Uncompressed,     false},
    {0x20, "argb8888rev",  32, C::Uncompressed,     false},
    {0x21, "ati2n",        8,  C::BlockCompressed,  false},
    {0x22, "rgba4444rev",  16, C::Uncompressed,     false},
    {0x23, "rgb565rev",    16, C::Uncompressed,     false},
    {0x24, "rgba5551rev",  16, C::Uncompressed,     false},
    {0x25, "dxt1rev",      4,  C::BlockCompressed,  true},
    {0x26, "dxt2rev",      8,  C::BlockCompressed,  true},
    {0x27, "dxt3rev",      8,  C::BlockCompressed,  true},
    {0x28, "dxt4rev",      8,  C::BlockCompressed,  true},
    {0x29, "dxt5rev",      8,  C::BlockCompressed,  true},
    {0x2A, "a16f",         16, C::Float,            false},
    {0x2B, "l16f",         16, C::Float,            false},
    {0x2C, "la16f",        32, C::Float,            false},
    {0x2D, "rgb16f",       48, C::Float,            false},
    {0x2E, "rgba16f",      64, C::Float,            false},
    {0x2F, "argb16f",      64, C::Float,            false},
    {0x30, "a32f",         32, C::Float,            false},
    {0x31, "l32f",         32, C::Float,            false},
    {0x32, "la32f",        64, C::Float,            false},
    {0x33, "rgb32f",       96, C::Float,            false},
    {0x34, "rgba32f",      128, C::Float,           false},
    {0x35, "argb32f",      128, C::Float,           false},
    {0x36, "pvrtc_rgb2",   2,  C::MobileCompressed, false},
    {0x37, "pvrtc_rgba2",  2,  C::MobileCompressed, false},
    {0x38, "pvrtc_rgb4",   4,  C::MobileCompressed, false},
    {0x39, "pvrtc_rgba4",  4,  C::MobileCompressed, false},
    {0x3A, "etc1",         4,  C::MobileCompressed, false},
    {0x3B, "xrgb8888rev",  32, C::Uncompressed,     false},
    {0x3C, "xrgb1555",     16, C::Uncompressed,     false},
}};

}

const std::array<TextureFormatInfo, kTextureFormatCount>& texture_format_table() noexcept {
    return kStandardTable;
}

std::optional<TextureFormatInfo> lookup_texture_format(
    std::uint8_t id,
    TextureFormatDialect dialect) noexcept {
    if (id >= kTextureFormatCount) {
        return std::nullopt;
    }
    TextureFormatInfo info = kStandardTable[id];
    if (dialect == TextureFormatDialect::Mga && id == 0x01u) {
        info.name = "l8";
    } else if (dialect == TextureFormatDialect::Ddr && id == 0x1Fu) {
        info.name = "rgb565";
    }
    return info;
}

Result<TdxtHeader> parse_tdxt(ByteSpan data, TextureFormatDialect dialect) {
    if (data.size() < 64u) {
        return Result<TdxtHeader>::failure(
            ErrorCode::UnexpectedEof, "TDXT buffer shorter than 64-byte header");
    }

    const std::uint32_t magic_be = load_u32_be(data, 0u);
    Endian endian = Endian::Little;
    if (magic_be == 0x54445854u) {
        endian = Endian::Little;
    } else if (magic_be == 0x54584454u) {
        endian = Endian::Big;
    } else {
        return Result<TdxtHeader>::failure(
            ErrorCode::UnsupportedFormat, "invalid TDXT/TXDT magic");
    }

    BinaryReader reader(data, 4u);
    TdxtHeader hdr;
    hdr.endian = endian;
    std::uint32_t raw_fmtflags = 0;

    if (!reader.read_u32(endian, hdr.header_flags1) ||
        !reader.read_u32(endian, hdr.header_flags2) ||
        !reader.read_u32(endian, hdr.raw_length) ||
        !reader.read_u16(endian, hdr.width) ||
        !reader.read_u16(endian, hdr.height) ||
        !reader.read_u32(endian, raw_fmtflags)) {
        return Result<TdxtHeader>::failure(ErrorCode::UnexpectedEof, "truncated TDXT header");
    }

    if (!reader.seek(0x2Cu) || !reader.read_u32(endian, hdr.header_flags3)) {
        return Result<TdxtHeader>::failure(ErrorCode::UnexpectedEof, "truncated TDXT header_flags3");
    }

    hdr.format_id = static_cast<std::uint8_t>(raw_fmtflags & 0xFFu);
    hdr.fmt_flags = raw_fmtflags & 0xFFFFFF00u;
    hdr.format_info = lookup_texture_format(hdr.format_id, dialect);
    hdr.pixel_data_offset = 64u;

    const std::size_t payload_avail = data.size() - 64u;
    if (hdr.raw_length == data.size()) {
        hdr.length_includes_header = true;
        hdr.pixel_data_size = payload_avail;
    } else if (static_cast<std::size_t>(hdr.raw_length) == payload_avail) {
        hdr.length_includes_header = false;
        hdr.pixel_data_size = payload_avail;
    } else if (hdr.raw_length >= 64u && static_cast<std::size_t>(hdr.raw_length) <= data.size()) {
        hdr.length_includes_header = true;
        hdr.pixel_data_size = static_cast<std::size_t>(hdr.raw_length) - 64u;
    } else if (static_cast<std::size_t>(hdr.raw_length) <= payload_avail) {
        hdr.length_includes_header = false;
        hdr.pixel_data_size = static_cast<std::size_t>(hdr.raw_length);
    } else {
        return Result<TdxtHeader>::failure(
            ErrorCode::CorruptData, "TDXT raw_length exceeds available buffer size");
    }

    return Result<TdxtHeader>::success(std::move(hdr));
}

}
