#include "libafp/format/ge2d.hpp"

#include <algorithm>

#include "libafp/format/bsi.hpp"

namespace afp::format {

namespace {

Color4 unpack_ge2d_rgba(std::uint32_t rgba) noexcept {

    return Color4{
        static_cast<float>((rgba >> 24u) & 0xFFu) / 255.0f,
        static_cast<float>((rgba >> 16u) & 0xFFu) / 255.0f,
        static_cast<float>((rgba >> 8u) & 0xFFu) / 255.0f,
        static_cast<float>(rgba & 0xFFu) / 255.0f,
    };
}

}

Result<Ge2dShape> parse_ge2d(ByteSpan data, bool text_obfuscated) {
    if (data.size() < 0x34u) {
        return Result<Ge2dShape>::failure(
            ErrorCode::UnexpectedEof, "GE2D buffer shorter than 0x34-byte header");
    }

    const std::uint32_t magic_be = load_u32_be(data, 0u);
    Endian endian = Endian::Little;
    if (magic_be == 0x44324547u) {
        endian = Endian::Little;
    } else if (magic_be == 0x47453244u) {
        endian = Endian::Big;
    } else {
        return Result<Ge2dShape>::failure(
            ErrorCode::UnsupportedFormat, "invalid GE2D/D2EG magic");
    }

    BinaryReader hr(data, 4u);
    Ge2dShape shape;
    shape.endian = endian;

    std::uint16_t vertex_count = 0;
    std::uint16_t uv_count = 0;
    std::uint16_t color_count = 0;
    std::uint16_t label_count = 0;
    std::uint16_t prim_count = 0;

    std::uint32_t vertex_off = 0;
    std::uint32_t uv_off = 0;
    std::uint32_t color_off = 0;
    std::uint32_t label_off = 0;
    std::uint32_t prim_off = 0;

    if (!hr.read_u32(endian, shape.version1) ||
        !hr.read_u32(endian, shape.version2) ||
        !hr.read_u32(endian, shape.file_size) ||
        !hr.read_u32(endian, shape.file_flags) ||
        !hr.read_u16(endian, vertex_count) ||
        !hr.read_u16(endian, uv_count) ||
        !hr.read_u16(endian, color_count) ||
        !hr.read_u16(endian, label_count) ||
        !hr.read_u16(endian, prim_count) ||
        !hr.read_u16(endian, shape.unk_count) ||
        !hr.read_u32(endian, vertex_off) ||
        !hr.read_u32(endian, uv_off) ||
        !hr.read_u32(endian, color_off) ||
        !hr.read_u32(endian, label_off) ||
        !hr.read_u32(endian, prim_off)) {
        return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "truncated GE2D header");
    }

    if (shape.file_size > data.size()) {
        return Result<Ge2dShape>::failure(
            ErrorCode::UnexpectedEof, "GE2D file_size exceeds buffer size");
    }

