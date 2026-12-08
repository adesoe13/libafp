#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

#include "libafp/types.hpp"

namespace afp::format {

using ByteSpan = std::span<const std::byte>;

enum class Endian : std::uint8_t {
    Little = 0,
    Big = 1,
};

class BinaryReader {
public:
    explicit constexpr BinaryReader(ByteSpan data, std::size_t offset = 0) noexcept
        : data_(data), pos_(offset <= data.size() ? offset : data.size()) {}

    [[nodiscard]] constexpr std::size_t offset() const noexcept { return pos_; }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return data_.size(); }
    [[nodiscard]] constexpr std::size_t remaining() const noexcept { return data_.size() - pos_; }
    [[nodiscard]] constexpr bool eof() const noexcept { return pos_ >= data_.size(); }
    [[nodiscard]] constexpr ByteSpan data() const noexcept { return data_; }

    [[nodiscard]] constexpr bool seek(std::size_t new_pos) noexcept {
        if (new_pos > data_.size()) {
            return false;
        }
        pos_ = new_pos;
        return true;
    }

    [[nodiscard]] constexpr bool skip(std::size_t count) noexcept {
        if (count > remaining()) {
            return false;
        }
        pos_ += count;
        return true;
    }

    [[nodiscard]] constexpr bool align4() noexcept {
        const std::size_t rem = pos_ & 3u;
        if (rem == 0u) {
            return true;
        }
        return skip(4u - rem);
    }

    [[nodiscard]] constexpr bool align4_from(std::size_t base) noexcept {
        if (pos_ < base) {
            return false;
        }
        const std::size_t rel = pos_ - base;
        const std::size_t rem = rel & 3u;
        if (rem == 0u) {
            return true;
        }
        return skip(4u - rem);
    }

    [[nodiscard]] bool read_u8(std::uint8_t& out) noexcept {
        if (remaining() < 1u) {
            return false;
        }
        out = std::to_integer<std::uint8_t>(data_[pos_++]);
        return true;
    }

    [[nodiscard]] bool read_i8(std::int8_t& out) noexcept {
        std::uint8_t v = 0;
        if (!read_u8(v)) {
            return false;
        }
        out = static_cast<std::int8_t>(v);
        return true;
    }

