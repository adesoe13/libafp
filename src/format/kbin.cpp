#include "libafp/format/kbin.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <numeric>
#include <string>
#include <utility>

namespace afp::format {

namespace {

constexpr std::string_view kSixBitAlphabet =
    "0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ_abcdefghijklmnopqrstuvwxyz";

constexpr std::uint8_t kAttrType = 0x2Eu;
constexpr std::uint8_t kArrayBit = 0x40u;
constexpr std::uint8_t kEndOfNode = 0xFEu;
constexpr std::uint8_t kEndOfDocument = 0xFFu;

enum class BaseKind : std::uint8_t {
    Void,
    SignedInt,
    UnsignedInt,
    Float,
    Double,
    String,
    Binary,
    Ip4,
    Bool,
};

struct TypeMeta {
    BaseKind kind = BaseKind::Void;
    std::uint8_t elem_size = 0;
    std::uint8_t elem_count = 0;
    bool valid = false;
};

[[nodiscard]] TypeMeta lookup_kbin_type(std::uint8_t base_type) noexcept {
    switch (base_type) {
        case 1:  return {BaseKind::Void, 0, 0, true};
        case 2:  return {BaseKind::SignedInt, 1, 1, true};
        case 3:  return {BaseKind::UnsignedInt, 1, 1, true};
        case 4:  return {BaseKind::SignedInt, 2, 1, true};
        case 5:  return {BaseKind::UnsignedInt, 2, 1, true};
        case 6:  return {BaseKind::SignedInt, 4, 1, true};
        case 7:  return {BaseKind::UnsignedInt, 4, 1, true};
        case 8:  return {BaseKind::SignedInt, 8, 1, true};
        case 9:  return {BaseKind::UnsignedInt, 8, 1, true};
        case 10: return {BaseKind::Binary, 0, 1, true};
        case 11: return {BaseKind::String, 0, 1, true};
        case 12: return {BaseKind::Ip4, 4, 1, true};
        case 13: return {BaseKind::UnsignedInt, 4, 1, true};
        case 14: return {BaseKind::Float, 4, 1, true};
        case 15: return {BaseKind::Double, 8, 1, true};

        case 16: return {BaseKind::SignedInt, 1, 2, true};
        case 17: return {BaseKind::UnsignedInt, 1, 2, true};
        case 18: return {BaseKind::SignedInt, 2, 2, true};
        case 19: return {BaseKind::UnsignedInt, 2, 2, true};
        case 20: return {BaseKind::SignedInt, 4, 2, true};
        case 21: return {BaseKind::UnsignedInt, 4, 2, true};
        case 22: return {BaseKind::SignedInt, 8, 2, true};
        case 23: return {BaseKind::UnsignedInt, 8, 2, true};
        case 24: return {BaseKind::Float, 4, 2, true};
        case 25: return {BaseKind::Double, 8, 2, true};

        case 26: return {BaseKind::SignedInt, 1, 3, true};
        case 27: return {BaseKind::UnsignedInt, 1, 3, true};
        case 28: return {BaseKind::SignedInt, 2, 3, true};
        case 29: return {BaseKind::UnsignedInt, 2, 3, true};
        case 30: return {BaseKind::SignedInt, 4, 3, true};
        case 31: return {BaseKind::UnsignedInt, 4, 3, true};
        case 32: return {BaseKind::SignedInt, 8, 3, true};
        case 33: return {BaseKind::UnsignedInt, 8, 3, true};
        case 34: return {BaseKind::Float, 4, 3, true};
        case 35: return {BaseKind::Double, 8, 3, true};

        case 36: return {BaseKind::SignedInt, 1, 4, true};
        case 37: return {BaseKind::UnsignedInt, 1, 4, true};
        case 38: return {BaseKind::SignedInt, 2, 4, true};
        case 39: return {BaseKind::UnsignedInt, 2, 4, true};
        case 40: return {BaseKind::SignedInt, 4, 4, true};
        case 41: return {BaseKind::UnsignedInt, 4, 4, true};
        case 42: return {BaseKind::SignedInt, 8, 4, true};
        case 43: return {BaseKind::UnsignedInt, 8, 4, true};
        case 44: return {BaseKind::Float, 4, 4, true};
        case 45: return {BaseKind::Double, 8, 4, true};

        case 52: return {BaseKind::Bool, 1, 1, true};
        default: return {};
    }
}

class PackedBodyAllocator {
public:
    explicit PackedBodyAllocator(std::size_t size) : slots_(size, 0u) {}

