#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "libafp/libafp.hpp"

namespace synthetic {

inline void push_u8(std::vector<std::byte>& out, std::uint8_t v) { out.push_back(static_cast<std::byte>(v)); }
inline void push_i8(std::vector<std::byte>& out, std::int8_t v) { push_u8(out, static_cast<std::uint8_t>(v)); }
inline void push_u16_le(std::vector<std::byte>& out, std::uint16_t v) {
    push_u8(out, static_cast<std::uint8_t>(v & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
}
inline void push_i16_le(std::vector<std::byte>& out, std::int16_t v) { push_u16_le(out, static_cast<std::uint16_t>(v)); }
inline void push_u16_be(std::vector<std::byte>& out, std::uint16_t v) {
    push_u8(out, static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>(v & 0xFFu));
}
inline void push_i16_be(std::vector<std::byte>& out, std::int16_t v) { push_u16_be(out, static_cast<std::uint16_t>(v)); }
inline void push_u32_le(std::vector<std::byte>& out, std::uint32_t v) {
    push_u8(out, static_cast<std::uint8_t>((v >> 0u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
}
inline void push_i32_le(std::vector<std::byte>& out, std::int32_t v) { push_u32_le(out, static_cast<std::uint32_t>(v)); }
inline void push_u32_be(std::vector<std::byte>& out, std::uint32_t v) {
    push_u8(out, static_cast<std::uint8_t>((v >> 24u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 16u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    push_u8(out, static_cast<std::uint8_t>(v & 0xFFu));
}
inline void push_i32_be(std::vector<std::byte>& out, std::int32_t v) { push_u32_be(out, static_cast<std::uint32_t>(v)); }
inline void push_f32_le(std::vector<std::byte>& out, float v) { push_u32_le(out, std::bit_cast<std::uint32_t>(v)); }
inline void push_f32_be(std::vector<std::byte>& out, float v) { push_u32_be(out, std::bit_cast<std::uint32_t>(v)); }
inline void push_str(std::vector<std::byte>& out, std::string_view s) {
    for (char c : s) out.push_back(static_cast<std::byte>(static_cast<unsigned char>(c)));
}
inline void push_align4(std::vector<std::byte>& out) {
    while ((out.size() & 3u) != 0u) out.push_back(std::byte{0});
}

[[nodiscard]] inline std::uint32_t fixed_16_16(float v) {
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(v * 65536.0f));
}

[[nodiscard]] inline std::uint32_t pack_place_rgba(const std::array<float, 4>& c) {
    const auto channel = [](float v) {
        return static_cast<std::uint32_t>(std::clamp(static_cast<int>(v * 255.0f), 0, 255));
    };
    return (channel(c[0]) << 24u) | (channel(c[1]) << 16u) | (channel(c[2]) << 8u) | channel(c[3]);
}

struct TestStrings {
    std::vector<std::byte> table{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0}};
    std::map<std::string, std::uint16_t> refs;

    [[nodiscard]] std::uint16_t add(std::string_view s) {
        const std::string key(s);
        const auto it = refs.find(key);
        if (it != refs.end()) return it->second;
        push_align4(table);
        const auto off = static_cast<std::uint32_t>(table.size());
        push_str(table, s);
        push_u8(table, 0u);
        const auto packed = afp::format::encode_packed_string_ref(off);
        const std::uint16_t ref = packed.ok() ? *packed.value : 0u;
        refs.emplace(key, ref);
        return ref;
    }

    [[nodiscard]] std::vector<std::byte> obfuscated() const {
        auto out = table;
        for (std::size_t i = 0; i < out.size(); ++i) {
            const auto v = std::to_integer<std::uint8_t>(out[i]);
            out[i] = static_cast<std::byte>(static_cast<std::uint8_t>(v + ((0x80u + i) & 0xFFu)));
        }
        return out;
    }
};

struct TestBlock {
    std::vector<std::byte> tags;
    std::vector<std::uint32_t> frames;
    std::uint32_t tag_count = 0;
    std::uint32_t frame_start = 0;

    void tag(std::uint16_t id, const std::vector<std::byte>& payload) {
        push_u32_le(tags, (static_cast<std::uint32_t>(id) << 22u) |
                              static_cast<std::uint32_t>(payload.size()));
        tags.insert(tags.end(), payload.begin(), payload.end());
        push_align4(tags);
        ++tag_count;
    }

    void end_frame() {
        frames.push_back(((tag_count - frame_start) << 20u) | frame_start);
        frame_start = tag_count;
    }

    [[nodiscard]] std::vector<std::byte> finish() const {
        std::vector<std::byte> out;
        const std::uint32_t labels_rel = 24u;
        const std::uint32_t frames_rel = labels_rel;
        const std::uint32_t tags_rel = frames_rel + static_cast<std::uint32_t>(frames.size()) * 4u;
        push_u16_le(out, 0u);
        push_u16_le(out, 0u);
        push_u32_le(out, static_cast<std::uint32_t>(frames.size()));
        push_u32_le(out, tag_count);
        push_u32_le(out, labels_rel);
        push_u32_le(out, frames_rel);
        push_u32_le(out, tags_rel);
        for (const auto w : frames) push_u32_le(out, w);
        out.insert(out.end(), tags.begin(), tags.end());
        return out;
    }
};

struct PlaceOpts {
    bool update = false;
    bool has_char = true;
    std::uint16_t char_id = 0;
    std::uint16_t object_id = 0;
    std::optional<std::uint16_t> name_ref;
    std::optional<std::uint16_t> clip_depth;
    std::optional<std::uint8_t> blend;
    std::optional<std::array<std::int32_t, 2>> scale;
    std::optional<std::array<std::int32_t, 2>> translate;
    std::optional<std::array<float, 4>> color_mul;
    std::optional<std::array<float, 4>> color_add;
    std::optional<std::vector<std::byte>> event_bytecode;
    std::vector<std::byte> filters;
    bool enable_3d = false;
    std::optional<std::int32_t> tz;
    std::optional<std::array<float, 9>> matrix_3x3;
    std::optional<std::array<std::int16_t, 3>> hsl;
    bool hsl_mono = false;
    std::vector<std::byte> vector_mask_payload;
    std::vector<std::byte> colored_mask_payload;
};

[[nodiscard]] inline std::vector<std::byte> build_place(std::uint16_t depth, const PlaceOpts& o) {
    std::uint32_t f1 = 0;
    if (o.update) f1 |= 0x1u;
    if (o.has_char) f1 |= 0x2u;
    if (o.name_ref.has_value()) f1 |= 0x20u;
    if (o.clip_depth.has_value()) f1 |= 0x40u;
    if (o.blend.has_value()) f1 |= 0x20000u;
    if (o.scale.has_value()) f1 |= 0x100u;
    if (o.translate.has_value()) f1 |= 0x400u;
    if (o.color_mul.has_value()) f1 |= 0x2000u;
    if (o.color_add.has_value()) f1 |= 0x4000u;
    if (o.event_bytecode.has_value()) f1 |= 0x80u;
    if (!o.filters.empty()) f1 |= 0x10000u;
    if (o.enable_3d) f1 |= 0x4000000u;
    if (o.tz.has_value()) f1 |= 0x8000000u;
    if (o.matrix_3x3.has_value()) f1 |= 0x10000000u;
    if (o.hsl.has_value()) f1 |= 0x20000000u;
    std::uint32_t f2 = 0;
    if (!o.vector_mask_payload.empty()) f2 |= 0x8u;
    if (!o.colored_mask_payload.empty()) f2 |= 0x40u;
    if (o.hsl_mono) f2 |= 0x1u;
    if (f2 != 0u) f1 |= 0x80000000u;

    std::vector<std::byte> p;
    push_u32_le(p, f1);
    push_u16_le(p, depth);
    push_u16_le(p, o.object_id);
    if (f2 != 0u) push_u32_le(p, f2);
    if (o.has_char) push_u16_le(p, o.char_id);
    if (o.name_ref.has_value()) push_u16_le(p, *o.name_ref);
    if (o.clip_depth.has_value()) push_u16_le(p, *o.clip_depth);
    if (o.blend.has_value()) push_u8(p, *o.blend);
    push_align4(p);

    if (o.scale.has_value()) {
        push_i32_le(p, (*o.scale)[0]);
        push_i32_le(p, (*o.scale)[1]);
    }
    if (o.translate.has_value()) {
        push_i32_le(p, (*o.translate)[0]);
        push_i32_le(p, (*o.translate)[1]);
    }
    if (o.color_mul.has_value()) push_u32_le(p, pack_place_rgba(*o.color_mul));
    if (o.color_add.has_value()) push_u32_le(p, pack_place_rgba(*o.color_add));

    if (o.event_bytecode.has_value()) {
        const auto& bc = *o.event_bytecode;

        const std::uint32_t event_size = static_cast<std::uint32_t>(20u + bc.size());
        push_u32_le(p, 0x2u);
        push_u32_le(p, event_size);
        push_u16_le(p, 0u);
        push_u16_le(p, 1u);
        push_u32_le(p, 0x2u);
        push_u8(p, 0u);
        push_u8(p, 0u);
        push_u16_le(p, 8u);
        p.insert(p.end(), bc.begin(), bc.end());
    }
    if (!o.filters.empty()) p.insert(p.end(), o.filters.begin(), o.filters.end());
    push_align4(p);

    if (o.tz.has_value()) push_i32_le(p, *o.tz);
    if (o.matrix_3x3.has_value()) {
        for (float v : *o.matrix_3x3) push_i32_le(p, static_cast<std::int32_t>(v * 1024.0f));
    }
    if (o.hsl.has_value()) {
        push_i16_le(p, (*o.hsl)[0]);
        push_i8(p, static_cast<std::int8_t>((*o.hsl)[1]));
        push_i8(p, static_cast<std::int8_t>((*o.hsl)[2]));
    }
    if (!o.vector_mask_payload.empty()) p.insert(p.end(), o.vector_mask_payload.begin(), o.vector_mask_payload.end());
    push_align4(p);
    if (!o.colored_mask_payload.empty()) p.insert(p.end(), o.colored_mask_payload.begin(), o.colored_mask_payload.end());
    return p;
}

[[nodiscard]] inline std::vector<std::byte> shape_def(std::uint16_t shape_id) {
    std::vector<std::byte> p;
    push_u16_le(p, 0u);
    push_u16_le(p, shape_id);
    return p;
}

[[nodiscard]] inline std::vector<std::byte> sprite_def(std::uint16_t sprite_id, const std::vector<std::byte>& block) {
    std::vector<std::byte> p;
    push_u16_le(p, 0u);
    push_u16_le(p, sprite_id);
    p.insert(p.end(), block.begin(), block.end());
    return p;
}

[[nodiscard]] inline std::vector<std::byte> remove_tag(std::uint16_t object_id, std::uint16_t depth) {
    std::vector<std::byte> p;
    push_u16_le(p, object_id);
    push_u16_le(p, depth);
    return p;
}

[[nodiscard]] inline std::vector<std::byte> camera_tag(std::uint16_t camera_id,
                                                       std::optional<std::array<std::int32_t, 3>> center_twips,
                                                       std::optional<std::int32_t> focal_twips) {
    std::vector<std::byte> p;
    push_u16_le(p, (center_twips ? 0x1u : 0u) | (focal_twips ? 0x2u : 0u));
    push_u16_le(p, camera_id);
    if (center_twips) {
        push_i32_le(p, (*center_twips)[0]);
        push_i32_le(p, (*center_twips)[1]);
        push_i32_le(p, (*center_twips)[2]);
    }
    if (focal_twips) push_i32_le(p, *focal_twips);
    return p;
}

[[nodiscard]] inline std::vector<std::byte> image_def(std::uint16_t image_id, std::uint16_t name_ref) {
    std::vector<std::byte> p;
    push_u32_le(p, 0u);
    push_u16_le(p, image_id);
    push_u16_le(p, name_ref);
    return p;
}

struct MovieOpts {
    std::uint16_t width = 1280;
    std::uint16_t height = 720;
    std::optional<std::array<std::uint8_t, 4>> bg_rgba;
    std::vector<std::byte> init_bytecode;
};

[[nodiscard]] inline std::vector<std::byte> assemble_movie(
    TestStrings& ts, std::string_view export_name, float fps, const std::vector<std::byte>& root,
    const MovieOpts& opts = {}) {
    const std::uint16_t name_ref = ts.add(export_name);
    const auto strtab = ts.obfuscated();
    const bool has_init = !opts.init_bytecode.empty();
    const std::uint32_t strtab_off = has_init ? 60u : 56u;
    const std::uint32_t root_off = strtab_off + static_cast<std::uint32_t>(strtab.size());
    const std::uint32_t init_off = root_off + static_cast<std::uint32_t>(root.size());

    const std::uint32_t total = init_off + (has_init ? 16u + static_cast<std::uint32_t>(opts.init_bytecode.size()) : 0u);
    std::uint32_t flags = 0x2u;
    if (opts.bg_rgba.has_value()) flags |= 0x1u;
    if (has_init) flags |= 0x4u;

    std::vector<std::byte> m;
    push_u8(m, 10u);
    push_u8(m, static_cast<std::uint8_t>('2' | 0x80u));
    push_u8(m, static_cast<std::uint8_t>('P' | 0x80u));
    push_u8(m, static_cast<std::uint8_t>('A' | 0x80u));
    push_u32_le(m, total);
    push_u16_le(m, 0x200u);
    push_u16_le(m, name_ref);
    push_u32_le(m, flags);
    push_u16_le(m, 0u);
    push_u16_le(m, opts.width);
    push_u16_le(m, 0u);
    push_u16_le(m, opts.height);
    push_i32_le(m, static_cast<std::int32_t>(fps * 1024.0f));
    if (opts.bg_rgba.has_value()) {
        for (std::uint8_t b : *opts.bg_rgba) push_u8(m, b);
    } else {
        push_u32_le(m, 0u);
    }
    push_u32_le(m, 0u);
    push_u32_le(m, root_off);
    push_u32_le(m, 0u);
    push_u32_le(m, 0u);
    push_u32_le(m, strtab_off);
    push_u32_le(m, static_cast<std::uint32_t>(strtab.size()));
    if (has_init) push_u32_le(m, init_off);
    m.insert(m.end(), strtab.begin(), strtab.end());
    m.insert(m.end(), root.begin(), root.end());
    if (has_init) {
        push_u16_le(m, 0u);
        push_u16_le(m, 1u);
        push_u16_le(m, 0u);
        push_u16_le(m, 0u);
        push_u32_le(m, 16u);
        push_u32_le(m, static_cast<std::uint32_t>(opts.init_bytecode.size()));
        m.insert(m.end(), opts.init_bytecode.begin(), opts.init_bytecode.end());
    }
    return m;
}

struct Bc {
    TestStrings* strings = nullptr;
    std::vector<std::byte> ops;
    std::vector<std::uint16_t> pool;
    std::map<std::string, std::size_t> pool_idx;

    explicit Bc(TestStrings* ts) : strings(ts) {}
    void op(std::uint8_t o) { push_u8(ops, o); }
    [[nodiscard]] std::uint8_t pool_ref(std::string_view s) {
        const std::string key(s);
        const auto it = pool_idx.find(key);
        if (it != pool_idx.end()) return static_cast<std::uint8_t>(it->second);
        pool.push_back(strings->add(s));
        pool_idx[key] = pool.size() - 1u;
        return static_cast<std::uint8_t>(pool.size() - 1u);
    }
    void push_i32(std::int32_t v) {
        op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x07u);
        push_u8(ops, static_cast<std::uint8_t>((static_cast<std::uint32_t>(v) >> 24u) & 0xFFu));
        push_u8(ops, static_cast<std::uint8_t>((static_cast<std::uint32_t>(v) >> 16u) & 0xFFu));
        push_u8(ops, static_cast<std::uint8_t>((static_cast<std::uint32_t>(v) >> 8u) & 0xFFu));
        push_u8(ops, static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) & 0xFFu));
    }
    void push_str(std::string_view s) { op(0x43u); push_u8(ops, 1u); push_u8(ops, 0x08u); push_u8(ops, pool_ref(s)); }

    void push_builtin(std::uint8_t type, std::uint8_t offset) { op(0x43u); push_u8(ops, 1u); push_u8(ops, type); push_u8(ops, offset); }
    void call_function() { op(0x1Eu); }
    void goto_frame2(std::uint8_t flags, std::uint16_t frame) {
        op(0x47u); push_u8(ops, flags); push_u16_be(ops, frame);
    }
    void store_register(std::initializer_list<std::uint8_t> regs) {
        op(0x3Fu); push_u8(ops, static_cast<std::uint8_t>(regs.size()));
        for (std::uint8_t r : regs) push_u8(ops, r);
    }
    void end() { op(0x00u); }
    [[nodiscard]] std::vector<std::byte> finish() const {
        std::vector<std::byte> out;
        push_u8(out, 0xFFu);
        push_u8(out, pool.empty() ? 0u : 0x01u);
        if (!pool.empty()) {
            push_u16_le(out, static_cast<std::uint16_t>(pool.size()));
            for (std::uint16_t r : pool) push_u16_le(out, r);
        }
        out.insert(out.end(), ops.begin(), ops.end());
        return out;
    }
};

[[nodiscard]] inline std::vector<std::byte> filter_record(std::uint8_t type, std::uint8_t flag_a,
                                                          std::uint8_t flag_b, const std::vector<std::byte>& payload) {
    std::vector<std::byte> rec;
    push_u8(rec, type);
    push_u8(rec, flag_a);
    push_u8(rec, flag_b);
    push_u8(rec, 0u);
    rec.insert(rec.end(), payload.begin(), payload.end());
    return rec;
}

[[nodiscard]] inline std::vector<std::byte> filter_color_matrix(const std::array<float, 20>& m) {
    std::vector<std::byte> payload;
    for (float v : m) push_i32_le(payload, static_cast<std::int32_t>(v * 65536.0f));
    return filter_record(6u, 0u, 0u, payload);
}

[[nodiscard]] inline std::vector<std::byte> filter_hybrid_88(const std::array<float, 20>& m, std::int16_t hue,
                                                             std::int8_t sat, std::int8_t val, bool mono) {
    std::vector<std::byte> payload;
    for (float v : m) push_i32_le(payload, static_cast<std::int32_t>(v * 65536.0f));
    push_i16_le(payload, hue);
    push_i8(payload, sat);
    push_i8(payload, val);
    return filter_record(6u, 0u, mono ? 101u : 100u, payload);
}

[[nodiscard]] inline std::vector<std::byte> filter_blur(float blur_x, float blur_y) {
    std::vector<std::byte> payload;
    push_i32_le(payload, static_cast<std::int32_t>(blur_x * 65536.0f));
    push_i32_le(payload, static_cast<std::int32_t>(blur_y * 65536.0f));
    return filter_record(1u, 0u, 0u, payload);
}

[[nodiscard]] inline std::vector<std::byte> filter_hsv(std::int16_t hue, std::int8_t sat, std::int8_t val, bool mono) {
    std::vector<std::byte> payload;
    push_i16_le(payload, hue);
    push_i8(payload, sat);
    push_i8(payload, val);
    return filter_record(mono ? 101u : 100u, 0u, 0u, payload);
}

[[nodiscard]] inline std::vector<std::byte> filter_lut(std::int8_t mode, std::uint8_t channel_flags,
                                                       const std::vector<std::uint8_t>& table) {
    std::vector<std::byte> payload;
    push_u8(payload, channel_flags);
    push_i8(payload, mode);
    push_u16_le(payload, static_cast<std::uint16_t>(table.size()));
    push_u32_le(payload, 0u);
    for (std::uint8_t value : table) push_u8(payload, value);
    return filter_record(103u, 0u, 0u, payload);
}

[[nodiscard]] inline std::vector<std::byte> filter_block(std::initializer_list<std::vector<std::byte>> records) {
    std::vector<std::byte> block;
    const std::uint32_t table_end = 4u + static_cast<std::uint32_t>(records.size()) * 2u;
    std::uint32_t size = table_end;
    for (const auto& rec : records) size += static_cast<std::uint32_t>(rec.size());
    push_u16_le(block, static_cast<std::uint16_t>(records.size()));
    push_u16_le(block, static_cast<std::uint16_t>(size));
    std::uint32_t offset = table_end;
    for (const auto& rec : records) {
        push_u16_le(block, static_cast<std::uint16_t>(offset));
        offset += static_cast<std::uint32_t>(rec.size());
    }
    for (const auto& rec : records) block.insert(block.end(), rec.begin(), rec.end());
    return block;
}

struct MaskContour {
    std::uint8_t slot = 0;
    bool bezier = false;
    std::vector<std::array<std::int16_t, 2>> anchors;
    std::vector<std::array<std::int16_t, 2>> tangent_in;
    std::vector<std::array<std::int16_t, 2>> tangent_out;
};

inline void write_contours(std::vector<std::byte>& out, const std::vector<MaskContour>& contours) {
    std::uint32_t bitmask = 0;
    for (const auto& c : contours) bitmask |= 1u << c.slot;
    push_u32_le(out, bitmask);
    for (const auto& c : contours) {
        push_u16_le(out, c.bezier ? 0x10u : 0u);
        push_i16_le(out, static_cast<std::int16_t>(c.anchors.size()));
        for (std::size_t i = 0; i < c.anchors.size(); ++i) {
            push_i16_le(out, c.anchors[i][0]);
            push_i16_le(out, c.anchors[i][1]);
            if (c.bezier) {
                push_i16_le(out, c.tangent_in[i][0]);
                push_i16_le(out, c.tangent_in[i][1]);
                push_i16_le(out, c.tangent_out[i][0]);
                push_i16_le(out, c.tangent_out[i][1]);
            }
        }
    }
}

[[nodiscard]] inline std::vector<std::byte> vector_mask_payload(const std::vector<MaskContour>& contours) {
    std::vector<std::byte> out;
    write_contours(out, contours);
    return out;
}

[[nodiscard]] inline std::vector<std::byte> colored_mask_payload(
    const std::vector<MaskContour>& contours,
    const std::vector<std::pair<std::uint8_t, std::uint32_t>>& palette,
    const std::vector<std::uint8_t>& slot_color_indices) {
    std::vector<std::byte> out;
    std::uint32_t sub_flags = 0x1u;
    if (!palette.empty()) sub_flags |= 0x2u;
    if (!slot_color_indices.empty()) sub_flags |= 0x4u;
    push_u32_le(out, sub_flags);
    write_contours(out, contours);
    if (!palette.empty()) {
        std::uint32_t bitmask = 0;
        for (const auto& entry : palette) bitmask |= 1u << entry.first;
        push_u32_le(out, bitmask);
        std::vector<std::pair<std::uint8_t, std::uint32_t>> sorted = palette;
        std::sort(sorted.begin(), sorted.end());
        for (const auto& [slot, rgba] : sorted) push_u32_le(out, rgba);
    }
    for (std::uint8_t idx : slot_color_indices) push_u8(out, idx);
    return out;
}

[[nodiscard]] inline std::vector<std::byte> build_tdxt(std::uint16_t w, std::uint16_t h,
                                                       std::uint8_t format, std::size_t pixel_bytes) {
    std::vector<std::byte> out(64u + pixel_bytes, std::byte{0});
    out[0] = std::byte{'T'}; out[1] = std::byte{'D'}; out[2] = std::byte{'X'}; out[3] = std::byte{'T'};
    const auto raw_length = static_cast<std::uint32_t>(64u + pixel_bytes);
    out[12] = static_cast<std::byte>(raw_length & 0xFFu);
    out[13] = static_cast<std::byte>((raw_length >> 8u) & 0xFFu);
    out[16] = static_cast<std::byte>(w & 0xFFu);
    out[17] = static_cast<std::byte>((w >> 8u) & 0xFFu);
    out[18] = static_cast<std::byte>(h & 0xFFu);
    out[19] = static_cast<std::byte>((h >> 8u) & 0xFFu);
    out[20] = static_cast<std::byte>(format);
    return out;
}

struct Ge2dOpts {
    bool big_endian = false;
    std::uint32_t file_flags = 0u;
    std::uint8_t draw_flags = 0x0Fu;
    std::optional<std::string> label;
    std::uint32_t solid_rgba = 0xFF0000FFu;
};

[[nodiscard]] inline std::vector<std::byte> build_ge2d_quad(float x, float y, float w, float h, const Ge2dOpts& opts) {
    const bool be = opts.big_endian;
    std::vector<std::byte> buf;
    const auto pu16 = [&](std::uint16_t v) { if (be) push_u16_be(buf, v); else push_u16_le(buf, v); };
    const auto pu32 = [&](std::uint32_t v) { if (be) push_u32_be(buf, v); else push_u32_le(buf, v); };
    const auto pf32 = [&](float v) { if (be) push_f32_be(buf, v); else push_f32_le(buf, v); };

    const bool has_bounds = (opts.file_flags & 0x04u) != 0u;
    const std::uint32_t header_sz = has_bounds ? 0x44u : 0x34u;
    const std::uint32_t v_off = header_sz;
    const std::uint32_t uv_off = v_off + 32u;
    const std::uint32_t col_off = uv_off + 32u;
    const std::uint32_t lbl_off = col_off + 16u;
    const std::uint32_t prim_off = lbl_off + 4u;
    const std::uint32_t idx_off = prim_off + 16u;
    const std::uint32_t idx_padded = 12u;
    const std::uint32_t str_off = idx_off + idx_padded;
    const std::uint32_t str_padded = opts.label ? 8u : 0u;
    const std::uint32_t total = str_off + str_padded;

    push_str(buf, be ? "GE2D" : "D2EG");
    pu32(1u);
    pu32(2u);
    pu32(total);
    pu32(opts.file_flags);
    pu16(4u);
    pu16(4u);
    pu16(4u);
    pu16(opts.label ? 1u : 0u);
    pu16(1u);
    pu16(0u);
    pu32(v_off); pu32(uv_off); pu32(col_off); pu32(lbl_off); pu32(prim_off);
    if (has_bounds) {
        pf32(x); pf32(x + w); pf32(y); pf32(y + h);
    }
    pf32(x);     pf32(y);
    pf32(x + w); pf32(y);
    pf32(x + w); pf32(y + h);
    pf32(x);     pf32(y + h);
    pf32(0.0f); pf32(0.0f);
    pf32(1.0f); pf32(0.0f);
    pf32(1.0f); pf32(1.0f);
    pf32(0.0f); pf32(1.0f);
    pu32(0xFF0000FFu); pu32(0x00FF00FFu); pu32(0x0000FFFFu); pu32(0xFFFFFFFFu);
    pu32(str_off);
    push_u8(buf, 4u);
    push_u8(buf, opts.draw_flags);
    push_u8(buf, opts.label ? 0u : 0xFFu);
    push_u8(buf, 0xFFu);
    pu16(6u);
    pu16(0u);
    pu32(opts.solid_rgba);
    pu32(idx_off);
    pu16(0u); pu16(1u); pu16(2u); pu16(0u); pu16(2u); pu16(3u);
    push_align4(buf);
    if (opts.label) {
        push_str(buf, *opts.label);
        push_u8(buf, 0u);
        push_align4(buf);
    }
    return buf;
}

struct IfsMember {
    std::string path;
    std::vector<std::byte> data;
    bool compress = false;
};

[[nodiscard]] inline std::string escape_ifs_name(std::string_view name) {
    std::string out;
    if (!name.empty() && name[0] >= '0' && name[0] <= '9') out.push_back('_');
    for (char c : name) {
        if (c == '.') out += "_E";
        else if (c == '_') out += "__";
        else out.push_back(c);
    }
    return out;
}

[[nodiscard]] inline std::vector<std::byte> build_ifs(const std::vector<IfsMember>& members) {

    struct Node {
        std::map<std::string, Node> folders;
        std::vector<std::size_t> files;
    };
    Node root;
    for (std::size_t i = 0; i < members.size(); ++i) {
        Node* node = &root;
        std::string rest = members[i].path;
        for (std::size_t slash = rest.find('/'); slash != std::string::npos; slash = rest.find('/')) {
            node = &node->folders[rest.substr(0u, slash)];
            rest = rest.substr(slash + 1u);
        }
        node->files.push_back(i);
    }

    std::uint32_t cursor = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> placement(members.size());
    for (std::size_t i = 0; i < members.size(); ++i) {
        placement[i] = {cursor, static_cast<std::uint32_t>(members[i].data.size())};
        cursor += static_cast<std::uint32_t>(members[i].data.size());
    }

    std::string xml = "<imgfs>";
    const auto write_node = [&](const auto& self, const Node& node) -> void {
        for (const auto& folder : node.folders) {
            xml += "<" + escape_ifs_name(folder.first) + ">";
            self(self, folder.second);
            xml += "</" + escape_ifs_name(folder.first) + ">";
        }
        for (const std::size_t index : node.files) {
            const std::string name = members[index].path.substr(members[index].path.rfind('/') + 1u);
            const auto [offset, size] = placement[index];
            xml += "<" + escape_ifs_name(name) + " __type=\"3s32\">" + std::to_string(offset) + " " +
                   std::to_string(size) + " 0</" + escape_ifs_name(name) + ">";
        }
    };
    write_node(write_node, root);
    xml += "</imgfs>";

    std::vector<std::byte> out;
    const auto data_index = static_cast<std::uint32_t>(20u + xml.size());
    push_u32_be(out, 0x6CAD8F89u);
    push_u16_be(out, 1u);
    push_u16_be(out, 0xFFFEu);
    push_u32_be(out, 0u);
    push_u32_be(out, static_cast<std::uint32_t>(xml.size()));
    push_u32_be(out, data_index);
    push_str(out, xml);
    for (const auto& m : members) out.insert(out.end(), m.data.begin(), m.data.end());
    return out;
}

struct Txp2Blob {
    std::string name;
    std::vector<std::byte> data;
};
struct Txp2Region {
    std::uint16_t texture_no = 0, left = 0, top = 0, right = 0, bottom = 0;
};

[[nodiscard]] inline std::vector<std::byte> build_txp2(const std::vector<Txp2Blob>& textures,
                                                       const std::vector<Txp2Region>& regions,
                                                       const std::vector<Txp2Blob>& clips,
                                                       const std::vector<Txp2Blob>& shapes) {

    std::uint32_t cursor = 56u;
    const std::uint32_t tex_off = cursor;
    cursor += static_cast<std::uint32_t>(textures.size()) * 12u;
    const std::uint32_t region_off = cursor;
    cursor += static_cast<std::uint32_t>(regions.size()) * 10u;
    cursor = (cursor + 3u) & ~3u;
    const std::uint32_t clip_off = cursor;
    cursor += static_cast<std::uint32_t>(clips.size()) * 12u;
    const std::uint32_t shape_off = cursor;
    cursor += static_cast<std::uint32_t>(shapes.size()) * 12u;
    cursor = (cursor + 3u) & ~3u;

    std::vector<std::byte> tail;
    const auto place_name = [&](const std::string& name) {
        push_align4(tail);
        const std::uint32_t offset = cursor + static_cast<std::uint32_t>(tail.size());
        push_str(tail, name);
        push_u8(tail, 0u);
        return offset;
    };
    const auto place_blob = [&](const std::vector<std::byte>& data) {
        push_align4(tail);
        const std::uint32_t offset = cursor + static_cast<std::uint32_t>(tail.size());
        tail.insert(tail.end(), data.begin(), data.end());
        return offset;
    };
    struct Placed {
        std::uint32_t name_off, length, data_off;
    };
    const auto place_all = [&](const std::vector<Txp2Blob>& blobs) {
        std::vector<Placed> placed;
        for (const auto& blob : blobs) {
            placed.push_back({place_name(blob.name), static_cast<std::uint32_t>(blob.data.size()), 0u});
        }
        for (std::size_t i = 0; i < blobs.size(); ++i) placed[i].data_off = place_blob(blobs[i].data);
        return placed;
    };
    const auto tex = place_all(textures);
    const auto clip = place_all(clips);
    const auto shape = place_all(shapes);

    std::vector<std::byte> out;
    push_str(out, "2PXT");
    for (int i = 0; i < 8; ++i) push_u8(out, 0u);
    push_u32_le(out, cursor + static_cast<std::uint32_t>(tail.size()));
    push_u32_le(out, 56u);
    push_u32_le(out, 0x1u | 0x8u | 0x800u | 0x2000u);
    const auto table = [&](const std::vector<Placed>& placed, std::uint32_t offset) {
        push_u32_le(out, static_cast<std::uint32_t>(placed.size()));
        push_u32_le(out, offset);
    };
    table(tex, tex_off);
    push_u32_le(out, static_cast<std::uint32_t>(regions.size()));
    push_u32_le(out, region_off);
    table(clip, clip_off);
    table(shape, shape_off);
    const auto rows = [&](const std::vector<Placed>& placed) {
        for (const auto& p : placed) {
            push_u32_le(out, p.name_off);
            push_u32_le(out, p.length);
            push_u32_le(out, p.data_off);
        }
    };
    rows(tex);
    for (const auto& r : regions) {
        push_u16_le(out, r.texture_no); push_u16_le(out, r.left); push_u16_le(out, r.top);
        push_u16_le(out, r.right); push_u16_le(out, r.bottom);
    }
    push_align4(out);
    rows(clip);
    rows(shape);
    push_align4(out);
    out.insert(out.end(), tail.begin(), tail.end());
    return out;
}

[[nodiscard]] inline std::array<std::int32_t, 2> twips(std::int32_t x, std::int32_t y) { return {x, y}; }
[[nodiscard]] inline std::array<std::int32_t, 2> times_1024(std::int32_t x, std::int32_t y) { return {x, y}; }
[[nodiscard]] inline std::array<float, 4> rgba(float r, float g, float b, float a) { return {r, g, b, a}; }
[[nodiscard]] inline std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out;
    for (char c : text) out.push_back(static_cast<std::byte>(static_cast<unsigned char>(c)));
    return out;
}

inline void write_bytes(const std::filesystem::path& path, const std::vector<std::byte>& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

[[nodiscard]] inline MaskContour triangle_contour(std::uint8_t slot, std::int16_t extent) {
    MaskContour c;
    c.slot = slot;
    c.anchors = {{0, 0}, {extent, 0}, {0, extent}};
    return c;
}
[[nodiscard]] inline MaskContour bezier_contour(std::uint8_t slot) {
    MaskContour c;
    c.slot = slot;
    c.bezier = true;
    c.anchors = {{0, 0}, {400, 0}, {400, 400}, {0, 400}};
    c.tangent_in = {{-40, 60}, {60, -40}, {40, -60}, {-60, 40}};
    c.tangent_out = {{40, -60}, {60, 40}, {-40, 60}, {-60, -40}};
    return c;
}

[[nodiscard]] inline std::vector<std::byte> argb_rev_canvas(std::uint16_t w, std::uint16_t h) {
    std::vector<std::byte> pixels;
    for (std::uint16_t y = 0; y < h; ++y) {
        for (std::uint16_t x = 0; x < w; ++x) {
            push_u8(pixels, static_cast<std::uint8_t>(40u * y));
            push_u8(pixels, static_cast<std::uint8_t>(255u - 8u * x));
            push_u8(pixels, static_cast<std::uint8_t>(200u));
            push_u8(pixels, static_cast<std::uint8_t>(16u * x));
        }
    }
    return pixels;
}

enum class DemoExtra : std::uint8_t { None, UnsupportedBlend, UnsupportedFilter };

[[nodiscard]] inline std::vector<std::byte> textured_movie(TestStrings& ts, std::string_view name,
                                                           DemoExtra extra = DemoExtra::None) {
    TestBlock root;
    root.tag(0x84u, shape_def(1));
    PlaceOpts place;
    place.char_id = 1;
    place.object_id = 0x11;
    place.translate = twips(2000, 4000);
    root.tag(0x7Fu, build_place(1, place));
    if (extra != DemoExtra::None) {
        root.tag(0x84u, shape_def(2));
        PlaceOpts second;
        second.char_id = 2;
        second.object_id = 0x12;
        second.translate = twips(6000, 4000);
        if (extra == DemoExtra::UnsupportedBlend) second.blend = std::uint8_t{7};
        else second.filters = filter_block({filter_blur(4.0f, 4.0f)});
        root.tag(0x7Fu, build_place(2, second));
    }
    for (int frame = 0; frame < 3; ++frame) root.end_frame();
    return assemble_movie(ts, name, 60.0f, root.finish(), MovieOpts{640, 480, {}, {}});
}

[[nodiscard]] inline std::vector<Txp2Blob> demo_shapes(bool big_endian) {
    const Ge2dOpts first{big_endian, big_endian ? 0x0u : 0x04u, 0x0Fu, std::string("tex0"), 0xFF0000FFu};
    const Ge2dOpts second{big_endian, 0x0u, 0x03u, std::string("tex0"), 0xFF0000FFu};
    return {{"demo_shape1", build_ge2d_quad(0.0f, 0.0f, 64.0f, 64.0f, first)},
            {"demo_shape2", build_ge2d_quad(16.0f, 16.0f, 96.0f, 80.0f, second)}};
}

inline void write_canary_corpus(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    const auto finish_frames = [](TestBlock& block, int total_frames) {
        while (static_cast<int>(block.frames.size()) < total_frames) block.end_frame();
    };
    const std::array<float, 20> kIdentityMatrix{
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f, 0.0f};

    {
        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        root.tag(0x84u, shape_def(6));
        PlaceOpts additive;
        additive.char_id = 5; additive.object_id = 1; additive.blend = std::uint8_t{8};
        additive.translate = twips(400, 2000); additive.color_add = rgba(0.25f, 0.0f, 0.0f, 0.0f);
        root.tag(0x7Fu, build_place(1, additive));
        PlaceOpts multiply;
        multiply.char_id = 6; multiply.object_id = 2; multiply.blend = std::uint8_t{3};
        multiply.translate = twips(8000, 2000); multiply.color_mul = rgba(1.0f, 0.5f, 0.5f, 1.0f);
        multiply.scale = times_1024(2048, 2048);
        root.tag(0x7Fu, build_place(2, multiply));
        finish_frames(root, 4);
        write_bytes(dir / "blend_add.ap2", assemble_movie(ts, "blend_add", 60.0f, root.finish()));
    }
    {
        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        PlaceOpts difference;
        difference.char_id = 5; difference.object_id = 1; difference.blend = std::uint8_t{7};
        difference.translate = twips(2000, 2000);
        root.tag(0x7Fu, build_place(1, difference));
        finish_frames(root, 2);
        write_bytes(dir / "blend_diff.ap2", assemble_movie(ts, "blend_diff", 60.0f, root.finish()));
    }
    {
        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        PlaceOpts filtered;
        filtered.char_id = 5; filtered.object_id = 1; filtered.translate = twips(2000, 2000);
        std::array<float, 20> matrix = kIdentityMatrix;
        matrix[4] = 0.1f;
        std::vector<std::uint8_t> table(256u);
        for (std::size_t i = 0; i < table.size(); ++i) table[i] = static_cast<std::uint8_t>(255u - i);
        filtered.filters = filter_block({filter_color_matrix(matrix), filter_lut(1, 0, table)});
        root.tag(0x7Fu, build_place(1, filtered));
        finish_frames(root, 3);
        write_bytes(dir / "filters_cm.ap2", assemble_movie(ts, "filters_cm", 60.0f, root.finish()));
    }
    {

        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        PlaceOpts filtered;
        filtered.char_id = 5; filtered.object_id = 1; filtered.translate = twips(2000, 2000);
        filtered.filters = filter_block({filter_hybrid_88(kIdentityMatrix, 90, 10, -5, false), filter_blur(4.0f, 4.0f)});
        filtered.hsl = std::array<std::int16_t, 3>{30, 0, 0};
        root.tag(0x7Fu, build_place(1, filtered));
        finish_frames(root, 3);
        write_bytes(dir / "filters_hybrid.ap2", assemble_movie(ts, "filters_hybrid", 60.0f, root.finish()));
    }
    {

        TestStrings ts;
        TestBlock leaf_sprite;
        leaf_sprite.tag(0x84u, shape_def(7));
        PlaceOpts leaf;
        leaf.char_id = 7; leaf.object_id = 7; leaf.translate = twips(1000, 1000);
        leaf_sprite.tag(0x7Fu, build_place(1, leaf));
        finish_frames(leaf_sprite, 2);
        TestBlock inner;
        inner.tag(0x79u, sprite_def(21, leaf_sprite.finish()));
        PlaceOpts nested;
        nested.char_id = 21; nested.object_id = 8; nested.translate = twips(100, 100);
        inner.tag(0x7Fu, build_place(1, nested));
        finish_frames(inner, 2);
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        root.tag(0x79u, sprite_def(20, inner.finish()));
        PlaceOpts masker;
        masker.char_id = 5; masker.object_id = 11; masker.clip_depth = std::uint16_t{5};
        masker.vector_mask_payload = vector_mask_payload({triangle_contour(0, 2000)});
        root.tag(0x7Fu, build_place(1, masker));
        PlaceOpts masked;
        masked.char_id = 20; masked.object_id = 12; masked.translate = twips(400, 400);
        masked.colored_mask_payload = colored_mask_payload({bezier_contour(1)}, {{std::uint8_t{0}, 0xFF0000FFu}}, {0});
        root.tag(0x7Fu, build_place(3, masked));
        finish_frames(root, 3);
        write_bytes(dir / "masks.ap2", assemble_movie(ts, "masks", 60.0f, root.finish()));
    }
    {
        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        root.tag(0x88u, camera_tag(1, std::array<std::int32_t, 3>{0, 0, -2000}, 2000));
        PlaceOpts projected;
        projected.char_id = 5; projected.object_id = 1; projected.enable_3d = true;
        projected.tz = 400; projected.translate = twips(2000, 2000);
        root.tag(0x7Fu, build_place(1, projected));
        finish_frames(root, 3);
        write_bytes(dir / "three_d.ap2", assemble_movie(ts, "three_d", 60.0f, root.finish()));
    }
    {

        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        PlaceOpts place;
        place.char_id = 5; place.object_id = 1; place.translate = twips(2000, 2000);
        root.tag(0x7Fu, build_place(1, place));
        root.end_frame();
        Bc action(&ts);
        action.push_i32(3);
        action.store_register({1});
        action.push_str("score");
        action.op(0x0Eu);
        action.op(0x0Du);
        action.goto_frame2(0x03u, 2u);
        action.push_i32(1);
        action.push_str("ghost_fn");
        action.call_function();
        action.end();
        root.tag(0x7Au, action.finish());
        finish_frames(root, 5);
        Bc init(&ts);
        init.push_str("state");
        init.op(0x0Eu);
        init.op(0x0Du);
        init.end();
        write_bytes(dir / "scripts.ap2",
                    assemble_movie(ts, "scripts", 60.0f, root.finish(), MovieOpts{1280, 720, {}, init.finish()}));
    }
    {

        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        Bc event(&ts);
        event.push_str("event_ran");
        event.op(0x0Du);
        event.end();
        PlaceOpts place;
        place.char_id = 5; place.object_id = 1; place.translate = twips(2000, 2000);
        place.blend = std::uint8_t{4};
        place.event_bytecode = event.finish();
        root.tag(0x7Fu, build_place(1, place));
        finish_frames(root, 4);
        write_bytes(dir / "events.ap2", assemble_movie(ts, "events", 60.0f, root.finish()));
    }
    {
        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        root.tag(0x84u, shape_def(6));
        PlaceOpts early;
        early.char_id = 5; early.object_id = 1; early.translate = twips(2000, 2000);
        root.tag(0x7Fu, build_place(1, early));
        finish_frames(root, 100);
        root.tag(0x80u, remove_tag(1, 1));
        PlaceOpts late;
        late.char_id = 6; late.object_id = 2; late.blend = std::uint8_t{8}; late.translate = twips(4000, 2000);
        root.tag(0x7Fu, build_place(2, late));
        finish_frames(root, 199);
        root.tag(0x80u, remove_tag(2, 2));
        root.end_frame();
        write_bytes(dir / "long.ap2", assemble_movie(ts, "long", 60.0f, root.finish()));
    }
    {
        TestStrings ts;
        TestBlock root;
        root.tag(0x84u, shape_def(5));
        PlaceOpts place;
        place.char_id = 5; place.object_id = 1; place.translate = twips(2000, 2000);
        root.tag(0x7Fu, build_place(1, place));
        root.end_frame();
        write_bytes(dir / "single.ap2", assemble_movie(ts, "single", 60.0f, root.finish()));
    }
    {

        TestStrings ts;
        const auto movie = textured_movie(ts, "demo", DemoExtra::UnsupportedBlend);
        const std::string afplist = "<afplist><afp name=\"demo\"><geo __type=\"u16\">1 2</geo></afp></afplist>";
        const std::string texlist =
            "<texturelist compress=\"avslz\">"
            "<texture size=\"4 4\" format=\"argb8888rev\" filter=\"linear\">"
            "<image name=\"tex0\" uvrect=\"0 8 0 8\"><imgrect>0 8 0 8</imgrect></image>"
            "</texture></texturelist>";
        const auto raw = argb_rev_canvas(4, 4);
        const auto compressed = afp::format::compress_avslz_framed(afp::format::ByteSpan{raw.data(), raw.size()});
        const auto shapes = demo_shapes(false);
        const std::vector<IfsMember> members{
            {"afp/afplist.xml", bytes_of(afplist)},
            {"tex/texturelist.xml", bytes_of(texlist)},
            {"afp/" + afp::format::md5_hex("demo"), movie},
            {"geo/" + afp::format::md5_hex("demo_shape1"), shapes[0].data},
            {"geo/" + afp::format::md5_hex("demo_shape2"), shapes[1].data},
            {"tex/" + afp::format::md5_hex("tex0"), compressed},
        };
        write_bytes(dir / "demo.ifs", build_ifs(members));
    }
    {

        TestStrings ts;
        std::vector<std::byte> alpha(16u);
        for (std::size_t i = 0; i < alpha.size(); ++i) alpha[i] = static_cast<std::byte>(17u * i);
        auto tdxt = build_tdxt(4, 4, 0x01u, alpha.size());
        for (std::size_t i = 0; i < alpha.size(); ++i) tdxt[64u + i] = static_cast<std::byte>(alpha[i]);
        const std::vector<Txp2Blob> textures{{"tex0", std::move(tdxt)}};
        const std::vector<Txp2Region> regions{{0, 0, 0, 8, 8}};
        const std::vector<Txp2Blob> clips{{"demo", textured_movie(ts, "demo", DemoExtra::UnsupportedFilter)}};
        write_bytes(dir / "pack.txp2", build_txp2(textures, regions, clips, demo_shapes(true)));
    }
    write_bytes(dir / "junk.ifs", {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}});
}

}
