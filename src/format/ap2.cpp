#include "libafp/format/ap2.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>

#include "libafp/format/bsi.hpp"

namespace afp::format {

namespace {

Color4 unpack_rgba_abgr_le(std::uint32_t rgba) noexcept {

    return Color4{
        static_cast<float>((rgba >> 0u) & 0xFFu) / 255.0f,
        static_cast<float>((rgba >> 8u) & 0xFFu) / 255.0f,
        static_cast<float>((rgba >> 16u) & 0xFFu) / 255.0f,
        static_cast<float>((rgba >> 24u) & 0xFFu) / 255.0f,
    };
}

Color4 unpack_place_rgba8(std::uint32_t rgba) noexcept {

    return Color4{
        static_cast<float>((rgba >> 24u) & 0xFFu) / 255.0f,
        static_cast<float>((rgba >> 16u) & 0xFFu) / 255.0f,
        static_cast<float>((rgba >> 8u) & 0xFFu) / 255.0f,
        static_cast<float>((rgba >> 0u) & 0xFFu) / 255.0f,
    };
}

float normalize_hsv_hue(float raw_hue) noexcept {
    float h = std::fmod(raw_hue, 360.0f);
    if (h < 0.0f) {
        h += 360.0f;
    }
    return h;
}

float clamp_hsv_sv(float v) noexcept {
    return std::clamp(v, -100.0f, 100.0f);
}

struct Ap2ParseContext {
    ByteSpan data;
    std::uint32_t string_table_offset = 0;
    std::uint32_t string_table_size = 0;
    std::string exported_name;
    Dialect dialect;
    std::vector<std::string>* warnings = nullptr;

    [[nodiscard]] std::string resolve_string(std::uint16_t raw_ref) const {
        const std::uint32_t rel = decode_packed_string_ref(raw_ref);
        if (rel == 0u || rel >= string_table_size) {
            return {};
        }
        const std::size_t start = static_cast<std::size_t>(string_table_offset) + rel;
        const std::size_t end_limit =
            static_cast<std::size_t>(string_table_offset) + string_table_size;
        if (start >= data.size()) {
            return {};
        }
        const std::size_t clamped_end = std::min(end_limit, data.size());
        std::size_t p = start;
        while (p < clamped_end && data[p] != std::byte{0}) {
            ++p;
        }
        return std::string(reinterpret_cast<const char*>(data.data() + start), p - start);
    }

