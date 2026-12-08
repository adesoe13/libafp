#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libafp/format/binary_reader.hpp"
#include "libafp/types.hpp"

namespace afp::format {

enum class KbinEncoding : std::uint8_t {
    Ascii = 0x00,
    ShiftJisLegacy = 0x20,
    Iso8859_1 = 0x40,
    EucJp = 0x60,
    ShiftJis = 0x80,
    Utf8 = 0xA0,
};

struct KbinNode {
    std::string name;
    std::uint8_t type_id = 1;
    bool is_array = false;

    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<std::int64_t> signed_values;
    std::vector<std::uint64_t> unsigned_values;
    std::vector<double> float_values;
    std::string string_value;
    std::vector<std::byte> binary_value;
    std::vector<KbinNode> children;

    [[nodiscard]] std::optional<std::string_view> attribute(std::string_view key) const noexcept;
    [[nodiscard]] const KbinNode* find_child(std::string_view child_name) const noexcept;
    [[nodiscard]] std::vector<std::int32_t> as_i32_list() const;
};

struct KbinDocument {
    KbinEncoding encoding = KbinEncoding::Utf8;
    bool is_binary = false;
    bool compressed_names = false;
    KbinNode root;
};

[[nodiscard]] bool is_kbin_binary(ByteSpan data) noexcept;

[[nodiscard]] Result<KbinDocument> parse_kbin(ByteSpan data);

[[nodiscard]] Result<KbinDocument> parse_plain_xml(std::string_view xml_text);

[[nodiscard]] Result<KbinDocument> parse_kbin_or_xml(ByteSpan data);

}
