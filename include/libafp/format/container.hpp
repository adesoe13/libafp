#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

enum class ContainerKind : std::uint8_t {
    Unknown = 0,
    IfsArchive,
    AfpPackage,
    Ap2Stream,
    Txp2Texture,
    TdxtTexture,
    Ge2dGeometry,
    PmanTable,
    KbinXml,
    BsiScript,
};

struct ContainerProbe {
    ContainerKind kind = ContainerKind::Unknown;
    Endian endian = Endian::Little;
    std::uint32_t magic = 0;
    std::size_t byte_size = 0;
};

struct PackageSummary {
    ContainerKind kind = ContainerKind::Unknown;
    Dialect dialect;
    std::size_t byte_size = 0;
    std::vector<std::string> entry_names;
};

[[nodiscard]] ContainerProbe probe_container(ByteSpan data) noexcept;

[[nodiscard]] Result<PackageSummary> inspect_package(ByteSpan data, const Dialect& dialect = {});

}