    [[nodiscard]] StringRefResolver make_resolver() const {
        return [this](std::uint16_t ref) -> std::string {
            return resolve_string(ref);
        };
    }
};

[[nodiscard]] Result<std::vector<Ap2VectorMaskContour>> parse_vector_mask_contours(
    BinaryReader& reader,
    std::uint32_t& out_bitmask) {
    if (!reader.read_u32_le(out_bitmask)) {
        return Result<std::vector<Ap2VectorMaskContour>>::failure(
            ErrorCode::UnexpectedEof, "truncated vector mask slot bitmask");
    }

    std::vector<Ap2VectorMaskContour> contours;
    for (std::uint8_t slot = 0; slot < 32u; ++slot) {
        if ((out_bitmask & (1u << slot)) == 0u) {
            continue;
        }
        Ap2VectorMaskContour c;
        c.slot = slot;
        if (!reader.read_u16_le(c.vertex_flags) || !reader.read_i16_le(c.vertex_count)) {
            return Result<std::vector<Ap2VectorMaskContour>>::failure(
                ErrorCode::UnexpectedEof, "truncated vector mask contour header");
        }
        if (c.vertex_count < 0) {
            return Result<std::vector<Ap2VectorMaskContour>>::failure(
                ErrorCode::CorruptData, "negative vector mask vertex_count");
        }

        c.coords_32bit = (c.vertex_flags & 0x01u) != 0u;
        c.has_bezier_handles = (c.vertex_flags & 0x10u) != 0u;
        const std::size_t n = static_cast<std::size_t>(c.vertex_count);
        c.anchors.reserve(n);
        if (c.has_bezier_handles) {
            c.tangent_in.reserve(n);
            c.tangent_out.reserve(n);
        }

        auto read_coord = [&](float& out) -> bool {
            if (c.coords_32bit) {
                std::int32_t v = 0;
                if (!reader.read_i32_le(v)) return false;
                out = static_cast<float>(v) / 20.0f;
            } else {
                std::int16_t v = 0;
                if (!reader.read_i16_le(v)) return false;
                out = static_cast<float>(v) / 20.0f;
            }
            return true;
        };

        for (std::size_t i = 0; i < n; ++i) {
            Vec2 anchor;
            if (!read_coord(anchor.x) || !read_coord(anchor.y)) {
                return Result<std::vector<Ap2VectorMaskContour>>::failure(
                    ErrorCode::UnexpectedEof, "truncated vector mask anchor");
            }
            c.anchors.push_back(anchor);

            if (c.has_bezier_handles) {
                Vec2 tin;
                Vec2 tout;
                if (!read_coord(tin.x) || !read_coord(tin.y) ||
                    !read_coord(tout.x) || !read_coord(tout.y)) {
                    return Result<std::vector<Ap2VectorMaskContour>>::failure(
                        ErrorCode::UnexpectedEof, "truncated vector mask bezier handles");
                }

                c.tangent_in.push_back(Vec2{anchor.x + tin.x, anchor.y + tin.y});
                c.tangent_out.push_back(Vec2{anchor.x + tout.x, anchor.y + tout.y});
            }
        }

        contours.push_back(std::move(c));
    }

    return Result<std::vector<Ap2VectorMaskContour>>::success(std::move(contours));
}

[[nodiscard]] Result<Ap2FilterRecord> parse_filter_record(
    ByteSpan rec_span,
    const Dialect& dialect,
    std::vector<std::string>* warnings) {
    if (rec_span.size() < 4u) {
        return Result<Ap2FilterRecord>::failure(
            ErrorCode::UnexpectedEof, "AP2 filter record shorter than 4 bytes");
    }

    Ap2FilterRecord rec;
    rec.raw_bytes.assign(rec_span.begin(), rec_span.end());
    rec.raw_type = std::to_integer<std::uint8_t>(rec_span[0]);
    rec.effective_type = rec.raw_type;
    rec.spec.raw_type = rec.raw_type;
    rec.spec.flag_a = std::to_integer<std::uint8_t>(rec_span[1]);
    rec.spec.flag_b = std::to_integer<std::uint8_t>(rec_span[2]);

    BinaryReader br(rec_span);

    const bool padded_hybrid = (rec_span.size() == 90u || rec_span.size() == 92u) &&
        (rec.spec.flag_b == 100u || rec.spec.flag_b == 101u) &&
        std::all_of(rec_span.begin() + 88, rec_span.end(), [](std::byte b) { return b == std::byte{0}; });
    if (rec.raw_type == 6u && dialect.enable_hsv_filters && (rec_span.size() == 88u || padded_hybrid)) {
        rec.is_hybrid_color_matrix_hsv = true;
        const std::uint8_t redispatch = std::to_integer<std::uint8_t>(rec_span[2]);
        rec.effective_type = (redispatch == 100u || redispatch == 101u) ? redispatch : 100u;
        rec.spec.kind = (rec.effective_type == 101u)
                            ? render::FilterKind::HsvMono
                            : render::FilterKind::Hsv;

        if (br.seek(4u)) {
            for (std::size_t i = 0; i < 20u; ++i) {
                std::int32_t v = 0;
                if (br.read_i32_le(v)) {
                    rec.spec.color_matrix[i] = static_cast<float>(v) / 65536.0f;
                }
            }
        }
        std::int16_t raw_h = 0;
        std::int8_t raw_s = 0;
        std::int8_t raw_v = 0;
        if (br.seek(0x54u) && br.read_i16_le(raw_h) && br.read_i8(raw_s) && br.read_i8(raw_v)) {
            rec.spec.hsv_hue = normalize_hsv_hue(static_cast<float>(raw_h));
            rec.spec.hsv_saturation = clamp_hsv_sv(static_cast<float>(raw_s));
            rec.spec.hsv_value = clamp_hsv_sv(static_cast<float>(raw_v));
        }
        return Result<Ap2FilterRecord>::success(std::move(rec));
    }

    switch (rec.raw_type) {
        case 0u: {
            rec.spec.kind = render::FilterKind::DropShadow;
            if (rec_span.size() >= 28u && br.seek(4u)) {
                std::uint32_t col = 0;
                std::int32_t bx = 0, by = 0, ang = 0, dist = 0;
                std::int16_t str = 0;
                if (br.read_u32_le(col) &&
                    br.read_i32_le(bx) && br.read_i32_le(by) &&
                    br.read_i32_le(ang) && br.read_i32_le(dist) &&
                    br.read_u8(rec.spec.quality) && br.read_u8(rec.spec.flags_byte) &&
                    br.read_i16_le(str)) {
                    rec.spec.primary_color = unpack_rgba_abgr_le(col);
                    rec.spec.blur_x = static_cast<float>(bx) / 65536.0f;
                    rec.spec.blur_y = static_cast<float>(by) / 65536.0f;
                    rec.spec.angle = static_cast<float>(ang) / 65536.0f;
                    rec.spec.distance = static_cast<float>(dist) / 65536.0f;
                    rec.spec.strength = static_cast<float>(str) / 256.0f;
                }
            }
            break;
        }
        case 1u: {
            rec.spec.kind = render::FilterKind::Blur;
            if (rec_span.size() >= 12u && br.seek(4u)) {
                std::int32_t bx = 0, by = 0;
                if (br.read_i32_le(bx) && br.read_i32_le(by)) {
                    rec.spec.blur_x = static_cast<float>(bx) / 65536.0f;
                    rec.spec.blur_y = static_cast<float>(by) / 65536.0f;
                }
            }
            break;
        }
        case 2u: {
            rec.spec.kind = render::FilterKind::Glow;
            if (rec_span.size() >= 20u && br.seek(4u)) {
                std::uint32_t col = 0;
                std::int32_t bx = 0, by = 0;
                std::int16_t str = 0;
                if (br.read_u32_le(col) &&
                    br.read_i32_le(bx) && br.read_i32_le(by) &&
                    br.read_u8(rec.spec.quality) && br.read_u8(rec.spec.flags_byte) &&
                    br.read_i16_le(str)) {
                    rec.spec.primary_color = unpack_rgba_abgr_le(col);
                    rec.spec.blur_x = static_cast<float>(bx) / 65536.0f;
                    rec.spec.blur_y = static_cast<float>(by) / 65536.0f;
                    rec.spec.strength = static_cast<float>(str) / 256.0f;
                }
            }
            break;
        }
        case 3u: {
            rec.spec.kind = render::FilterKind::Bevel;
            if (rec_span.size() >= 32u && br.seek(4u)) {
                std::uint32_t col1 = 0, col2 = 0;
                std::int32_t bx = 0, by = 0, ang = 0, dist = 0;
                std::int16_t str = 0;
                if (br.read_u32_le(col1) && br.read_u32_le(col2) &&
                    br.read_i32_le(bx) && br.read_i32_le(by) &&
                    br.read_i32_le(ang) && br.read_i32_le(dist) &&
                    br.read_u8(rec.spec.quality) && br.read_u8(rec.spec.flags_byte) &&
                    br.read_i16_le(str)) {
                    rec.spec.primary_color = unpack_rgba_abgr_le(col1);
                    rec.spec.secondary_color = unpack_rgba_abgr_le(col2);
                    rec.spec.blur_x = static_cast<float>(bx) / 65536.0f;
                    rec.spec.blur_y = static_cast<float>(by) / 65536.0f;
                    rec.spec.angle = static_cast<float>(ang) / 65536.0f;
                    rec.spec.distance = static_cast<float>(dist) / 65536.0f;
                    rec.spec.strength = static_cast<float>(str) / 256.0f;
                }
            }
            break;
        }
        case 4u:
        case 7u: {
            rec.spec.kind = (rec.raw_type == 4u)
                                ? render::FilterKind::GradientGlow
                                : render::FilterKind::GradientBevel;
            const std::uint8_t stop_count = std::to_integer<std::uint8_t>(rec_span[2]);
            if (rec_span.size() >= 0x18u && br.seek(4u)) {
                std::int32_t bx = 0, by = 0, ang = 0, dist = 0;
                std::int16_t str = 0;
                if (br.read_i32_le(bx) && br.read_i32_le(by) &&
                    br.read_i32_le(ang) && br.read_i32_le(dist) &&
                    br.read_u8(rec.spec.quality) && br.read_u8(rec.spec.flags_byte) &&
                    br.read_i16_le(str)) {
                    rec.spec.blur_x = static_cast<float>(bx) / 65536.0f;
                    rec.spec.blur_y = static_cast<float>(by) / 65536.0f;
                    rec.spec.angle = static_cast<float>(ang) / 65536.0f;
                    rec.spec.distance = static_cast<float>(dist) / 65536.0f;
                    rec.spec.strength = static_cast<float>(str) / 256.0f;
                }
                const std::size_t pal_bytes = static_cast<std::size_t>(stop_count) * 5u;
                if (0x18u + pal_bytes <= rec_span.size() && br.seek(0x18u)) {
                    rec.spec.gradient_stops.reserve(stop_count);
                    for (std::uint8_t s = 0; s < stop_count; ++s) {
                        std::uint32_t col = 0;
                        std::uint8_t ratio = 0;
                        if (!br.read_u32_le(col) || !br.read_u8(ratio)) break;
                        rec.spec.gradient_stops.push_back(
                            render::GradientStop{unpack_rgba_abgr_le(col), ratio});
                    }
                }
            }
            break;
        }
        case 6u: {
            rec.spec.kind = render::FilterKind::ColorMatrix;
            rec.spec.color_matrix_mode = dialect.color_matrix_mode;
            if (rec_span.size() >= 84u && br.seek(4u)) {
                for (std::size_t i = 0; i < 20u; ++i) {
                    std::int32_t v = 0;
                    if (br.read_i32_le(v)) {
                        rec.spec.color_matrix[i] = static_cast<float>(v) / 65536.0f;
                    }
                }
            }
            break;
        }
        case 100u:
        case 101u: {
            rec.spec.kind = (rec.raw_type == 101u)
                                ? render::FilterKind::HsvMono
                                : render::FilterKind::Hsv;
            if (rec_span.size() >= 8u && br.seek(4u)) {
                std::int16_t h = 0;
                std::int8_t s = 0, v = 0;
                if (br.read_i16_le(h) && br.read_i8(s) && br.read_i8(v)) {
                    rec.spec.hsv_hue = normalize_hsv_hue(static_cast<float>(h));
                    rec.spec.hsv_saturation = clamp_hsv_sv(static_cast<float>(s));
                    rec.spec.hsv_value = clamp_hsv_sv(static_cast<float>(v));
                }
            }
            break;
        }
        case 102u: {
            rec.spec.kind = render::FilterKind::Custom2Param;
            if (rec_span.size() >= 12u && br.seek(4u)) {
                std::int32_t p0 = 0, p1 = 0;
                if (br.read_i32_le(p0) && br.read_i32_le(p1)) {
                    rec.spec.blur_x = static_cast<float>(p0) / 65536.0f;
                    rec.spec.blur_y = static_cast<float>(p1) / 65536.0f;
                }
            }
            break;
        }
        case 103u: {
            rec.spec.kind = render::FilterKind::LookupTable;
            if (rec_span.size() >= 8u && br.seek(4u)) {
                std::uint8_t chan_flags = 0;
                std::int8_t mode = 0;
                std::uint16_t lut_len = 0;
                if (br.read_u8(chan_flags) && br.read_i8(mode) && br.read_u16_le(lut_len)) {
                    rec.spec.lut_channel_flags = chan_flags;
                    rec.spec.lut_mode = mode;
                    const std::size_t table_off = 0x0Cu;
                    if (table_off < rec_span.size()) {
                        std::size_t table_bytes = 0;
                        if (mode == 1) {
                            table_bytes = std::min<std::size_t>(lut_len, rec_span.size() - table_off);
                        } else if (mode == 2) {
                            const unsigned chans =
                                static_cast<unsigned>(std::popcount(static_cast<unsigned>(chan_flags & 0x3Eu)));
                            table_bytes = std::min<std::size_t>(
                                static_cast<std::size_t>(chans) * 256u,
                                rec_span.size() - table_off);
                        } else {
                            table_bytes = rec_span.size() - table_off;
                        }
                        rec.spec.lut_data.reserve(table_bytes);
                        for (std::size_t i = 0; i < table_bytes; ++i) {
                            rec.spec.lut_data.push_back(std::to_integer<std::uint8_t>(rec_span[table_off + i]));
                        }
                    }
                }
            }
            break;
        }
        default: {
            rec.spec.kind = render::FilterKind::Unknown;
            if (warnings) {
                warnings->push_back("unsupported AP2 filter type " + std::to_string(rec.raw_type));
            }
            break;
        }
    }

    return Result<Ap2FilterRecord>::success(std::move(rec));
}

[[nodiscard]] Result<Ap2PlaceObjectTag> parse_place_object(
    ByteSpan payload,
    const Ap2ParseContext& ctx) {
    if (payload.size() < 8u) {
        return Result<Ap2PlaceObjectTag>::failure(
            ErrorCode::UnexpectedEof, "AP2_PLACE_OBJECT shorter than 8-byte header");
    }

    BinaryReader reader(payload);
    Ap2PlaceObjectTag tag;
    if (!reader.read_u32_le(tag.flags1) ||
        !reader.read_u16_le(tag.depth) ||
        !reader.read_u16_le(tag.object_id)) {
        return Result<Ap2PlaceObjectTag>::failure(
            ErrorCode::UnexpectedEof, "truncated AP2_PLACE_OBJECT header");
    }

    if ((tag.flags1 & 0x80000000u) != 0u) {
        if (!reader.read_u32_le(tag.flags2)) {
            return Result<Ap2PlaceObjectTag>::failure(
                ErrorCode::UnexpectedEof, "truncated AP2_PLACE_OBJECT flags2");
        }
    }

    tag.combined_flags = static_cast<std::uint64_t>(tag.flags1) |
                         (static_cast<std::uint64_t>(tag.flags2) << 32u);
    std::uint64_t unhandled = tag.combined_flags & ~std::uint64_t{0x80000000ull};

    tag.is_update = (tag.flags1 & 0x1u) != 0u;
    tag.apply_transform = (tag.flags1 & 0x18000004u) != 0u;
    tag.apply_color = (tag.flags1 & 0x8u) != 0u;
    tag.enable_3d = (tag.flags1 & 0x4000000u) != 0u;
    tag.pes_flag_0x200000 = (tag.flags1 & 0x200000u) != 0u;

    unhandled &= ~std::uint64_t{0x0400000Dull};
    unhandled &= ~(std::uint64_t{0x1ull} << 32u);
    if (ctx.dialect.allow_pes_extensions) {
        unhandled &= ~std::uint64_t{0x200000ull};
    }

    if ((tag.flags1 & 0x2u) != 0u) {
        unhandled &= ~std::uint64_t{0x2ull};
        std::uint16_t v = 0;
        if (!reader.read_u16_le(v)) return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated src_tag_id");
        tag.src_tag_id = v;
    }
    if ((tag.flags1 & 0x10u) != 0u) {
        unhandled &= ~std::uint64_t{0x10ull};
        std::uint16_t v = 0;
        if (!reader.read_u16_le(v)) return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated label_or_ratio");
        tag.label_or_ratio = v;
    }
    if ((tag.flags1 & 0x20u) != 0u) {
        unhandled &= ~std::uint64_t{0x20ull};
        std::uint16_t ref = 0;
        if (!reader.read_u16_le(ref)) return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated name_ref");
        tag.name_ref = ref;
        tag.name = ctx.resolve_string(ref);
    }
    if ((tag.flags1 & 0x40u) != 0u) {
        unhandled &= ~std::uint64_t{0x40ull};
        std::uint16_t v = 0;
        if (!reader.read_u16_le(v)) return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated clip_depth");
        tag.clip_depth = v;
    }
    if ((tag.flags1 & 0x20000u) != 0u) {
        unhandled &= ~std::uint64_t{0x20000ull};
        std::uint8_t b = 0;
        if (!reader.read_u8(b)) return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated blend");
        if (!render::is_valid_wire_blend_id(b)) {
            return Result<Ap2PlaceObjectTag>::failure(
                ErrorCode::CorruptData,
                "invalid AP2_PLACE_OBJECT blend ID " + std::to_string(b));
        }
        tag.blend = b;
    }

    if (!reader.align4()) {
        return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "AP2_PLACE_OBJECT ALIGN4 #1 past end");
    }

