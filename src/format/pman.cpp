#include "libafp/format/pman.hpp"

#include "libafp/format/bsi.hpp"

namespace afp::format {

std::uint32_t pman_crc32(ByteSpan bytes) noexcept {
    std::uint32_t r = 0;
    for (std::byte b : bytes) {
        const std::uint8_t v = std::to_integer<std::uint8_t>(b);
        for (unsigned i = 0; i < 6u; ++i) {
            const std::uint32_t poly = (r & 0x80000000u) != 0u ? 0x04C11DB7u : 0u;
            r = poly ^ ((r << 1u) | ((static_cast<std::uint32_t>(v) >> i) & 1u));
        }
    }
    return r;
}

std::uint32_t pman_crc32(std::string_view name) noexcept {
    return pman_crc32(ByteSpan{
        reinterpret_cast<const std::byte*>(name.data()),
        name.size(),
    });
}

Result<PmanTable> parse_pman(
    ByteSpan container_data,
    std::size_t pman_offset,
    bool text_obfuscated,
    bool validate_crc) {
    if (pman_offset > container_data.size() || container_data.size() - pman_offset < 28u) {
        return Result<PmanTable>::failure(
            ErrorCode::UnexpectedEof, "PMAN header exceeds container bounds");
    }

    const std::uint32_t magic_be = load_u32_be(container_data, pman_offset);
    Endian endian = Endian::Little;
    if (magic_be == 0x504D414Eu) {
        endian = Endian::Little;
    } else if (magic_be == 0x4E414D50u) {
        endian = Endian::Big;
    } else {
        return Result<PmanTable>::failure(
            ErrorCode::UnsupportedFormat, "invalid PMAN/NAMP magic");
    }

    BinaryReader reader(container_data, pman_offset + 4u);
    std::uint32_t expect_zero = 0;
    std::uint32_t flags1 = 0;
    std::uint32_t flags2 = 0;
    std::uint32_t num_entries = 0;
    std::uint32_t flags3 = 0;
    std::uint32_t data_offset = 0;

    if (!reader.read_u32(endian, expect_zero) ||
        !reader.read_u32(endian, flags1) ||
        !reader.read_u32(endian, flags2) ||
        !reader.read_u32(endian, num_entries) ||
        !reader.read_u32(endian, flags3) ||
        !reader.read_u32(endian, data_offset)) {
        return Result<PmanTable>::failure(ErrorCode::UnexpectedEof, "truncated PMAN header");
    }

    if (expect_zero != 0u) {
        return Result<PmanTable>::failure(
            ErrorCode::CorruptData, "PMAN reserved field at +0x04 is non-zero");
    }

    PmanTable table;
    table.endian = endian;
    table.flags1 = flags1;
    table.flags2 = flags2;
    table.flags3 = flags3;

    if (num_entries == 0u) {
        return Result<PmanTable>::success(std::move(table));
    }

    if (data_offset > container_data.size() || num_entries > (container_data.size() - data_offset) / 12u) {
        return Result<PmanTable>::failure(
            ErrorCode::UnexpectedEof, "PMAN entry table exceeds container bounds");
    }
    table.entries.reserve(num_entries);
    table.ordered_names.resize(num_entries);

    BinaryReader er(container_data, data_offset);
    for (std::uint32_t i = 0; i < num_entries; ++i) {
        PmanEntry entry;
        if (!er.read_u32(endian, entry.crc) ||
            !er.read_u32(endian, entry.entry_no) ||
            !er.read_u32(endian, entry.name_offset)) {
            return Result<PmanTable>::failure(ErrorCode::UnexpectedEof, "truncated PMAN entry");
        }
        if (entry.entry_no >= num_entries) {
            return Result<PmanTable>::failure(
                ErrorCode::CorruptData, "PMAN entry_no out of range");
        }
        if (entry.name_offset == 0u || entry.name_offset >= container_data.size()) {
            return Result<PmanTable>::failure(
                ErrorCode::CorruptData, "PMAN entry name_offset out of range");
        }

        ByteSpan raw_name;
        if (!er.read_cstr_span(entry.name_offset, raw_name)) {
            return Result<PmanTable>::failure(
                ErrorCode::UnexpectedEof, "PMAN entry name out of range");
        }
        entry.name = descramble_txp2_text(raw_name, text_obfuscated);

        if (validate_crc) {
            const std::uint32_t expected_crc = pman_crc32(entry.name);
            if (expected_crc != entry.crc) {
                return Result<PmanTable>::failure(
                    ErrorCode::CorruptData,
                    "PMAN CRC mismatch for entry '" + entry.name + "'");
            }
        }

        table.ordered_names[entry.entry_no] = entry.name;
        table.entries.push_back(std::move(entry));
    }

    return Result<PmanTable>::success(std::move(table));
}

}