    [[nodiscard]] std::optional<std::size_t> alloc_byte() noexcept {
        for (std::size_t i = last_byte_; i + 4u <= slots_.size(); i += 4u) {
            if (slots_[i] != 0u) {
                if (slots_[i] != 1u) {
                    continue;
                }
                for (std::size_t j = 0; j < 4u; ++j) {
                    if (slots_[i + j] == 0u) {
                        last_byte_ = i;
                        return i + j;
                    }
                    if (slots_[i + j] != 1u) {
                        break;
                    }
                }
            } else {
                last_byte_ = i;
                return i;
            }
        }

        for (std::size_t i = last_byte_; i < slots_.size(); ++i) {
            if (slots_[i] == 0u) {
                return i;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::size_t> alloc_short() noexcept {
        for (std::size_t i = last_short_; i + 4u <= slots_.size(); i += 4u) {
            if (slots_[i] != 0u) {
                if (slots_[i] != 2u) {
                    continue;
                }
                for (std::size_t j = 0; j < 4u; j += 2u) {
                    if (slots_[i + j] == 0u && slots_[i + j + 1u] == 0u) {
                        last_short_ = i;
                        return i + j;
                    }
                    if (slots_[i + j] != 2u || slots_[i + j + 1u] != 2u) {
                        break;
                    }
                }
            } else {
                last_short_ = i;
                return i;
            }
        }
        if (slots_.size() >= 2u) {
            for (std::size_t i = last_short_; i + 2u <= slots_.size(); i += 2u) {
                if (slots_[i] == 0u && slots_[i + 1u] == 0u) {
                    return i;
                }
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::size_t> alloc_int() noexcept {
        for (std::size_t i = last_int_; i + 4u <= slots_.size(); i += 4u) {
            if (slots_[i] == 0u && slots_[i + 1u] == 0u &&
                slots_[i + 2u] == 0u && slots_[i + 3u] == 0u) {
                last_int_ = i;
                return i;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] bool mark_used(std::size_t offset, std::size_t size, std::size_t round_to, std::uint8_t tag) noexcept {
        if (offset > slots_.size() || size > slots_.size() - offset) {
            return false;
        }
        std::size_t padded = size;
        if (round_to > 1u) {
            const std::size_t rem = size % round_to;
            if (rem != 0u) {
                const std::size_t pad = round_to - rem;
                if (pad > slots_.size() - offset - size) {
                    return false;
                }
                padded += pad;
            }
        }
        for (std::size_t i = 0; i < padded; ++i) {
            slots_[offset + i] = tag;
        }
        return true;
    }

private:
    std::vector<std::uint8_t> slots_;
    std::size_t last_byte_ = 0;
    std::size_t last_short_ = 0;
    std::size_t last_int_ = 0;
};

[[nodiscard]] Result<std::string> read_kbin_name(BinaryReader& reader, bool compressed) {
    std::uint8_t first = 0;
    if (!reader.read_u8(first)) {
        return Result<std::string>::failure(ErrorCode::UnexpectedEof, "truncated KBinXML node name length");
    }

    if (!compressed) {
        std::size_t len = 0;
        if (first < 0x40u) {
            return Result<std::string>::failure(ErrorCode::CorruptData, "invalid uncompressed KBinXML name length");
        } else if (first < 0x80u) {
            len = static_cast<std::size_t>(first - 0x3Fu);
        } else {
            std::uint8_t second = 0;
            if (!reader.read_u8(second)) {
                return Result<std::string>::failure(ErrorCode::UnexpectedEof, "truncated extended KBinXML name length");
            }
            const std::uint32_t combined = (static_cast<std::uint32_t>(first) << 8u) | second;
            if (combined < 0x7FBFu) {
                return Result<std::string>::failure(ErrorCode::CorruptData, "invalid extended KBinXML name length");
            }
            len = static_cast<std::size_t>(combined - 0x7FBFu);
        }
        ByteSpan raw;
        if (!reader.read_bytes(len, raw)) {
            return Result<std::string>::failure(ErrorCode::UnexpectedEof, "truncated uncompressed KBinXML name");
        }
        return Result<std::string>::success(
            std::string(reinterpret_cast<const char*>(raw.data()), raw.size()));
    }

    const std::size_t char_count = first;
    const std::size_t byte_len = (char_count * 6u + 7u) / 8u;
    ByteSpan packed;
    if (!reader.read_bytes(byte_len, packed)) {
        return Result<std::string>::failure(ErrorCode::UnexpectedEof, "truncated SixBit KBinXML name");
    }

    std::string out;
    out.reserve(char_count);
    std::uint32_t bit_buf = 0;
    unsigned bits_avail = 0;
    std::size_t byte_idx = 0;

    for (std::size_t i = 0; i < char_count; ++i) {
        while (bits_avail < 6u) {
            const std::uint8_t b = (byte_idx < packed.size())
                                       ? std::to_integer<std::uint8_t>(packed[byte_idx++])
                                       : 0u;
            bit_buf = (bit_buf << 8u) | b;
            bits_avail += 8u;
        }
        bits_avail -= 6u;
        const std::uint32_t idx = (bit_buf >> bits_avail) & 0x3Fu;
        out.push_back(kSixBitAlphabet[idx]);
    }

    return Result<std::string>::success(std::move(out));
}

constexpr std::size_t kMaxXmlDepth = 128;

[[nodiscard]] Result<KbinNode> read_kbin_node(
    BinaryReader& reader,
    std::uint8_t raw_type,
    bool compressed,
    std::size_t depth = 0) {
    if (depth >= kMaxXmlDepth) {
        return Result<KbinNode>::failure(ErrorCode::CorruptData, "KBinXML nesting depth exceeds limit");
    }
    auto name_res = read_kbin_name(reader, compressed);
    if (!name_res.ok()) {
        return Result<KbinNode>::failure(name_res.error.code, name_res.error.message);
    }

    KbinNode node;
    node.name = std::move(*name_res.value);
    node.is_array = (raw_type & kArrayBit) != 0u;
    node.type_id = static_cast<std::uint8_t>(raw_type & 0x3Fu);

    while (true) {
        std::uint8_t next = 0;
        if (!reader.read_u8(next)) {
            return Result<KbinNode>::failure(ErrorCode::UnexpectedEof, "truncated KBinXML node tree");
        }
        if (next == kEndOfNode) {
            return Result<KbinNode>::success(std::move(node));
        }
        if (next == kAttrType) {
            auto key_res = read_kbin_name(reader, compressed);
            if (!key_res.ok()) {
                return Result<KbinNode>::failure(key_res.error.code, key_res.error.message);
            }
            node.attributes.emplace_back(std::move(*key_res.value), std::string{});
        } else {
            auto child_res = read_kbin_node(reader, next, compressed, depth + 1u);
            if (!child_res.ok()) {
                return Result<KbinNode>::failure(child_res.error.code, child_res.error.message);
            }
            node.children.push_back(std::move(*child_res.value));
        }
    }
}

[[nodiscard]] Error read_typed_elements(
    ByteSpan slice,
    const TypeMeta& meta,
    std::size_t count,
    KbinNode& node) {
    BinaryReader br(slice);
    switch (meta.kind) {
        case BaseKind::SignedInt: {
            node.signed_values.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                if (meta.elem_size == 1u) {
                    std::int8_t v = 0;
                    if (!br.read_i8(v)) return Error{ErrorCode::UnexpectedEof, "truncated s8"};
                    node.signed_values.push_back(v);
                } else if (meta.elem_size == 2u) {
                    std::int16_t v = 0;
                    if (!br.read_i16_be(v)) return Error{ErrorCode::UnexpectedEof, "truncated s16"};
                    node.signed_values.push_back(v);
                } else if (meta.elem_size == 4u) {
                    std::int32_t v = 0;
                    if (!br.read_i32_be(v)) return Error{ErrorCode::UnexpectedEof, "truncated s32"};
                    node.signed_values.push_back(v);
                } else {
                    std::int64_t v = 0;
                    if (!br.read_i64_be(v)) return Error{ErrorCode::UnexpectedEof, "truncated s64"};
                    node.signed_values.push_back(v);
                }
            }
            return Error{};
        }
        case BaseKind::UnsignedInt: {
            node.unsigned_values.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                if (meta.elem_size == 1u) {
                    std::uint8_t v = 0;
                    if (!br.read_u8(v)) return Error{ErrorCode::UnexpectedEof, "truncated u8"};
                    node.unsigned_values.push_back(v);
                } else if (meta.elem_size == 2u) {
                    std::uint16_t v = 0;
                    if (!br.read_u16_be(v)) return Error{ErrorCode::UnexpectedEof, "truncated u16"};
                    node.unsigned_values.push_back(v);
                } else if (meta.elem_size == 4u) {
                    std::uint32_t v = 0;
                    if (!br.read_u32_be(v)) return Error{ErrorCode::UnexpectedEof, "truncated u32"};
                    node.unsigned_values.push_back(v);
                } else {
                    std::uint64_t v = 0;
                    if (!br.read_u64_be(v)) return Error{ErrorCode::UnexpectedEof, "truncated u64"};
                    node.unsigned_values.push_back(v);
                }
            }
            return Error{};
        }
        case BaseKind::Bool: {
            node.unsigned_values.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                std::uint8_t v = 0;
                if (!br.read_u8(v)) return Error{ErrorCode::UnexpectedEof, "truncated bool"};
                node.unsigned_values.push_back(v != 0u ? 1u : 0u);
            }
            return Error{};
        }
        case BaseKind::Float: {
            node.float_values.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                float v = 0.0f;
                if (!br.read_f32_be(v)) return Error{ErrorCode::UnexpectedEof, "truncated float"};
                node.float_values.push_back(static_cast<double>(v));
            }
            return Error{};
        }
        case BaseKind::Double: {
            node.float_values.reserve(count);
            for (std::size_t i = 0; i < count; ++i) {
                double v = 0.0;
                if (!br.read_f64_be(v)) return Error{ErrorCode::UnexpectedEof, "truncated double"};
                node.float_values.push_back(v);
            }
            return Error{};
        }
        case BaseKind::Ip4: {
            node.binary_value.assign(slice.begin(), slice.end());
            return Error{};
        }
        default:
            return Error{};
    }
}

[[nodiscard]] Error populate_kbin_body(
    KbinNode& node,
    ByteSpan body,
    PackedBodyAllocator& alloc) {
    const TypeMeta meta = lookup_kbin_type(node.type_id);
    if (!meta.valid) {
        return Error{
            ErrorCode::UnsupportedFormat,
            "unknown KBinXML node type " + std::to_string(node.type_id)};
    }

    if (meta.kind != BaseKind::Void) {
        if (node.is_array) {
            const auto loc = alloc.alloc_int();
            if (!loc.has_value() || *loc > body.size() || body.size() - *loc < 4u) {
                return Error{ErrorCode::UnexpectedEof, "KBinXML array length out of bounds"};
            }
            const std::uint32_t byte_len = load_u32_be(body, *loc);
            if (byte_len > body.size() - (*loc + 4u) ||
                !alloc.mark_used(*loc, static_cast<std::size_t>(byte_len) + 4u, 4u, 4u)) {
                return Error{ErrorCode::UnexpectedEof, "KBinXML array payload out of bounds"};
            }
            const ByteSpan payload = body.subspan(*loc + 4u, byte_len);
            if (meta.elem_size == 0u) {
                node.binary_value.assign(payload.begin(), payload.end());
            } else {
                const std::size_t total_elems = payload.size() / meta.elem_size;
                Error err = read_typed_elements(payload, meta, total_elems, node);
                if (!err.ok()) {
                    return err;
                }
            }
        } else if (meta.kind == BaseKind::String || meta.kind == BaseKind::Binary) {
            const auto loc = alloc.alloc_int();
            if (!loc.has_value() || *loc > body.size() || body.size() - *loc < 4u) {
                return Error{ErrorCode::UnexpectedEof, "KBinXML string/bin length out of bounds"};
            }
            const std::uint32_t byte_len = load_u32_be(body, *loc);
            if (byte_len > body.size() - (*loc + 4u) ||
                !alloc.mark_used(*loc, static_cast<std::size_t>(byte_len) + 4u, 4u, 4u)) {
                return Error{ErrorCode::UnexpectedEof, "KBinXML string/bin payload out of bounds"};
            }
            const ByteSpan payload = body.subspan(*loc + 4u, byte_len);
            if (meta.kind == BaseKind::String) {
                std::size_t str_len = payload.size();
                if (str_len > 0u && payload[str_len - 1u] == std::byte{0}) {
                    --str_len;
                }
                node.string_value.assign(reinterpret_cast<const char*>(payload.data()), str_len);
            } else {
                node.binary_value.assign(payload.begin(), payload.end());
            }
        } else {
            const std::size_t total_size =
                static_cast<std::size_t>(meta.elem_size) * static_cast<std::size_t>(meta.elem_count);
            std::optional<std::size_t> loc;
            std::uint8_t tag = 4u;
            std::size_t round_to = 4u;
            if (total_size == 1u) {
                loc = alloc.alloc_byte();
                tag = 1u;
                round_to = 1u;
            } else if (total_size == 2u) {
                loc = alloc.alloc_short();
                tag = 2u;
                round_to = 2u;
            } else {
                loc = alloc.alloc_int();
                tag = 4u;
                round_to = (total_size < 4u) ? 4u : 1u;
            }
            if (!loc.has_value() || !alloc.mark_used(*loc, total_size, round_to, tag)) {
                return Error{ErrorCode::UnexpectedEof, "KBinXML scalar payload out of bounds"};
            }
            Error err = read_typed_elements(body.subspan(*loc, total_size), meta, meta.elem_count, node);
            if (!err.ok()) {
                return err;
            }
        }
    }

    if (!node.attributes.empty()) {
        std::vector<std::size_t> order(node.attributes.size());
        std::iota(order.begin(), order.end(), 0u);
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return node.attributes[a].first < node.attributes[b].first;
        });

        for (std::size_t idx : order) {
            const auto loc = alloc.alloc_int();
            if (!loc.has_value() || *loc + 4u > body.size()) {
                return Error{ErrorCode::UnexpectedEof, "KBinXML attribute length out of bounds"};
            }
            const std::uint32_t byte_len = load_u32_be(body, *loc);
            if (!alloc.mark_used(*loc, static_cast<std::size_t>(byte_len) + 4u, 4u, 4u)) {
                return Error{ErrorCode::UnexpectedEof, "KBinXML attribute payload out of bounds"};
            }
            const ByteSpan payload = body.subspan(*loc + 4u, byte_len);
            std::size_t str_len = payload.size();
            if (str_len > 0u && payload[str_len - 1u] == std::byte{0}) {
                --str_len;
            }
            node.attributes[idx].second.assign(reinterpret_cast<const char*>(payload.data()), str_len);
        }
    }

    for (KbinNode& child : node.children) {
        Error err = populate_kbin_body(child, body, alloc);
        if (!err.ok()) {
            return err;
        }
    }

    return Error{};
}

class PlainXmlParser {
public:
    explicit PlainXmlParser(std::string_view text) : text_(text) {}

    [[nodiscard]] Result<KbinNode> parse_root() {
        skip_prolog();
        if (pos_ >= text_.size() || text_[pos_] != '<') {
            return Result<KbinNode>::failure(ErrorCode::CorruptData, "expected XML root element");
        }
        return parse_element();
    }

private:
    static std::string unescape_xml(std::string_view s) {
        std::string out;
        out.reserve(s.size());
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '&') {
                const std::size_t semi = s.find(';', i + 1u);
                if (semi != std::string_view::npos) {
                    const std::string_view ent = s.substr(i + 1u, semi - i - 1u);
                    if (ent == "amp") { out.push_back('&'); i = semi; continue; }
                    if (ent == "lt") { out.push_back('<'); i = semi; continue; }
                    if (ent == "gt") { out.push_back('>'); i = semi; continue; }
                    if (ent == "quot") { out.push_back('"'); i = semi; continue; }
                    if (ent == "apos") { out.push_back('\''); i = semi; continue; }
                }
            }
            out.push_back(s[i]);
        }
        return out;
    }