    if ((tag.flags1 & 0x100u) != 0u) {
        unhandled &= ~std::uint64_t{0x100ull};
        std::int32_t a = 0, d = 0;
        if (!reader.read_i32_le(a) || !reader.read_i32_le(d)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated s32 scale");
        }
        tag.transform_2d.a = static_cast<float>(a) / 1024.0f;
        tag.transform_2d.d = static_cast<float>(d) / 1024.0f;
    }
    if ((tag.flags1 & 0x200u) != 0u) {
        unhandled &= ~std::uint64_t{0x200ull};
        std::int32_t b = 0, c = 0;
        if (!reader.read_i32_le(b) || !reader.read_i32_le(c)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated s32 rotate");
        }
        tag.transform_2d.b = static_cast<float>(b) / 1024.0f;
        tag.transform_2d.c = static_cast<float>(c) / 1024.0f;
    }
    if ((tag.flags1 & 0x400u) != 0u) {
        unhandled &= ~std::uint64_t{0x400ull};
        std::int32_t tx = 0, ty = 0;
        if (!reader.read_i32_le(tx) || !reader.read_i32_le(ty)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated translate");
        }
        tag.transform_2d.tx = static_cast<float>(tx) / 20.0f;
        tag.transform_2d.ty = static_cast<float>(ty) / 20.0f;
    }
    if ((tag.flags1 & 0x800u) != 0u) {
        unhandled &= ~std::uint64_t{0x800ull};
        std::int16_t r = 0, g = 0, b = 0, a = 0;
        if (!reader.read_i16_le(r) || !reader.read_i16_le(g) ||
            !reader.read_i16_le(b) || !reader.read_i16_le(a)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated s16 mult color");
        }
        tag.color.mul = Color4{r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
        tag.has_color_mul = true;
    }
    if ((tag.flags1 & 0x1000u) != 0u) {
        unhandled &= ~std::uint64_t{0x1000ull};
        std::int16_t r = 0, g = 0, b = 0, a = 0;
        if (!reader.read_i16_le(r) || !reader.read_i16_le(g) ||
            !reader.read_i16_le(b) || !reader.read_i16_le(a)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated s16 add color");
        }
        tag.color.add = Color4{r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f};
        tag.has_color_add = true;
    }
    if ((tag.flags1 & 0x2000u) != 0u) {
        unhandled &= ~std::uint64_t{0x2000ull};
        std::uint32_t rgba = 0;
        if (!reader.read_u32_le(rgba)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated u32 mult color");
        }
        tag.color.mul = unpack_place_rgba8(rgba);
        tag.has_color_mul = true;
    }
    if ((tag.flags1 & 0x4000u) != 0u) {
        unhandled &= ~std::uint64_t{0x4000ull};
        std::uint32_t rgba = 0;
        if (!reader.read_u32_le(rgba)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated u32 add color");
        }
        tag.color.add = unpack_place_rgba8(rgba);
        tag.has_color_add = true;
    }

    if ((tag.flags1 & 0x80u) != 0u) {
        unhandled &= ~std::uint64_t{0x80ull};
        const std::size_t ev_base = reader.offset();
        std::uint32_t event_flags = 0;
        std::uint32_t event_size = 0;
        if (!reader.read_u32_le(event_flags) || !reader.read_u32_le(event_size)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated clip event header");
        }
        if (event_size < 8u || event_size > payload.size() - ev_base) {
            return Result<Ap2PlaceObjectTag>::failure(
                ErrorCode::UnexpectedEof, "clip event block exceeds AP2_PLACE_OBJECT size");
        }

        if (event_flags != 0u && event_size >= 12u) {
            const ByteSpan ev_span = payload.subspan(ev_base, event_size);
            BinaryReader ev_reader(ev_span, 8u);
            std::uint16_t reserved = 0;
            std::uint16_t count = 0;
            if (!ev_reader.read_u16_le(reserved) || !ev_reader.read_u16_le(count)) {
                return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated clip event count");
            }
            if (static_cast<std::size_t>(count) > (ev_span.size() - 12u) / 8u) {
                return Result<Ap2PlaceObjectTag>::failure(
                    ErrorCode::UnexpectedEof, "clip event row table exceeds event block size");
            }
            struct RawEvt {
                std::uint32_t trigger = 0;
                std::uint8_t keycode = 0;
                std::size_t bc_rel = 0;
            };
            std::vector<RawEvt> raw_evts;
            raw_evts.reserve(count);
            for (std::uint16_t i = 0; i < count; ++i) {
                const std::size_t row_off = ev_reader.offset();
                std::uint32_t trig = 0;
                std::uint8_t pad = 0;
                std::uint8_t key = 0;
                std::uint16_t rel = 0;
                if (!ev_reader.read_u32_le(trig) || !ev_reader.read_u8(pad) ||
                    !ev_reader.read_u8(key) || !ev_reader.read_u16_le(rel)) {
                    return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated clip event row");
                }
                if (rel > ev_span.size() - row_off) {
                    return Result<Ap2PlaceObjectTag>::failure(
                        ErrorCode::CorruptData, "clip event bytecode offset exceeds event block");
                }
                raw_evts.push_back(RawEvt{trig, key, row_off + rel});
            }

            const std::size_t ev_end = ev_span.size();
            for (std::size_t i = 0; i < raw_evts.size(); ++i) {
                const std::size_t start = raw_evts[i].bc_rel;
                const std::size_t end = (i + 1u < raw_evts.size()) ? raw_evts[i + 1u].bc_rel : ev_end;
                Ap2ClipEvent ev;
                ev.trigger_bits = raw_evts[i].trigger;
                ev.keycode = raw_evts[i].keycode;
                if (start < end && end <= ev_end) {
                    auto bc_res = decode_bytecode(
                        ev_span.subspan(start, end - start),
                        ctx.dialect,
                        ctx.make_resolver());
                    if (bc_res.ok()) {
                        ev.bytecode = std::move(*bc_res.value);
                    } else if (ctx.warnings) {
                        ctx.warnings->push_back("clip event bytecode decode warning: " + bc_res.error.message);
                    }
                }
                tag.events.push_back(std::move(ev));
            }
        }

        if (!reader.seek(ev_base + event_size)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "clip event seek failed");
        }
    }