    shape.has_bounds_rect = (shape.file_flags & 0x04u) != 0u;
    if (shape.has_bounds_rect) {
        if (data.size() < 0x44u) {
            return Result<Ge2dShape>::failure(
                ErrorCode::UnexpectedEof, "GE2D buffer shorter than 0x44-byte bounds header");
        }
        if (!hr.read_f32(endian, shape.bounds_lrtb[0]) ||
            !hr.read_f32(endian, shape.bounds_lrtb[1]) ||
            !hr.read_f32(endian, shape.bounds_lrtb[2]) ||
            !hr.read_f32(endian, shape.bounds_lrtb[3])) {
            return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "truncated GE2D bounds rect");
        }
    }

    if (vertex_off != 0u && vertex_count > 0u) {
        const std::size_t bytes = static_cast<std::size_t>(vertex_count) * 8u;
        if (vertex_off > data.size() || bytes > data.size() - vertex_off) {
            return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "GE2D vertex table out of bounds");
        }
        BinaryReader vr(data, vertex_off);
        shape.vertices.reserve(vertex_count);
        for (std::uint16_t i = 0; i < vertex_count; ++i) {
            Vec2 v;
            if (!vr.read_f32(endian, v.x) || !vr.read_f32(endian, v.y)) {
                return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "truncated GE2D vertex");
            }
            shape.vertices.push_back(v);
        }
    }

    if (!shape.has_bounds_rect && !shape.vertices.empty()) {
        float l = shape.vertices[0].x;
        float r = shape.vertices[0].x;
        float t = shape.vertices[0].y;
        float b = shape.vertices[0].y;
        for (const Vec2& p : shape.vertices) {
            l = std::min(l, p.x);
            r = std::max(r, p.x);
            t = std::min(t, p.y);
            b = std::max(b, p.y);
        }
        shape.bounds_lrtb = {l, r, t, b};
    }

    if (uv_off != 0u && uv_count > 0u) {
        const std::size_t bytes = static_cast<std::size_t>(uv_count) * 8u;
        if (uv_off > data.size() || bytes > data.size() - uv_off) {
            return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "GE2D UV table out of bounds");
        }
        BinaryReader ur(data, uv_off);
        shape.uvs.reserve(uv_count);
        for (std::uint16_t i = 0; i < uv_count; ++i) {
            Vec2 uv;
            if (!ur.read_f32(endian, uv.x) || !ur.read_f32(endian, uv.y)) {
                return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "truncated GE2D UV");
            }
            shape.uvs.push_back(uv);
        }
    }

    if (color_off != 0u && color_count > 0u) {
        const std::size_t bytes = static_cast<std::size_t>(color_count) * 4u;
        if (color_off > data.size() || bytes > data.size() - color_off) {
            return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "GE2D color table out of bounds");
        }
        BinaryReader cr(data, color_off);
        shape.colors.reserve(color_count);
        for (std::uint16_t i = 0; i < color_count; ++i) {
            std::uint32_t rgba = 0;
            if (!cr.read_u32(endian, rgba)) {
                return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "truncated GE2D color");
            }
            shape.colors.push_back(unpack_ge2d_rgba(rgba));
        }
    }

    if (label_off != 0u && label_count > 0u) {
        const std::size_t bytes = static_cast<std::size_t>(label_count) * 4u;
        if (label_off > data.size() || bytes > data.size() - label_off) {
            return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "GE2D label table out of bounds");
        }
        BinaryReader lr(data, label_off);
        shape.labels.reserve(label_count);
        for (std::uint16_t i = 0; i < label_count; ++i) {
            std::uint32_t str_off = 0;
            if (!lr.read_u32(endian, str_off)) {
                return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "truncated GE2D label ptr");
            }
            ByteSpan raw_label;
            if (!lr.read_cstr_span(str_off, raw_label)) {
                return Result<Ge2dShape>::failure(ErrorCode::CorruptData, "GE2D label offset out of bounds");
            }
            shape.labels.push_back(descramble_txp2_text(raw_label, text_obfuscated));
        }
    }

    if (prim_off != 0u && prim_count > 0u) {
        const std::size_t bytes = static_cast<std::size_t>(prim_count) * 16u;
        if (prim_off > data.size() || bytes > data.size() - prim_off) {
            return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "GE2D primitive table out of bounds");
        }
        BinaryReader pr(data, prim_off);
        shape.primitives.reserve(prim_count);
        const std::size_t max_total_indices =
            std::min<std::size_t>(std::size_t{1u} << 22u, std::max<std::size_t>(data.size() * 4u, 65536u));
        std::size_t total_indices_decoded = 0;
        for (std::uint16_t i = 0; i < prim_count; ++i) {
            Ge2dPrimitive prim;
            if (!pr.read_u8(prim.kind) ||
                !pr.read_u8(prim.draw_flags) ||
                !pr.read_u8(prim.tex1) ||
                !pr.read_u8(prim.tex2) ||
                !pr.read_u16(endian, prim.index_count) ||
                !pr.read_u16(endian, prim.unk) ||
                !pr.read_u32(endian, prim.raw_rgba) ||
                !pr.read_u32(endian, prim.index_offset)) {
                return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "truncated GE2D primitive");
            }

            prim.rgba = unpack_ge2d_rgba(prim.raw_rgba);
            if ((prim.draw_flags & 0x02u) != 0u && prim.tex1 < shape.labels.size()) {
                prim.region_label = shape.labels[prim.tex1];
            }

            if (prim.index_count > 0u && prim.index_offset != 0u) {
                if (prim.index_count > max_total_indices - total_indices_decoded) {
                    return Result<Ge2dShape>::failure(
                        ErrorCode::CorruptData, "GE2D total decoded index count exceeds safety budget");
                }
                const std::size_t idx_bytes = static_cast<std::size_t>(prim.index_count) * 2u;
                if (prim.index_offset > data.size() || idx_bytes > data.size() - prim.index_offset) {
                    return Result<Ge2dShape>::failure(
                        ErrorCode::UnexpectedEof, "GE2D index pool out of bounds");
                }
                total_indices_decoded += prim.index_count;
                BinaryReader ir(data, prim.index_offset);
                prim.indices.reserve(prim.index_count);
                for (std::uint16_t k = 0; k < prim.index_count; ++k) {
                    std::uint16_t idx = 0;
                    if (!ir.read_u16(endian, idx)) {
                        return Result<Ge2dShape>::failure(ErrorCode::UnexpectedEof, "truncated GE2D index");
                    }
                    if (idx >= shape.vertices.size()) {
                        return Result<Ge2dShape>::failure(ErrorCode::CorruptData, "GE2D index exceeds vertex pool");
                    }
                    prim.indices.push_back(idx);
                }
            }

            shape.primitives.push_back(std::move(prim));
        }
    }

    return Result<Ge2dShape>::success(std::move(shape));
}

}