    void skip_ws() {
        while (pos_ < text_.size() &&
               (std::isspace(static_cast<unsigned char>(text_[pos_])) != 0 || text_[pos_] == '\0')) {
            ++pos_;
        }
    }

    void skip_prolog() {
        while (true) {
            skip_ws();
            if (pos_ + 2u <= text_.size() && text_[pos_] == '<' && text_[pos_ + 1u] == '?') {
                const std::size_t end = text_.find("?>", pos_ + 2u);
                pos_ = (end == std::string_view::npos) ? text_.size() : (end + 2u);
            } else if (pos_ + 4u <= text_.size() && text_.substr(pos_, 4u) == "<!--") {
                const std::size_t end = text_.find("-->", pos_ + 4u);
                pos_ = (end == std::string_view::npos) ? text_.size() : (end + 3u);
            } else {
                break;
            }
        }
    }

    [[nodiscard]] std::string read_ident() {
        const std::size_t start = pos_;
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (std::isspace(static_cast<unsigned char>(c)) != 0 ||
                c == '>' || c == '/' || c == '=' || c == '<') {
                break;
            }
            ++pos_;
        }
        return std::string(text_.substr(start, pos_ - start));
    }

    [[nodiscard]] Result<KbinNode> parse_element(std::size_t depth = 0) {
        if (depth >= kMaxXmlDepth) {
            return Result<KbinNode>::failure(ErrorCode::CorruptData, "XML nesting depth exceeds limit");
        }
        if (pos_ >= text_.size() || text_[pos_] != '<') {
            return Result<KbinNode>::failure(ErrorCode::CorruptData, "expected '<' in XML");
        }
        ++pos_;
        KbinNode node;
        node.name = read_ident();
        if (node.name.empty()) {
            return Result<KbinNode>::failure(ErrorCode::CorruptData, "empty XML tag name");
        }

        while (true) {
            skip_ws();
            if (pos_ >= text_.size()) {
                return Result<KbinNode>::failure(ErrorCode::UnexpectedEof, "unterminated XML opening tag");
            }
            if (text_[pos_] == '/') {
                ++pos_;
                if (pos_ >= text_.size() || text_[pos_] != '>') {
                    return Result<KbinNode>::failure(ErrorCode::CorruptData, "malformed self-closing XML tag");
                }
                ++pos_;
                return Result<KbinNode>::success(std::move(node));
            }
            if (text_[pos_] == '>') {
                ++pos_;
                break;
            }

            std::string attr_name = read_ident();
            skip_ws();
            if (pos_ >= text_.size() || text_[pos_] != '=') {
                return Result<KbinNode>::failure(ErrorCode::CorruptData, "expected '=' after XML attribute");
            }
            ++pos_;
            skip_ws();
            if (pos_ >= text_.size() || (text_[pos_] != '"' && text_[pos_] != '\'')) {
                return Result<KbinNode>::failure(ErrorCode::CorruptData, "expected quoted XML attribute value");
            }
            const char quote = text_[pos_++];
            const std::size_t val_start = pos_;
            while (pos_ < text_.size() && text_[pos_] != quote) {
                ++pos_;
            }
            if (pos_ >= text_.size()) {
                return Result<KbinNode>::failure(ErrorCode::UnexpectedEof, "unterminated XML attribute value");
            }
            std::string attr_val = unescape_xml(text_.substr(val_start, pos_ - val_start));
            ++pos_;

            if (attr_name == "__type") {
                if (attr_val == "3s32") node.type_id = 30;
                else if (attr_val == "s32") node.type_id = 6;
                else if (attr_val == "u32") node.type_id = 7;
                else if (attr_val == "u16") node.type_id = 5;
                else if (attr_val == "s16") node.type_id = 4;
                else if (attr_val == "4s16") node.type_id = 38;
                else if (attr_val == "4u16") node.type_id = 39;
                else if (attr_val == "str") node.type_id = 11;
            }
            node.attributes.emplace_back(std::move(attr_name), std::move(attr_val));
        }

        std::string text_accum;
        while (pos_ < text_.size()) {
            if (text_[pos_] == '<') {
                if (pos_ + 4u <= text_.size() && text_.substr(pos_, 4u) == "<!--") {
                    const std::size_t end = text_.find("-->", pos_ + 4u);
                    pos_ = (end == std::string_view::npos) ? text_.size() : (end + 3u);
                    continue;
                }
                if (pos_ + 2u <= text_.size() && text_[pos_ + 1u] == '/') {
                    pos_ += 2u;
                    const std::string close_name = read_ident();
                    skip_ws();
                    if (pos_ < text_.size() && text_[pos_] == '>') {
                        ++pos_;
                    }
                    if (close_name != node.name) {
                        return Result<KbinNode>::failure(
                            ErrorCode::CorruptData,
                            "mismatched XML closing tag: </" + close_name + "> for <" + node.name + ">");
                    }
                    break;
                }
                auto child_res = parse_element(depth + 1u);
                if (!child_res.ok()) {
                    return child_res;
                }
                node.children.push_back(std::move(*child_res.value));
            } else {
                const std::size_t next_lt = text_.find('<', pos_);
                const std::size_t end = (next_lt == std::string_view::npos) ? text_.size() : next_lt;
                text_accum.append(text_.substr(pos_, end - pos_));
                pos_ = end;
            }
        }

        std::size_t s = 0;
        while (s < text_accum.size() && std::isspace(static_cast<unsigned char>(text_accum[s])) != 0) {
            ++s;
        }
        std::size_t e = text_accum.size();
        while (e > s && std::isspace(static_cast<unsigned char>(text_accum[e - 1u])) != 0) {
            --e;
        }
        if (e > s) {
            node.string_value = unescape_xml(std::string_view(text_accum).substr(s, e - s));
        }

        return Result<KbinNode>::success(std::move(node));
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

}

std::optional<std::string_view> KbinNode::attribute(std::string_view key) const noexcept {
    for (const auto& [k, v] : attributes) {
        if (k == key) {
            return std::string_view{v};
        }
    }
    return std::nullopt;
}

const KbinNode* KbinNode::find_child(std::string_view child_name) const noexcept {
    for (const auto& child : children) {
        if (child.name == child_name) {
            return &child;
        }
    }
    return nullptr;
}

std::vector<std::int32_t> KbinNode::as_i32_list() const {
    std::vector<std::int32_t> out;
    if (!signed_values.empty()) {
        out.reserve(signed_values.size());
        for (std::int64_t v : signed_values) {
            out.push_back(static_cast<std::int32_t>(v));
        }
        return out;
    }
    if (!unsigned_values.empty()) {
        out.reserve(unsigned_values.size());
        for (std::uint64_t v : unsigned_values) {
            out.push_back(static_cast<std::int32_t>(v));
        }
        return out;
    }
    if (!string_value.empty()) {
        const char* p = string_value.data();
        const char* end = p + string_value.size();
        while (p < end) {
            while (p < end && std::isspace(static_cast<unsigned char>(*p)) != 0) {
                ++p;
            }
            if (p >= end) {
                break;
            }
            std::int32_t v = 0;
            auto res = std::from_chars(p, end, v);
            if (res.ec != std::errc{}) {
                break;
            }
            out.push_back(v);
            p = res.ptr;
        }
    }
    return out;
}

bool is_kbin_binary(ByteSpan data) noexcept {
    if (data.size() < 8u) {
        return false;
    }
    const std::uint8_t magic = std::to_integer<std::uint8_t>(data[0]);
    const std::uint8_t contents = std::to_integer<std::uint8_t>(data[1]);
    const std::uint8_t enc = std::to_integer<std::uint8_t>(data[2]);
    const std::uint8_t enc_inv = std::to_integer<std::uint8_t>(data[3]);
    if (magic != 0xA0u) {
        return false;
    }
    if (contents != 0x42u && contents != 0x43u && contents != 0x45u && contents != 0x46u) {
        return false;
    }
    if (static_cast<std::uint8_t>(~enc) != enc_inv) {
        return false;
    }
    return true;
}

Result<KbinDocument> parse_kbin(ByteSpan data) {
    if (!is_kbin_binary(data)) {
        return Result<KbinDocument>::failure(ErrorCode::UnsupportedFormat, "not a valid KBinXML binary header");
    }

    const std::uint8_t contents = std::to_integer<std::uint8_t>(data[1]);
    const std::uint8_t enc_raw = std::to_integer<std::uint8_t>(data[2]);
    const bool compressed = (contents == 0x42u || contents == 0x43u);

    KbinEncoding encoding = KbinEncoding::Utf8;
    switch (enc_raw) {
        case 0x00u: encoding = KbinEncoding::Ascii; break;
        case 0x20u: encoding = KbinEncoding::ShiftJisLegacy; break;
        case 0x40u: encoding = KbinEncoding::Iso8859_1; break;
        case 0x60u: encoding = KbinEncoding::EucJp; break;
        case 0x80u: encoding = KbinEncoding::ShiftJis; break;
        case 0xA0u: encoding = KbinEncoding::Utf8; break;
        default:
            return Result<KbinDocument>::failure(
                ErrorCode::UnsupportedFormat,
                "unknown KBinXML encoding byte " + std::to_string(enc_raw));
    }

    BinaryReader reader(data, 4u);
    std::uint32_t header_length = 0;
    if (!reader.read_u32_be(header_length)) {
        return Result<KbinDocument>::failure(ErrorCode::UnexpectedEof, "truncated KBinXML header length");
    }
    const std::size_t body_len_offset = 8u + static_cast<std::size_t>(header_length);
    if (body_len_offset > data.size()) {
        return Result<KbinDocument>::failure(ErrorCode::UnexpectedEof, "KBinXML header_length exceeds buffer");
    }

    std::uint8_t root_type = 0;
    if (!reader.read_u8(root_type)) {
        return Result<KbinDocument>::failure(ErrorCode::UnexpectedEof, "truncated KBinXML root node type");
    }

    auto root_res = read_kbin_node(reader, root_type, compressed);
    if (!root_res.ok()) {
        return Result<KbinDocument>::failure(root_res.error.code, root_res.error.message);
    }

    std::uint8_t eod = 0;
    if (!reader.read_u8(eod) || eod != kEndOfDocument) {
        return Result<KbinDocument>::failure(ErrorCode::CorruptData, "missing KBinXML END_OF_DOCUMENT marker");
    }

    KbinDocument doc;
    doc.encoding = encoding;
    doc.is_binary = true;
    doc.compressed_names = compressed;
    doc.root = std::move(*root_res.value);

    if (body_len_offset + 4u <= data.size()) {
        const std::uint32_t body_length = load_u32_be(data, body_len_offset);
        if (body_length > 0u) {
            if (static_cast<std::size_t>(body_length) > data.size() - (body_len_offset + 4u)) {
                return Result<KbinDocument>::failure(
                    ErrorCode::UnexpectedEof, "KBinXML body_length exceeds buffer");
            }
            const ByteSpan body = data.subspan(body_len_offset + 4u, body_length);
            PackedBodyAllocator alloc(body.size());
            Error err = populate_kbin_body(doc.root, body, alloc);
            if (!err.ok()) {
                return Result<KbinDocument>::failure(err.code, err.message);
            }
        }
    }

    return Result<KbinDocument>::success(std::move(doc));
}

Result<KbinDocument> parse_plain_xml(std::string_view xml_text) {

    const std::size_t nul_pos = xml_text.find('\0');
    if (nul_pos != std::string_view::npos) {
        xml_text = xml_text.substr(0u, nul_pos);
    }

    PlainXmlParser parser(xml_text);
    auto root_res = parser.parse_root();
    if (!root_res.ok()) {
        return Result<KbinDocument>::failure(root_res.error.code, root_res.error.message);
    }

    KbinDocument doc;
    doc.encoding = KbinEncoding::Utf8;
    doc.is_binary = false;
    doc.compressed_names = false;
    doc.root = std::move(*root_res.value);
    return Result<KbinDocument>::success(std::move(doc));
}

Result<KbinDocument> parse_kbin_or_xml(ByteSpan data) {
    if (is_kbin_binary(data)) {
        return parse_kbin(data);
    }
    return parse_plain_xml(
        std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
}

}