    if ((tag.flags1 & 0x10000u) != 0u) {
        unhandled &= ~std::uint64_t{0x10000ull};
        const std::size_t flt_base = reader.offset();
        std::uint16_t count = 0;
        std::uint16_t filter_size = 0;
        if (!reader.read_u16_le(count) || !reader.read_u16_le(filter_size)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated filter block header");
        }
        if (filter_size < 4u || filter_size > payload.size() - flt_base) {
            return Result<Ap2PlaceObjectTag>::failure(
                ErrorCode::UnexpectedEof, "filter block exceeds AP2_PLACE_OBJECT size");
        }
        const ByteSpan flt_span = payload.subspan(flt_base, filter_size);
        const std::size_t table_end = 4u + static_cast<std::size_t>(count) * 2u;
        if (table_end > flt_span.size()) {
            return Result<Ap2PlaceObjectTag>::failure(
                ErrorCode::UnexpectedEof, "filter offset table exceeds filter block size");
        }

        BinaryReader flt_reader(flt_span, 4u);
        std::vector<std::uint16_t> offsets;
        offsets.reserve(count);
        for (std::uint16_t i = 0; i < count; ++i) {
            std::uint16_t off = 0;
            if (!flt_reader.read_u16_le(off)) {
                return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated filter offset table");
            }
            if (off < table_end || off >= filter_size || (i > 0u && off < offsets[i - 1u])) {
                return Result<Ap2PlaceObjectTag>::failure(
                    ErrorCode::CorruptData, "non-monotonic or out-of-bounds filter record offset");
            }
            offsets.push_back(off);
        }

        tag.filters.reserve(count);
        for (std::uint16_t i = 0; i < count; ++i) {
            const std::size_t rec_start = offsets[i];
            const std::size_t rec_end = (i + 1u < count)
                                            ? static_cast<std::size_t>(offsets[i + 1u])
                                            : static_cast<std::size_t>(filter_size);
            if (rec_end <= rec_start || rec_end > filter_size) {
                return Result<Ap2PlaceObjectTag>::failure(
                    ErrorCode::CorruptData, "invalid filter record offset range");
            }
            auto flt_res = parse_filter_record(
                flt_span.subspan(rec_start, rec_end - rec_start),
                ctx.dialect,
                ctx.warnings);
            if (!flt_res.ok()) {
                return Result<Ap2PlaceObjectTag>::failure(flt_res.error.code, flt_res.error.message);
            }
            tag.filters.push_back(std::move(*flt_res.value));
        }

        if (!reader.seek(flt_base + filter_size)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "filter block seek failed");
        }
    }

    if ((tag.flags1 & 0x1000000u) != 0u) {
        unhandled &= ~std::uint64_t{0x1000000ull};
        std::int32_t ox = 0, oy = 0;
        if (!reader.read_i32_le(ox) || !reader.read_i32_le(oy)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated rot_origin_xy");
        }
        tag.rotation_origin[0] = static_cast<float>(ox) / 20.0f;
        tag.rotation_origin[1] = static_cast<float>(oy) / 20.0f;
        tag.has_rotation_origin = true;
    }
    if ((tag.flags2 & 0x2u) != 0u) {
        unhandled &= ~(std::uint64_t{0x2ull} << 32u);
        std::int32_t oz = 0;
        if (!reader.read_i32_le(oz)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated rot_origin_z");
        }
        tag.rotation_origin[2] = static_cast<float>(oz) / 20.0f;
        tag.has_rotation_origin = true;
    }
    if ((tag.flags1 & 0x2000000u) != 0u) {

        unhandled &= ~std::uint64_t{0x2000000ull};
        std::uint32_t dummy_cls = 0;
        if (!reader.read_u32_le(dummy_cls)) {
            return Result<Ap2PlaceObjectTag>::failure(
                ErrorCode::UnexpectedEof, "truncated flags1&0x2000000 dummy class id");
        }
        tag.dummy_class_id = dummy_cls;
        tag.rotation_origin = {0.0f, 0.0f, 0.0f};
        tag.has_rotation_origin = true;
    }
    if ((tag.flags1 & 0x40000u) != 0u) {
        unhandled &= ~std::uint64_t{0x40000ull};
        if (reader.remaining() >= 4u) {
            std::int16_t a = 0, d = 0;
            if (!reader.read_i16_le(a) || !reader.read_i16_le(d)) {
                return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated s16 scale");
            }
            tag.transform_2d.a = static_cast<float>(a) / 32768.0f;
            tag.transform_2d.d = static_cast<float>(d) / 32768.0f;
        }
    }
    if ((tag.flags1 & 0x80000u) != 0u) {
        unhandled &= ~std::uint64_t{0x80000ull};
        std::int16_t b = 0, c = 0;
        if (!reader.read_i16_le(b) || !reader.read_i16_le(c)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated s16 rotate");
        }
        tag.transform_2d.b = static_cast<float>(b) / 32768.0f;
        tag.transform_2d.c = static_cast<float>(c) / 32768.0f;
    }
    if ((tag.flags1 & 0x100000u) != 0u) {
        unhandled &= ~std::uint64_t{0x100000ull};
        std::uint16_t v = 0;
        if (!reader.read_u16_le(v)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated 0x100000 class_name");
        }
        tag.class_name_or_unk = v;
    }