    [[nodiscard]] bool read_u16_le(std::uint16_t& out) noexcept {
        if (remaining() < 2u) {
            return false;
        }
        const auto b0 = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(data_[pos_]));
        const auto b1 = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(data_[pos_ + 1u]));
        pos_ += 2u;
        out = static_cast<std::uint16_t>(b0 | (b1 << 8u));
        return true;
    }

    [[nodiscard]] bool read_u16_be(std::uint16_t& out) noexcept {
        if (remaining() < 2u) {
            return false;
        }
        const auto b0 = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(data_[pos_]));
        const auto b1 = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(data_[pos_ + 1u]));
        pos_ += 2u;
        out = static_cast<std::uint16_t>((b0 << 8u) | b1);
        return true;
    }

    [[nodiscard]] bool read_u16(Endian e, std::uint16_t& out) noexcept {
        return e == Endian::Little ? read_u16_le(out) : read_u16_be(out);
    }

    [[nodiscard]] bool read_i16_le(std::int16_t& out) noexcept {
        std::uint16_t v = 0;
        if (!read_u16_le(v)) {
            return false;
        }
        out = static_cast<std::int16_t>(v);
        return true;
    }

    [[nodiscard]] bool read_i16_be(std::int16_t& out) noexcept {
        std::uint16_t v = 0;
        if (!read_u16_be(v)) {
            return false;
        }
        out = static_cast<std::int16_t>(v);
        return true;
    }

    [[nodiscard]] bool read_i16(Endian e, std::int16_t& out) noexcept {
        return e == Endian::Little ? read_i16_le(out) : read_i16_be(out);
    }

    [[nodiscard]] bool read_u32_le(std::uint32_t& out) noexcept {
        if (remaining() < 4u) {
            return false;
        }
        const auto b0 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data_[pos_]));
        const auto b1 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data_[pos_ + 1u]));
        const auto b2 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data_[pos_ + 2u]));
        const auto b3 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data_[pos_ + 3u]));
        pos_ += 4u;
        out = b0 | (b1 << 8u) | (b2 << 16u) | (b3 << 24u);
        return true;
    }

    [[nodiscard]] bool read_u32_be(std::uint32_t& out) noexcept {
        if (remaining() < 4u) {
            return false;
        }
        const auto b0 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data_[pos_]));
        const auto b1 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data_[pos_ + 1u]));
        const auto b2 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data_[pos_ + 2u]));
        const auto b3 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data_[pos_ + 3u]));
        pos_ += 4u;
        out = (b0 << 24u) | (b1 << 16u) | (b2 << 8u) | b3;
        return true;
    }

    [[nodiscard]] bool read_u32(Endian e, std::uint32_t& out) noexcept {
        return e == Endian::Little ? read_u32_le(out) : read_u32_be(out);
    }

    [[nodiscard]] bool read_i32_le(std::int32_t& out) noexcept {
        std::uint32_t v = 0;
        if (!read_u32_le(v)) {
            return false;
        }
        out = static_cast<std::int32_t>(v);
        return true;
    }

    [[nodiscard]] bool read_i32_be(std::int32_t& out) noexcept {
        std::uint32_t v = 0;
        if (!read_u32_be(v)) {
            return false;
        }
        out = static_cast<std::int32_t>(v);
        return true;
    }

    [[nodiscard]] bool read_i32(Endian e, std::int32_t& out) noexcept {
        return e == Endian::Little ? read_i32_le(out) : read_i32_be(out);
    }

    [[nodiscard]] bool read_u64_le(std::uint64_t& out) noexcept {
        std::uint32_t lo = 0;
        std::uint32_t hi = 0;
        if (remaining() < 8u || !read_u32_le(lo) || !read_u32_le(hi)) {
            return false;
        }
        out = static_cast<std::uint64_t>(lo) | (static_cast<std::uint64_t>(hi) << 32u);
        return true;
    }

    [[nodiscard]] bool read_u64_be(std::uint64_t& out) noexcept {
        std::uint32_t hi = 0;
        std::uint32_t lo = 0;
        if (remaining() < 8u || !read_u32_be(hi) || !read_u32_be(lo)) {
            return false;
        }
        out = (static_cast<std::uint64_t>(hi) << 32u) | static_cast<std::uint64_t>(lo);
        return true;
    }

    [[nodiscard]] bool read_i64_le(std::int64_t& out) noexcept {
        std::uint64_t v = 0;
        if (!read_u64_le(v)) {
            return false;
        }
        out = static_cast<std::int64_t>(v);
        return true;
    }

    [[nodiscard]] bool read_i64_be(std::int64_t& out) noexcept {
        std::uint64_t v = 0;
        if (!read_u64_be(v)) {
            return false;
        }
        out = static_cast<std::int64_t>(v);
        return true;
    }

    [[nodiscard]] bool read_f32_le(float& out) noexcept {
        std::uint32_t bits = 0;
        if (!read_u32_le(bits)) {
            return false;
        }
        out = std::bit_cast<float>(bits);
        return true;
    }

    [[nodiscard]] bool read_f32_be(float& out) noexcept {
        std::uint32_t bits = 0;
        if (!read_u32_be(bits)) {
            return false;
        }
        out = std::bit_cast<float>(bits);
        return true;
    }

    [[nodiscard]] bool read_f32(Endian e, float& out) noexcept {
        return e == Endian::Little ? read_f32_le(out) : read_f32_be(out);
    }

    [[nodiscard]] bool read_f64_be(double& out) noexcept {
        std::uint64_t bits = 0;
        if (!read_u64_be(bits)) {
            return false;
        }
        out = std::bit_cast<double>(bits);
        return true;
    }

    [[nodiscard]] bool read_bytes(std::size_t count, ByteSpan& out) noexcept {
        if (count > remaining()) {
            return false;
        }
        out = data_.subspan(pos_, count);
        pos_ += count;
        return true;
    }

    [[nodiscard]] bool read_cstr_span(std::size_t start_offset, ByteSpan& out) const noexcept {
        if (start_offset >= data_.size()) {
            return false;
        }
        std::size_t end = start_offset;
        while (end < data_.size() && data_[end] != std::byte{0}) {
            ++end;
        }
        out = data_.subspan(start_offset, end - start_offset);
        return true;
    }

    [[nodiscard]] std::string read_cstr_at(std::size_t start_offset) const {
        ByteSpan span;
        if (!read_cstr_span(start_offset, span)) {
            return {};
        }
        return std::string(reinterpret_cast<const char*>(span.data()), span.size());
    }

private:
    ByteSpan data_;
    std::size_t pos_ = 0;
};

[[nodiscard]] inline std::uint16_t load_u16_le(ByteSpan data, std::size_t off) noexcept {
    const auto b0 = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(data[off]));
    const auto b1 = static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(data[off + 1u]));
    return static_cast<std::uint16_t>(b0 | (b1 << 8u));
}

[[nodiscard]] inline std::uint32_t load_u32_be(ByteSpan data, std::size_t off) noexcept {
    const auto b0 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[off]));
    const auto b1 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[off + 1u]));
    const auto b2 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[off + 2u]));
    const auto b3 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[off + 3u]));
    return (b0 << 24u) | (b1 << 16u) | (b2 << 8u) | b3;
}

[[nodiscard]] inline std::uint32_t load_u32_le(ByteSpan data, std::size_t off) noexcept {
    const auto b0 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[off]));
    const auto b1 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[off + 1u]));
    const auto b2 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[off + 2u]));
    const auto b3 = static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(data[off + 3u]));
    return b0 | (b1 << 8u) | (b2 << 16u) | (b3 << 24u);
}

}
