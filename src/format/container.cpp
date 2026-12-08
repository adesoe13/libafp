#include "libafp/format/container.hpp"

#include <cstdint>

#include "libafp/format/ap2.hpp"
#include "libafp/format/ge2d.hpp"
#include "libafp/format/ifs.hpp"
#include "libafp/format/kbin.hpp"
#include "libafp/format/txp2.hpp"

namespace afp::format {

namespace {

constexpr std::uint32_t kIfsMagicBe = 0x6CAD8F89u;
constexpr std::uint32_t kTxp2MagicBe = 0x54585032u;
constexpr std::uint32_t kTxp2MagicLe = 0x32505854u;
constexpr std::uint32_t kTdxtMagicLe = 0x54445854u;
constexpr std::uint32_t kTdxtMagicBe = 0x54584454u;
constexpr std::uint32_t kGe2dMagicLe = 0x44324547u;
constexpr std::uint32_t kGe2dMagicBe = 0x47453244u;
constexpr std::uint32_t kPmanMagicLe = 0x504D414Eu;
constexpr std::uint32_t kPmanMagicBe = 0x4E414D50u;

bool is_ap2_magic_le(ByteSpan data) noexcept {
    if (data.size() < 4u) return false;
    const auto b0 = std::to_integer<std::uint8_t>(data[0]);
    const auto b1 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(data[1]) & 0x7Fu);
    const auto b2 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(data[2]) & 0x7Fu);
    const auto b3 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(data[3]) & 0x7Fu);
    return b0 >= 7u && b0 <= 11u && b1 == '2' && b2 == 'P' && b3 == 'A';
}

bool is_ap2_magic_be(ByteSpan data) noexcept {
    if (data.size() < 4u) return false;
    const auto b0 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(data[0]) & 0x7Fu);
    const auto b1 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(data[1]) & 0x7Fu);
    const auto b2 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(data[2]) & 0x7Fu);
    const auto b3 = std::to_integer<std::uint8_t>(data[3]);
    return b0 == 'A' && b1 == 'P' && b2 == '2' && b3 >= 7u && b3 <= 11u;
}

}

ContainerProbe probe_container(ByteSpan data) noexcept {
    ContainerProbe probe;
    probe.byte_size = data.size();
    if (data.size() < 4u) {
        return probe;
    }

    const std::uint32_t magic = load_u32_be(data, 0u);
    probe.magic = magic;

    if (magic == kIfsMagicBe) {
        probe.kind = ContainerKind::IfsArchive;
        probe.endian = Endian::Big;
    } else if (magic == kTxp2MagicBe) {
        probe.kind = ContainerKind::Txp2Texture;
        probe.endian = Endian::Big;
    } else if (magic == kTxp2MagicLe) {
        probe.kind = ContainerKind::Txp2Texture;
        probe.endian = Endian::Little;
    } else if (magic == kTdxtMagicLe) {
        probe.kind = ContainerKind::TdxtTexture;
        probe.endian = Endian::Little;
    } else if (magic == kTdxtMagicBe) {
        probe.kind = ContainerKind::TdxtTexture;
        probe.endian = Endian::Big;
    } else if (magic == kGe2dMagicLe) {
        probe.kind = ContainerKind::Ge2dGeometry;
        probe.endian = Endian::Little;
    } else if (magic == kGe2dMagicBe) {
        probe.kind = ContainerKind::Ge2dGeometry;
        probe.endian = Endian::Big;
    } else if (magic == kPmanMagicLe) {
        probe.kind = ContainerKind::PmanTable;
        probe.endian = Endian::Little;
    } else if (magic == kPmanMagicBe) {
        probe.kind = ContainerKind::PmanTable;
        probe.endian = Endian::Big;
    } else if (is_kbin_binary(data)) {
        probe.kind = ContainerKind::KbinXml;
        probe.endian = Endian::Big;
    } else if (is_ap2_magic_le(data)) {
        probe.kind = ContainerKind::Ap2Stream;
        probe.endian = Endian::Little;
    } else if (is_ap2_magic_be(data)) {
        probe.kind = ContainerKind::Ap2Stream;
        probe.endian = Endian::Big;
    } else {
        probe.kind = ContainerKind::Unknown;
    }

    return probe;
}

Result<PackageSummary> inspect_package(ByteSpan data, const Dialect& dialect) {
    if (data.empty()) {
        return Result<PackageSummary>::failure(ErrorCode::UnexpectedEof, "empty input buffer");
    }

    const ContainerProbe probe = probe_container(data);
    PackageSummary summary;
    summary.kind = probe.kind;
    summary.dialect = dialect;
    summary.byte_size = data.size();

    if (probe.kind == ContainerKind::IfsArchive) {
        auto ifs_res = parse_ifs(data);
        if (!ifs_res.ok()) {
            return Result<PackageSummary>::failure(ifs_res.error.code, ifs_res.error.message);
        }
        summary.entry_names.reserve(ifs_res.value->entries.size());
        for (const auto& entry : ifs_res.value->entries) {
            summary.entry_names.push_back(entry.path);
        }
    } else if (probe.kind == ContainerKind::Txp2Texture) {
        auto txp_res = parse_txp2(data);
        if (!txp_res.ok()) {
            return Result<PackageSummary>::failure(txp_res.error.code, txp_res.error.message);
        }
        for (const auto& t : txp_res.value->textures) summary.entry_names.push_back("tex/" + t.name);
        for (const auto& a : txp_res.value->ap2_clips) summary.entry_names.push_back("afp/" + a.name);
        for (const auto& g : txp_res.value->ge2d_shapes) summary.entry_names.push_back("geo/" + g.name);
    } else if (probe.kind == ContainerKind::Ap2Stream) {
        auto ap2_res = parse_ap2(data, {}, dialect);
        if (!ap2_res.ok()) {
            return Result<PackageSummary>::failure(ap2_res.error.code, ap2_res.error.message);
        }
        if (!ap2_res.value->header.exported_name.empty()) {
            summary.entry_names.push_back(ap2_res.value->header.exported_name);
        }
    }

    return Result<PackageSummary>::success(std::move(summary));
}

}