    if (!reader.align4()) {
        return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "AP2_PLACE_OBJECT ALIGN4 #2 past end");
    }

    if ((tag.flags1 & 0x8000000u) != 0u) {
        unhandled &= ~std::uint64_t{0x8000000ull};
        std::int32_t tz = 0;
        if (!reader.read_i32_le(tz)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated tz");
        }
        tag.tz = static_cast<float>(tz) / 20.0f;
    }
    if ((tag.flags1 & 0x10000000u) != 0u) {
        unhandled &= ~std::uint64_t{0x10000000ull};
        for (std::size_t i = 0; i < 9u; ++i) {
            std::int32_t v = 0;
            if (!reader.read_i32_le(v)) {
                return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated 3x3 matrix");
            }

            tag.matrix_3x3[(i % 3u) * 3u + i / 3u] = static_cast<float>(v) / 1024.0f;
        }
        tag.has_3x3_matrix = true;

        tag.transform_2d.a = tag.matrix_3x3[0];
        tag.transform_2d.b = tag.matrix_3x3[3];
        tag.transform_2d.c = tag.matrix_3x3[1];
        tag.transform_2d.d = tag.matrix_3x3[4];
    }
    if ((tag.flags1 & 0x20000000u) != 0u) {

        unhandled &= ~std::uint64_t{0x20000000ull};
        Ap2HslShift hsl;
        if (!reader.read_i16_le(hsl.hue) ||
            !reader.read_i8(hsl.saturation) ||
            !reader.read_i8(hsl.value)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated HSL shift");
        }
        hsl.mono = (tag.flags2 & 0x1u) != 0u;
        if (ctx.dialect.enable_hsv_filters) {
            tag.hsl_shift = hsl;
        }
    }
    if ((tag.flags2 & 0x4u) != 0u) {

        unhandled &= ~(std::uint64_t{0x4ull} << 32u);
        std::uint32_t mask = 0;
        if (!reader.read_u32_le(mask)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated flags2&0x4 bitmask");
        }
        tag.discarded_flags2_0x4_mask = mask;
        const std::size_t pop = static_cast<std::size_t>(std::popcount(mask));
        const std::size_t skip_bytes = (pop * 2u + 3u) & ~std::size_t{3u};
        if (!reader.skip(skip_bytes)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated flags2&0x4 payload");
        }
    }
    if ((tag.flags2 & 0x8u) != 0u) {

        unhandled &= ~(std::uint64_t{0x8ull} << 32u);
        std::uint32_t bitmask = 0;
        auto vm_res = parse_vector_mask_contours(reader, bitmask);
        if (!vm_res.ok()) {
            return Result<Ap2PlaceObjectTag>::failure(vm_res.error.code, vm_res.error.message);
        }
        tag.vector_mask_bitmask = bitmask;
        tag.vector_mask = std::move(*vm_res.value);
    }
    if ((tag.flags2 & 0x10u) != 0u) {
        unhandled &= ~(std::uint64_t{0x10ull} << 32u);
        Ap2ImagePlacement img;
        img.is_u32_src = true;
        if (!reader.read_u32_le(img.src_id) ||
            !reader.read_i16_le(img.uv_x) ||
            !reader.read_i16_le(img.uv_y)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated flags2&0x10 image");
        }
        tag.image_placement = img;
    }
    if ((tag.flags2 & 0x20u) != 0u) {
        unhandled &= ~(std::uint64_t{0x20ull} << 32u);
        Ap2ImagePlacement img;
        img.is_u32_src = false;
        std::uint16_t sid = 0;
        if (!reader.read_u16_le(sid) ||
            !reader.read_i16_le(img.uv_x) ||
            !reader.read_i16_le(img.uv_y)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated flags2&0x20 image");
        }
        img.src_id = sid;
        tag.image_placement = img;
    }

    if (!reader.eof()) {
        if (!reader.align4()) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "AP2_PLACE_OBJECT ALIGN4 #3 past end");
        }
    }

    if ((tag.flags2 & 0x40u) != 0u) {

        unhandled &= ~(std::uint64_t{0x40ull} << 32u);
        Ap2ColoredVectorMask cvm;
        if (!reader.read_u32_le(cvm.sub_flags)) {
            return Result<Ap2PlaceObjectTag>::failure(ErrorCode::UnexpectedEof, "truncated colored vector mask sub_flags");
        }
        if ((cvm.sub_flags & 0x1u) != 0u) {
            auto contours_res = parse_vector_mask_contours(reader, cvm.geometry_bitmask);
            if (!contours_res.ok()) {
                return Result<Ap2PlaceObjectTag>::failure(contours_res.error.code, contours_res.error.message);
            }
            cvm.contours = std::move(*contours_res.value);
        }
        if ((cvm.sub_flags & 0x2u) != 0u) {
            if (!reader.read_u32_le(cvm.palette_bitmask)) {
                return Result<Ap2PlaceObjectTag>::failure(
                    ErrorCode::UnexpectedEof, "truncated colored vector mask palette bitmask");
            }
            for (std::uint8_t slot = 0; slot < 32u; ++slot) {
                if ((cvm.palette_bitmask & (1u << slot)) == 0u) {
                    continue;
                }
                std::uint32_t rgba = 0;
                if (!reader.read_u32_le(rgba)) {
                    return Result<Ap2PlaceObjectTag>::failure(
                        ErrorCode::UnexpectedEof, "truncated colored vector mask palette RGBA");
                }
                cvm.palette.emplace_back(slot, unpack_place_rgba8(rgba));
            }
        }
        if ((cvm.sub_flags & 0x4u) != 0u) {
            const std::size_t slot_count = cvm.contours.size();
            cvm.slot_color_indices.reserve(slot_count);
            for (std::size_t i = 0; i < slot_count; ++i) {
                std::uint8_t idx = 0;
                if (!reader.read_u8(idx)) {
                    return Result<Ap2PlaceObjectTag>::failure(
                        ErrorCode::UnexpectedEof, "truncated colored vector mask color index");
                }
                cvm.slot_color_indices.push_back(idx);
            }
        }
        tag.colored_vector_mask = std::move(cvm);
    }

    tag.unhandled_flags = unhandled;
    return Result<Ap2PlaceObjectTag>::success(std::move(tag));
}

[[nodiscard]] Result<Ap2ContainerBlock> parse_container_block(
    std::size_t block_offset,
    const Ap2ParseContext& ctx,
    int depth);

[[nodiscard]] Result<Ap2Tag> parse_single_tag(
    std::uint16_t tag_id,
    std::uint32_t payload_size,
    std::size_t payload_offset,
    const Ap2ParseContext& ctx,
    int depth) {
    if (payload_offset > ctx.data.size() || payload_size > ctx.data.size() - payload_offset) {
        return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "AP2 tag payload exceeds buffer");
    }

    const ByteSpan payload = ctx.data.subspan(payload_offset, payload_size);
    Ap2Tag out;
    out.tag_id = tag_id;
    out.payload_size = payload_size;
    out.file_offset = payload_offset;

    switch (tag_id) {
        case 0x78u: {
            if (payload.size() < 12u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_FONT");
            }
            BinaryReader br(payload);
            Ap2DefineFontTag font;
            std::uint16_t text_idx_count = 0;
            std::uint16_t height_count = 0;
            if (!br.read_u16_le(font.unknown) ||
                !br.read_u16_le(font.font_id) ||
                !br.read_u16_le(font.font_name_ref) ||
                !br.read_u16_le(font.xml_prefix_ref) ||
                !br.read_u16_le(text_idx_count) ||
                !br.read_u16_le(height_count)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_FONT header");
            }
            font.font_name = ctx.resolve_string(font.font_name_ref);
            font.xml_prefix = ctx.resolve_string(font.xml_prefix_ref);
            font.text_indexes.reserve(text_idx_count);
            for (std::uint16_t i = 0; i < text_idx_count; ++i) {
                std::uint16_t v = 0;
                if (!br.read_u16_le(v)) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_FONT text_indexes");
                }
                font.text_indexes.push_back(v);
            }
            font.heights.reserve(height_count);
            for (std::uint16_t i = 0; i < height_count; ++i) {
                std::uint16_t v = 0;
                if (!br.read_u16_le(v)) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_FONT heights");
                }
                font.heights.push_back(v);
            }
            out.payload = std::move(font);
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x79u: {
            if (depth > 32) {
                return Result<Ap2Tag>::failure(ErrorCode::CorruptData, "AP2_DEFINE_SPRITE nesting depth exceeded");
            }
            if (payload.size() < 4u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_SPRITE");
            }
            BinaryReader br(payload);
            Ap2DefineSpriteTag sprite;
            if (!br.read_u16_le(sprite.flags) || !br.read_u16_le(sprite.sprite_id)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_SPRITE header");
            }
            std::size_t sub_offset = payload_offset + 4u;
            if ((sprite.flags & 1u) != 0u) {
                std::uint32_t rel = 0;
                if (!br.read_u32_le(rel)) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_SPRITE rel offset");
                }
                sub_offset = payload_offset + rel;
            }
            auto blk_res = parse_container_block(sub_offset, ctx, depth + 1);
            if (!blk_res.ok()) {
                return Result<Ap2Tag>::failure(blk_res.error.code, blk_res.error.message);
            }
            sprite.block = std::make_shared<const Ap2ContainerBlock>(std::move(*blk_res.value));
            out.payload = std::move(sprite);
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x7Au: {
            auto bc_res = decode_bytecode(payload, ctx.dialect, ctx.make_resolver());
            if (!bc_res.ok()) {
                return Result<Ap2Tag>::failure(bc_res.error.code, bc_res.error.message);
            }
            out.payload = Ap2DoActionTag{std::move(*bc_res.value)};
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x7Bu: {
            if (payload.size() < 8u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_BUTTON");
            }
            BinaryReader br(payload);
            Ap2DefineButtonTag btn;
            if (!br.read_u16_le(btn.flags) ||
                !br.read_u16_le(btn.button_id) ||
                !br.read_u16_le(btn.source_tags_count) ||
                !br.read_u16_le(btn.bytecode_count)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_BUTTON header");
            }
            btn.states.reserve(btn.source_tags_count);
            for (std::uint16_t i = 0; i < btn.source_tags_count; ++i) {
                std::uint16_t loc = 0;
                if (!br.read_u16_le(loc)) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_BUTTON loc");
                }
                if (loc + 8u > payload.size()) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "AP2_DEFINE_BUTTON record out of bounds");
                }
                BinaryReader sr(payload, loc);
                Ap2ButtonStateRecord rec;
                if (!sr.read_u32_le(rec.status_bitmask) ||
                    !sr.read_u16_le(rec.depth) ||
                    !sr.read_u16_le(rec.src_tag_id)) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_BUTTON record");
                }
                if ((rec.status_bitmask & 0x20u) != 0u) {
                    std::uint8_t b = 0;
                    if (sr.read_u8(b) && sr.skip(3u)) {
                        rec.blend = b;
                    }
                }
                if ((rec.status_bitmask & 0x100u) != 0u) {
                    std::int32_t a = 0, d = 0;
                    if (sr.read_i32_le(a) && sr.read_i32_le(d)) {
                        rec.transform.a = a / 1024.0f;
                        rec.transform.d = d / 1024.0f;
                    }
                }
                if ((rec.status_bitmask & 0x200u) != 0u) {
                    std::int32_t b = 0, c = 0;
                    if (sr.read_i32_le(b) && sr.read_i32_le(c)) {
                        rec.transform.b = b / 1024.0f;
                        rec.transform.c = c / 1024.0f;
                    }
                }
                if ((rec.status_bitmask & 0x400u) != 0u) {
                    std::int32_t tx = 0, ty = 0;
                    if (sr.read_i32_le(tx) && sr.read_i32_le(ty)) {
                        rec.transform.tx = tx / 20.0f;
                        rec.transform.ty = ty / 20.0f;
                    }
                }
                btn.states.push_back(rec);
            }
            out.payload = std::move(btn);
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x7Du: {
            if (payload.size() < 12u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_TEXT");
            }
            BinaryReader br(payload);
            Ap2DefineTextTag txt;
            std::uint16_t line_count = 0;
            std::uint16_t sub_total = 0;
            std::uint16_t line_off = 0;
            std::uint16_t sub_base = 0;
            if (!br.read_u16_le(txt.flags) ||
                !br.read_u16_le(txt.text_id) ||
                !br.read_u16_le(line_count) ||
                !br.read_u16_le(sub_total) ||
                !br.read_u16_le(line_off) ||
                !br.read_u16_le(sub_base)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_TEXT header");
            }
            (void)sub_total;
            txt.lines.reserve(line_count);
            for (std::uint16_t i = 0; i < line_count; ++i) {
                const std::size_t off = static_cast<std::size_t>(line_off) + static_cast<std::size_t>(i) * 20u;
                if (off + 20u > payload.size()) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "AP2_DEFINE_TEXT line out of bounds");
                }
                BinaryReader lr(payload, off);
                Ap2TextLine line;
                std::uint16_t glyph_count = 0;
                std::uint16_t font_tag = 0;
                std::int16_t xpos = 0;
                std::int16_t ypos = 0;
                std::uint16_t sub_idx = 0;
                std::uint32_t rgba = 0;
                if (!lr.read_u32_le(line.chunk_flags) ||
                    !lr.read_u16_le(glyph_count) ||
                    !lr.read_u16_le(font_tag) ||
                    !lr.read_u16_le(line.font_height) ||
                    !lr.read_i16_le(xpos) ||
                    !lr.read_i16_le(ypos) ||
                    !lr.read_u16_le(sub_idx) ||
                    !lr.read_u32_le(rgba)) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_TEXT line");
                }
                if ((line.chunk_flags & 0x1u) != 0u) line.x = static_cast<float>(xpos) / 20.0f;
                if ((line.chunk_flags & 0x2u) != 0u) line.y = static_cast<float>(ypos) / 20.0f;
                if ((line.chunk_flags & 0x8u) != 0u) line.font_tag = font_tag;
                line.color = unpack_rgba_abgr_le(rgba);

                const std::size_t gbase = static_cast<std::size_t>(sub_base) + static_cast<std::size_t>(sub_idx) * 4u;
                if (gbase + static_cast<std::size_t>(glyph_count) * 4u <= payload.size()) {
                    BinaryReader gr(payload, gbase);
                    line.glyphs.reserve(glyph_count);
                    for (std::uint16_t g = 0; g < glyph_count; ++g) {
                        std::uint16_t gidx = 0;
                        std::int16_t xoff = 0;
                        if (!gr.read_u16_le(gidx) || !gr.read_i16_le(xoff)) break;
                        line.glyphs.push_back(Ap2TextGlyph{gidx, static_cast<float>(xoff) / 20.0f});
                    }
                }
                txt.lines.push_back(std::move(line));
            }
            out.payload = std::move(txt);
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x7Eu: {
            if (payload.size() < 44u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_EDIT_TEXT");
            }
            BinaryReader br(payload);
            Ap2DefineEditTextTag et;
            std::uint16_t aux_ref = 0;
            std::uint32_t rgba = 0;
            std::int32_t f1 = 0, f2 = 0, f3 = 0, f4 = 0;
            std::uint16_t var_ref = 0;
            std::uint16_t def_ref = 0;
            if (!br.read_u32_le(et.flags) ||
                !br.read_u16_le(et.edit_text_id) ||
                !br.read_u16_le(et.font_tag_id) ||
                !br.read_u16_le(et.font_height) ||
                !br.read_u16_le(aux_ref) ||
                !br.read_u16_le(et.unk_fields[0]) ||
                !br.read_u16_le(et.unk_fields[1]) ||
                !br.read_u16_le(et.unk_fields[2]) ||
                !br.read_u16_le(et.unk_fields[3]) ||
                !br.read_u32_le(rgba) ||
                !br.read_i32_le(f1) || !br.read_i32_le(f2) ||
                !br.read_i32_le(f3) || !br.read_i32_le(f4) ||
                !br.read_u16_le(var_ref) ||
                !br.read_u16_le(def_ref)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_EDIT_TEXT fields");
            }
            et.aux_string = ctx.resolve_string(aux_ref);
            et.color = unpack_rgba_abgr_le(rgba);
            et.rect_lrtb = {f1 / 20.0f, f2 / 20.0f, f3 / 20.0f, f4 / 20.0f};
            et.variable_name = ctx.resolve_string(var_ref);
            if ((et.flags & 0x80u) != 0u) {
                et.default_text = ctx.resolve_string(def_ref);
            }
            out.payload = std::move(et);
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x7Fu: {
            auto po_res = parse_place_object(payload, ctx);
            if (!po_res.ok()) {
                return Result<Ap2Tag>::failure(po_res.error.code, po_res.error.message);
            }
            out.payload = std::move(*po_res.value);
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x80u: {
            if (payload.size() < 4u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_REMOVE_OBJECT");
            }
            BinaryReader br(payload);
            Ap2RemoveObjectTag rm;
            if (!br.read_u16_le(rm.object_id) || !br.read_u16_le(rm.depth)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_REMOVE_OBJECT");
            }
            out.payload = rm;
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x82u: {
            if (payload.size() < 12u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_MORPH_SHAPE");
            }
            BinaryReader br(payload);
            std::uint16_t u1 = 0, u2 = 0;
            Ap2DefineMorphShapeTag ms;
            if (!br.read_u16_le(u1) || !br.read_u16_le(u2) ||
                !br.read_u16_le(ms.shape_id) || !br.read_u16_le(ms.count1) ||
                !br.read_u16_le(ms.count2) || !br.read_u16_le(ms.contour_count)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_DEFINE_MORPH_SHAPE header");
            }
            out.payload = ms;
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x83u: {
            if (payload.size() < 8u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_IMAGE");
            }
            BinaryReader br(payload);
            Ap2ImageTag img;
            if (!br.read_u32_le(img.flags) ||
                !br.read_u16_le(img.image_id) ||
                !br.read_u16_le(img.name_ref)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_IMAGE fields");
            }
            img.name = ctx.resolve_string(img.name_ref);
            if ((img.flags & 0x2u) != 0u) {
                img.name = "SWFA-" + img.name;
            }
            out.payload = std::move(img);
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x84u: {
            if (payload.size() < 4u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_SHAPE");
            }
            BinaryReader br(payload);
            Ap2ShapeTag shp;
            if (!br.read_u16_le(shp.unknown) || !br.read_u16_le(shp.shape_id)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_SHAPE fields");
            }
            shp.shape_reference = ctx.exported_name + "_shape" + std::to_string(shp.shape_id);
            out.payload = std::move(shp);
            return Result<Ap2Tag>::success(std::move(out));
        }

        case 0x88u: {
            if (payload.size() < 4u) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_PLACE_CAMERA");
            }
            BinaryReader br(payload);
            Ap2PlaceCameraTag cam;
            if (!br.read_u16_le(cam.flags) || !br.read_u16_le(cam.camera_id)) {
                return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_PLACE_CAMERA header");
            }
            if ((cam.flags & 0x1u) != 0u) {
                std::int32_t cx = 0, cy = 0, cz = 0;
                if (!br.read_i32_le(cx) || !br.read_i32_le(cy) || !br.read_i32_le(cz)) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_PLACE_CAMERA center");
                }
                cam.center = std::array<float, 3>{cx / 20.0f, cy / 20.0f, cz / 20.0f};
            }
            if ((cam.flags & 0x2u) != 0u) {
                std::int32_t fl = 0;
                if (!br.read_i32_le(fl)) {
                    return Result<Ap2Tag>::failure(ErrorCode::UnexpectedEof, "truncated AP2_PLACE_CAMERA focal_length");
                }
                cam.focal_length = fl / 20.0f;
            }
            out.payload = cam;
            return Result<Ap2Tag>::success(std::move(out));
        }

        default: {
            Ap2UnknownTag unk;
            unk.tag_id = tag_id;
            unk.payload_size = payload_size;
            unk.raw_payload.assign(payload.begin(), payload.end());
            out.payload = std::move(unk);
            return Result<Ap2Tag>::success(std::move(out));
        }
    }
}

[[nodiscard]] Result<Ap2ContainerBlock> parse_container_block(
    std::size_t block_offset,
    const Ap2ParseContext& ctx,
    int depth) {
    if (block_offset > ctx.data.size() || ctx.data.size() - block_offset < 24u) {
        return Result<Ap2ContainerBlock>::failure(
            ErrorCode::UnexpectedEof, "AP2 container block shorter than 24-byte header");
    }

    BinaryReader br(ctx.data, block_offset);
    Ap2ContainerBlock block;
    std::uint16_t label_count = 0;
    std::uint32_t frame_count = 0;
    std::uint32_t tag_count = 0;
    std::uint32_t labels_rel = 0;
    std::uint32_t frames_rel = 0;
    std::uint32_t tags_rel = 0;

    if (!br.read_u16_le(block.flags) ||
        !br.read_u16_le(label_count) ||
        !br.read_u32_le(frame_count) ||
        !br.read_u32_le(tag_count) ||
        !br.read_u32_le(labels_rel) ||
        !br.read_u32_le(frames_rel) ||
        !br.read_u32_le(tags_rel)) {
        return Result<Ap2ContainerBlock>::failure(
            ErrorCode::UnexpectedEof, "truncated AP2 container block header");
    }

    if (frame_count > 0u) {
        const std::size_t f_off = block_offset + frames_rel;
        const std::size_t f_bytes = static_cast<std::size_t>(frame_count) * 4u;
        if (f_off > ctx.data.size() || f_bytes > ctx.data.size() - f_off) {
            return Result<Ap2ContainerBlock>::failure(
                ErrorCode::UnexpectedEof, "AP2 frame table exceeds buffer");
        }
        BinaryReader fr(ctx.data, f_off);
        block.frames.reserve(frame_count);
        for (std::uint32_t i = 0; i < frame_count; ++i) {
            std::uint32_t w = 0;
            if (!fr.read_u32_le(w)) {
                return Result<Ap2ContainerBlock>::failure(ErrorCode::UnexpectedEof, "truncated AP2 frame word");
            }
            block.frames.push_back(Ap2Frame{w & 0xFFFFFu, (w >> 20u) & 0xFFFu});
        }
    }

    if (label_count > 0u) {
        const std::size_t l_off = block_offset + labels_rel;
        const std::size_t l_bytes = static_cast<std::size_t>(label_count) * 4u;
        if (l_off > ctx.data.size() || l_bytes > ctx.data.size() - l_off) {
            return Result<Ap2ContainerBlock>::failure(
                ErrorCode::UnexpectedEof, "AP2 label table exceeds buffer");
        }
        BinaryReader lr(ctx.data, l_off);
        block.labels.reserve(label_count);
        for (std::uint16_t i = 0; i < label_count; ++i) {
            Ap2Label lbl;
            if (!lr.read_u16_le(lbl.frame) || !lr.read_u16_le(lbl.name_ref)) {
                return Result<Ap2ContainerBlock>::failure(ErrorCode::UnexpectedEof, "truncated AP2 label");
            }
            lbl.name = ctx.resolve_string(lbl.name_ref);
            block.labels.push_back(std::move(lbl));
        }
    }

    if (tag_count > 0u) {
        if (tags_rel > ctx.data.size() - block_offset) {
            return Result<Ap2ContainerBlock>::failure(
                ErrorCode::UnexpectedEof, "AP2 tags offset exceeds buffer");
        }
        std::size_t cur = block_offset + tags_rel;
        if (tag_count > (ctx.data.size() - cur) / 4u) {
            return Result<Ap2ContainerBlock>::failure(
                ErrorCode::UnexpectedEof, "AP2 tag_count exceeds remaining buffer");
        }
        block.tags.reserve(tag_count);
        for (std::uint32_t i = 0; i < tag_count; ++i) {
            if (cur + 4u > ctx.data.size()) {
                return Result<Ap2ContainerBlock>::failure(
                    ErrorCode::UnexpectedEof, "AP2 tag header exceeds buffer");
            }
            const std::uint32_t h = load_u32_le(ctx.data, cur);
            const auto tag_id = static_cast<std::uint16_t>((h >> 22u) & 0x3FFu);
            const std::uint32_t size = h & 0x3FFFFFu;
            if (size > 0x200000u) {
                return Result<Ap2ContainerBlock>::failure(
                    ErrorCode::CorruptData, "AP2 tag size exceeds 0x200000 limit");
            }
            const std::size_t payload_off = cur + 4u;
            const std::size_t aligned_size = (static_cast<std::size_t>(size) + 3u) & ~std::size_t{3u};
            if (payload_off > ctx.data.size() || size > ctx.data.size() - payload_off) {
                return Result<Ap2ContainerBlock>::failure(
                    ErrorCode::UnexpectedEof, "AP2 tag payload exceeds buffer");
            }

            auto tag_res = parse_single_tag(tag_id, size, payload_off, ctx, depth);
            if (!tag_res.ok()) {
                return Result<Ap2ContainerBlock>::failure(
                    tag_res.error.code,
                    "tag #" + std::to_string(i) + " (" + std::string(ap2_tag_name(tag_id)) + "): " +
                        tag_res.error.message);
            }
            block.tags.push_back(std::move(*tag_res.value));
            cur += aligned_size + 4u;
        }
    }

    return Result<Ap2ContainerBlock>::success(std::move(block));
}

}

std::string_view ap2_tag_name(std::uint16_t tag_id) noexcept {
    switch (tag_id) {
        case 0x00: return "END";
        case 0x01: return "SHOW_FRAME";
        case 0x0C: return "DO_ACTION";
        case 0x1A: return "PLACE_OBJECT2";
        case 0x1C: return "REMOVE_OBJECT2";
        case 0x27: return "DEFINE_SPRITE";
        case 0x3B: return "DO_INIT_ACTION";
        case 0x46: return "PLACE_OBJECT3";
        case 0x64: return "AFP_IMAGE";
        case 0x65: return "AFP_DEFINE_SOUND";
        case 0x66: return "AFP_SOUND_STREAM_BLOCK";
        case 0x67: return "AFP_DEFINE_FONT";
        case 0x68: return "AFP_DEFINE_SHAPE";
        case 0x6E: return "AEP_PLACE_OBJECT";
        case 0x78: return "AP2_DEFINE_FONT";
        case 0x79: return "AP2_DEFINE_SPRITE";
        case 0x7A: return "AP2_DO_ACTION";
        case 0x7B: return "AP2_DEFINE_BUTTON";
        case 0x7C: return "AP2_DEFINE_BUTTON_SOUND";
        case 0x7D: return "AP2_DEFINE_TEXT";
        case 0x7E: return "AP2_DEFINE_EDIT_TEXT";
        case 0x7F: return "AP2_PLACE_OBJECT";
        case 0x80: return "AP2_REMOVE_OBJECT";
        case 0x81: return "AP2_START_SOUND";
        case 0x82: return "AP2_DEFINE_MORPH_SHAPE";
        case 0x83: return "AP2_IMAGE";
        case 0x84: return "AP2_SHAPE";
        case 0x85: return "AP2_SOUND";
        case 0x86: return "AP2_VIDEO";
        case 0x88: return "AP2_PLACE_CAMERA";
        case 0x89: return "AP2_SCALING_GRID";
        default:   return "UNKNOWN_TAG";
    }
}

Result<Ap2Movie> parse_ap2(
    ByteSpan ap2_data,
    ByteSpan bsi_data,
    const Dialect& dialect) {
    if (ap2_data.size() < 56u) {
        return Result<Ap2Movie>::failure(
            ErrorCode::UnexpectedEof, "AP2 buffer shorter than 56-byte header");
    }

    std::vector<std::byte> buf(ap2_data.begin(), ap2_data.end());
    if (!bsi_data.empty()) {
        Error bsi_err = apply_bsi(buf, bsi_data);
        if (!bsi_err.ok()) {
            return Result<Ap2Movie>::failure(
                bsi_err.code, "BSI descramble failed: " + bsi_err.message);
        }
    }

    const std::uint8_t m0 = std::to_integer<std::uint8_t>(buf[0]);
    const std::uint8_t m1 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(buf[1]) & 0x7Fu);
    const std::uint8_t m2 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(buf[2]) & 0x7Fu);
    const std::uint8_t m3 = static_cast<std::uint8_t>(std::to_integer<std::uint8_t>(buf[3]) & 0x7Fu);
    if (m1 != '2' || m2 != 'P' || m3 != 'A') {
        return Result<Ap2Movie>::failure(ErrorCode::UnsupportedFormat, "invalid AP2 header magic");
    }

    const std::uint8_t max_ver = dialect.allow_pes_extensions ? 11u : 10u;
    if (m0 < 7u || m0 > max_ver) {
        return Result<Ap2Movie>::failure(
            ErrorCode::UnsupportedDialect,
            "unsupported AP2 container version " + std::to_string(m0));
    }

    BinaryReader hr(buf, 4u);
    Ap2Movie movie;
    Ap2Header& hdr = movie.header;
    hdr.container_version = m0;

    std::uint32_t raw_fps = 0;
    std::uint32_t raw_bg = 0;

    if (!hr.read_u32_le(hdr.total_length) ||
        !hr.read_u16_le(hdr.data_version) ||
        !hr.read_u16_le(hdr.name_ref) ||
        !hr.read_u32_le(hdr.flags) ||
        !hr.read_u16_le(hdr.rect_lrtb[0]) ||
        !hr.read_u16_le(hdr.rect_lrtb[1]) ||
        !hr.read_u16_le(hdr.rect_lrtb[2]) ||
        !hr.read_u16_le(hdr.rect_lrtb[3]) ||
        !hr.read_u32_le(raw_fps) ||
        !hr.read_u32_le(raw_bg) ||
        !hr.read_u16_le(hdr.export_count) ||
        !hr.read_i16_le(hdr.import_group_count) ||
        !hr.read_u32_le(hdr.root_container_offset) ||
        !hr.read_u32_le(hdr.exports_offset) ||
        !hr.read_u32_le(hdr.imports_offset) ||
        !hr.read_u32_le(hdr.string_table_offset) ||
        !hr.read_u32_le(hdr.string_table_size)) {
        return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "truncated AP2 header");
    }

    if (hdr.total_length > buf.size()) {
        return Result<Ap2Movie>::failure(
            ErrorCode::UnexpectedEof, "AP2 header total_length exceeds buffer size");
    }

    if ((hdr.flags & 0x1u) != 0u) {
        hdr.has_bg_color = true;
        hdr.bg_color = unpack_rgba_abgr_le(raw_bg);
    }

    if ((hdr.flags & 0x2u) != 0u) {
        hdr.fps = static_cast<float>(static_cast<std::int32_t>(raw_fps)) / 1024.0f;
    } else {
        hdr.fps = std::bit_cast<float>(raw_fps);
    }

    if ((hdr.flags & 0x4u) != 0u) {
        std::uint32_t init_off = 0;
        if (!hr.read_u32_le(init_off)) {
            return Result<Ap2Movie>::failure(
                ErrorCode::UnexpectedEof, "truncated AP2 60-byte header init_table_offset");
        }
        hdr.init_table_offset = init_off;
    }

    if (hdr.string_table_offset > buf.size() ||
        hdr.string_table_size > buf.size() - hdr.string_table_offset) {
        return Result<Ap2Movie>::failure(
            ErrorCode::UnexpectedEof, "AP2 string table exceeds buffer size");
    }

    if (hdr.string_table_size > 0u) {
        auto str_span = std::span<std::byte>(buf).subspan(hdr.string_table_offset, hdr.string_table_size);
        movie.string_table_was_obfuscated = deobfuscate_ap2_string_table(str_span, hdr.data_version);
    }

    Ap2ParseContext ctx;
    ctx.data = buf;
    ctx.string_table_offset = hdr.string_table_offset;
    ctx.string_table_size = hdr.string_table_size;
    ctx.dialect = dialect;
    ctx.warnings = &movie.warnings;

    hdr.exported_name = ctx.resolve_string(hdr.name_ref);
    ctx.exported_name = hdr.exported_name;

    if (hdr.data_version != 0x200u) {
        movie.warnings.push_back(
            "non-0x200 AP2 data_version (" + std::to_string(hdr.data_version) + ")");
        return Result<Ap2Movie>::success(std::move(movie));
    }

    if (hdr.export_count > 0u && hdr.exports_offset != 0u) {
        const std::size_t exp_bytes = static_cast<std::size_t>(hdr.export_count) * 4u;
        if (hdr.exports_offset > buf.size() || exp_bytes > buf.size() - hdr.exports_offset) {
            return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "AP2 exports table out of bounds");
        }
        BinaryReader er(buf, hdr.exports_offset);
        movie.exports.reserve(hdr.export_count);
        for (std::uint16_t i = 0; i < hdr.export_count; ++i) {
            Ap2Export ex;
            if (!er.read_u16_le(ex.tag_id) || !er.read_u16_le(ex.name_ref)) {
                return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "truncated AP2 export");
            }
            ex.name = ctx.resolve_string(ex.name_ref);
            movie.exports.push_back(std::move(ex));
        }
    }

    if (hdr.import_group_count > 0 && hdr.imports_offset != 0u) {
        const std::size_t groups = static_cast<std::size_t>(hdr.import_group_count);
        const std::size_t group_bytes = groups * 4u;
        if (hdr.imports_offset > buf.size() || group_bytes > buf.size() - hdr.imports_offset) {
            return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "AP2 import groups out of bounds");
        }
        BinaryReader gr(buf, hdr.imports_offset);
        BinaryReader ir(buf, static_cast<std::size_t>(hdr.imports_offset) + group_bytes);
        for (std::size_t g = 0; g < groups; ++g) {
            std::uint16_t swf_ref = 0;
            std::uint16_t count = 0;
            if (!gr.read_u16_le(swf_ref) || !gr.read_u16_le(count)) {
                return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "truncated AP2 import group");
            }
            const std::string swf_name = ctx.resolve_string(swf_ref);
            for (std::uint16_t k = 0; k < count; ++k) {
                Ap2Import imp;
                imp.source_swf = swf_name;
                if (!ir.read_u16_le(imp.local_tag_id) || !ir.read_u16_le(imp.name_ref)) {
                    return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "truncated AP2 import entry");
                }
                imp.name = ctx.resolve_string(imp.name_ref);
                movie.imports.push_back(std::move(imp));
            }
        }
    }

    auto root_res = parse_container_block(hdr.root_container_offset, ctx, 0);
    if (!root_res.ok()) {
        return Result<Ap2Movie>::failure(root_res.error.code, root_res.error.message);
    }
    movie.root = std::move(*root_res.value);

    if (hdr.init_table_offset.has_value() && *hdr.init_table_offset != 0u) {
        const std::size_t init_base = *hdr.init_table_offset;
        if (init_base + 4u > buf.size()) {
            return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "AP2 initializer header out of bounds");
        }
        BinaryReader inr(buf, init_base);
        std::uint16_t unk = 0;
        std::uint16_t count = 0;
        if (!inr.read_u16_le(unk) || !inr.read_u16_le(count)) {
            return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "truncated AP2 initializer header");
        }
        movie.initializers.reserve(count);
        for (std::uint16_t i = 0; i < count; ++i) {
            Ap2Initializer init;
            if (!inr.read_u16_le(init.tag_id) ||
                !inr.read_u16_le(init.frame) ||
                !inr.read_u32_le(init.bytecode_offset) ||
                !inr.read_u32_le(init.bytecode_length)) {
                return Result<Ap2Movie>::failure(ErrorCode::UnexpectedEof, "truncated AP2 initializer row");
            }
            if (init.bytecode_length > 0u) {
                const std::size_t bc_off = init_base + init.bytecode_offset;
                if (bc_off > buf.size() || init.bytecode_length > buf.size() - bc_off) {
                    return Result<Ap2Movie>::failure(
                        ErrorCode::UnexpectedEof, "AP2 initializer bytecode out of bounds");
                }
                auto bc_res = decode_bytecode(
                    ByteSpan(buf).subspan(bc_off, init.bytecode_length),
                    dialect,
                    ctx.make_resolver());
                if (!bc_res.ok()) {
                    return Result<Ap2Movie>::failure(
                        bc_res.error.code, "AP2 initializer bytecode failed: " + bc_res.error.message);
                }
                init.bytecode = std::move(*bc_res.value);
            }
            movie.initializers.push_back(std::move(init));
        }
    }

    return Result<Ap2Movie>::success(std::move(movie));
}

}
