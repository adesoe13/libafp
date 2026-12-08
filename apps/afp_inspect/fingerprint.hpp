#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "libafp/libafp.hpp"

#include "audit.hpp"
#include "json.hpp"

namespace afp_inspect {

struct FingerprintOptions {
    std::size_t max_files = 0;
    std::size_t max_canaries = 48;
    std::size_t min_coverage = 2;
    std::size_t max_frames = 6;
    unsigned jobs = 1;
    unsigned sample_ticks = 24;
    std::uint64_t tick_cap = 20000;
    std::size_t top_uncovered = 40;
};

struct FingerprintScanStats {
    std::size_t files_scanned = 0;
    std::size_t files_failed = 0;
    std::size_t files_skipped = 0;
    std::size_t packages_ok = 0;
    std::size_t packages_rejected = 0;
    std::size_t clips_parsed = 0;
    std::size_t clips_parse_failed = 0;
    std::size_t clips_stage_failed = 0;
    std::size_t clips_duplicate_name = 0;
    std::size_t clips_candidates = 0;
    std::uint64_t ticks_stepped = 0;
    std::uint64_t ticks_sampled = 0;
    std::map<std::string, std::uint64_t> reject_reasons;
    std::vector<std::string> error_samples;

    void record_error(const std::string& message) {
        if (error_samples.size() < 24u) error_samples.push_back(message);
    }
    void merge(const FingerprintScanStats& other) {
        files_scanned += other.files_scanned;
        files_failed += other.files_failed;
        files_skipped += other.files_skipped;
        packages_ok += other.packages_ok;
        packages_rejected += other.packages_rejected;
        clips_parsed += other.clips_parsed;
        clips_parse_failed += other.clips_parse_failed;
        clips_stage_failed += other.clips_stage_failed;
        clips_duplicate_name += other.clips_duplicate_name;
        clips_candidates += other.clips_candidates;
        ticks_stepped += other.ticks_stepped;
        ticks_sampled += other.ticks_sampled;
        for (const auto& [key, count] : other.reject_reasons) reject_reasons[key] += count;
        for (const auto& e : other.error_samples) record_error(e);
    }
};

using FeatureId = std::uint32_t;

inline constexpr std::string_view kBlendNames[]{
    "normal", "normal_swf1", "layer", "multiply", "screen", "lighten", "darken", "difference",
    "additive", "subtractive", "invert", "alpha", "erase", "overlay", "hard_light",
    "subtractive_ext70", "exclusion_ext75", "additive_ext79", "custom"};
inline constexpr std::string_view kFilterNames[]{
    "drop_shadow", "blur", "glow", "bevel", "gradient_glow", "color_matrix", "gradient_bevel",
    "hsv", "hsv_mono", "custom_2param", "lookup_table", "unknown"};

[[nodiscard]] constexpr std::size_t blend_index(afp::render::BlendMode mode) noexcept {
    using M = afp::render::BlendMode;
    switch (mode) {
        case M::Normal: return 0;
        case M::NormalSwf1: return 1;
        case M::Layer: return 2;
        case M::Multiply: return 3;
        case M::Screen: return 4;
        case M::Lighten: return 5;
        case M::Darken: return 6;
        case M::Difference: return 7;
        case M::Additive: return 8;
        case M::Subtractive: return 9;
        case M::Invert: return 10;
        case M::Alpha: return 11;
        case M::Erase: return 12;
        case M::Overlay: return 13;
        case M::HardLight: return 14;
        case M::SubtractiveExt70: return 15;
        case M::ExclusionExt75: return 16;
        case M::AdditiveExt79: return 17;
        case M::Custom: return 18;
    }
    return 18;
}
[[nodiscard]] constexpr std::size_t filter_index(afp::render::FilterKind kind) noexcept {
    using K = afp::render::FilterKind;
    switch (kind) {
        case K::DropShadow: return 0;
        case K::Blur: return 1;
        case K::Glow: return 2;
        case K::Bevel: return 3;
        case K::GradientGlow: return 4;
        case K::ColorMatrix: return 5;
        case K::GradientBevel: return 6;
        case K::Hsv: return 7;
        case K::HsvMono: return 8;
        case K::Custom2Param: return 9;
        case K::LookupTable: return 10;
        case K::Unknown: return 11;
    }
    return 11;
}

enum class IrFeature : std::uint8_t {
    Draw, DrawGe2d, Ge2dResolved, Ge2dUnresolved, DrawTexture, TextureResolved, TextureUnresolved,
    DrawSolid, TextureOverride, Text, NativeSize, ColorAdd, ColorMul, Rotate, Scale, UvRemap,
    RectClip, RectClipClear, DrawRectClipped, DrawMasked, DrawFiltered, MaskStencil, MaskVector,
    MaskAlpha, MaskNest2, MaskNest3, VmaskPlain, VmaskColored, VmaskEmpty, Vmask3d, ThreeD,
    FrameEmpty, LayerIsolated, FilterRgba4x5,
    Draws1, Draws2_8, Draws9_32, Draws33_128, Draws129,
    Count
};
inline constexpr std::string_view kIrNames[]{
    "draw", "draw:ge2d", "ge2d:resolved", "ge2d:unresolved", "draw:texture", "texture:resolved",
    "texture:unresolved", "draw:solid", "texture_override", "text", "native_size", "color_add",
    "color_mul", "xform:rotate", "xform:scale", "uv_remap", "rectclip", "rectclip:clear",
    "draw:rectclipped", "draw:masked", "draw:filtered", "mask:stencil", "mask:vector", "mask:alpha",
    "mask:nest:2", "mask:nest:3", "vmask:plain", "vmask:colored", "vmask:empty", "vmask:3d", "3d",
    "frame:empty", "layer:isolated", "filter:colormatrix:rgba4x5",
    "draws:1", "draws:2-8", "draws:9-32", "draws:33-128", "draws:129+"};
static_assert(std::size(kIrNames) == static_cast<std::size_t>(IrFeature::Count));

class FeatureRegistry {
public:
    FeatureRegistry() {
        for (std::size_t i = 0; i < std::size(kIrNames); ++i) ir_.base[i] = intern("ir:" + std::string(kIrNames[i]));
        for (std::size_t i = 0; i < std::size(kBlendNames); ++i) {
            ir_.blend[i] = intern("ir:blend:" + std::string(kBlendNames[i]));
            ir_.layer[i] = intern("ir:layer:" + std::string(kBlendNames[i]));
        }
        for (std::size_t i = 0; i < std::size(kFilterNames); ++i) ir_.filter[i] = intern("ir:filter:" + std::string(kFilterNames[i]));
        for (std::uint32_t raw = 0; raw < ir_.raw_blend.size(); ++raw) {
            ir_.raw_blend[raw] = intern("ir:raw_blend:" + std::to_string(raw));
        }
    }

    [[nodiscard]] FeatureId intern(std::string_view name) {
        std::scoped_lock lock(mutex_);
        const auto it = ids_.find(name);
        if (it != ids_.end()) return it->second;
        const auto id = static_cast<FeatureId>(names_.size());
        names_.emplace_back(name);
        ids_.emplace(names_.back(), id);
        return id;
    }
    [[nodiscard]] const std::vector<std::string>& names() const noexcept { return names_; }

    struct Ir {
        std::array<FeatureId, static_cast<std::size_t>(IrFeature::Count)> base{};
        std::array<FeatureId, std::size(kBlendNames)> blend{};
        std::array<FeatureId, std::size(kBlendNames)> layer{};
        std::array<FeatureId, std::size(kFilterNames)> filter{};
        std::array<FeatureId, 256> raw_blend{};
    };
    [[nodiscard]] const Ir& ir() const noexcept { return ir_; }

private:
    struct Hash {
        using is_transparent = void;
        [[nodiscard]] std::size_t operator()(std::string_view name) const noexcept {
            return std::hash<std::string_view>{}(name);
        }
    };
    std::mutex mutex_;
    std::unordered_map<std::string, FeatureId, Hash, std::equal_to<>> ids_;
    std::vector<std::string> names_;
    Ir ir_;
};

inline void sorted_add(std::vector<FeatureId>& v, FeatureId id) {
    const auto it = std::lower_bound(v.begin(), v.end(), id);
    if (it == v.end() || *it != id) v.insert(it, id);
}
inline void sorted_union(std::vector<FeatureId>& a, const std::vector<FeatureId>& b) {
    if (b.empty()) return;
    if (a.empty()) {
        a = b;
        return;
    }
    std::vector<FeatureId> out;
    out.reserve(a.size() + b.size());
    std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
    a = std::move(out);
}
inline void sort_unique(std::vector<FeatureId>& v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
}

inline std::size_t sorted_overlap(const std::vector<FeatureId>& a, const std::vector<FeatureId>& b) {
    std::size_t i = 0, j = 0, n = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i] < b[j]) ++i;
        else if (b[j] < a[i]) ++j;
        else { ++n; ++i; ++j; }
    }
    return n;
}

[[nodiscard]] inline std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
[[nodiscard]] inline std::string hex16(std::uint32_t v) {
    char buffer[10];
    std::snprintf(buffer, sizeof(buffer), "0x%x", v);
    return buffer;
}
[[nodiscard]] inline const char* frame_bucket(long long n) {
    if (n <= 0) return "0";
    if (n == 1) return "1";
    if (n <= 8) return "2-8";
    if (n <= 30) return "9-30";
    if (n <= 120) return "31-120";
    if (n <= 600) return "121-600";
    if (n <= 2400) return "601-2400";
    return "2401+";
}
[[nodiscard]] inline const char* size_bucket(long long max_dimension) {
    if (max_dimension <= 128) return "<=128";
    if (max_dimension <= 256) return "<=256";
    if (max_dimension <= 512) return "<=512";
    if (max_dimension <= 1024) return "<=1024";
    if (max_dimension <= 2048) return "<=2048";
    return ">2048";
}

struct GeoTraits {
    bool vertex_color = false, textured = false, solid = false, uv_remap = false, region_label = false;
    bool tex2 = false, multi_prim = false, non_triangle = false, hidden = false, bounds_rect = false;
    bool big_endian = false, no_uvs = false;
    std::uint64_t triangles = 0;
    std::vector<std::string> labels;
};

struct TexTraits {
    std::string format;
    bool nearest = false, repeat = false, whole = false, multi_image = false, avslz = false;
    bool uvrect = false, imgrect = false;
    long long width = 0, height = 0;
};

struct PackageBindings {
    std::set<std::string, std::less<>> regions;
    std::map<std::string, GeoTraits, std::less<>> geo_traits;
    std::map<std::string, std::size_t> image_traits;
    std::vector<TexTraits> textures;
};

struct PendingClip {
    std::string name;
    afp::stage::LoadedMovie::Ptr movie;
    bool has_bsi = false;
};

[[nodiscard]] inline GeoTraits geo_traits(const afp::format::Ge2dShape& shape) {
    GeoTraits t;
    t.big_endian = shape.endian == afp::format::Endian::Big;
    t.bounds_rect = shape.has_bounds_rect;
    t.multi_prim = shape.primitives.size() > 1u;
    t.no_uvs = shape.uvs.empty();
    for (const auto& prim : shape.primitives) {
        const bool drawable = (prim.draw_flags & 0x01u) != 0u;
        t.hidden |= !drawable;
        t.non_triangle |= prim.kind != 4u;
        t.vertex_color |= (prim.draw_flags & 0x04u) != 0u;
        t.textured |= (prim.draw_flags & 0x02u) != 0u;
        t.solid |= (prim.draw_flags & 0x08u) != 0u;
        t.uv_remap |= (prim.draw_flags & 0x40u) != 0u;
        t.region_label |= prim.region_label.has_value();
        t.tex2 |= prim.tex2 != 0xFFu;
        if (drawable && prim.kind == 4u) t.triangles += prim.indices.size() / 3u;
        if ((prim.draw_flags & 0x02u) != 0u && prim.region_label) {
            if (std::find(t.labels.begin(), t.labels.end(), *prim.region_label) == t.labels.end()) {
                t.labels.push_back(*prim.region_label);
            }
        }
    }
    return t;
}

inline void add_geo_features(const GeoTraits& t, FeatureRegistry& reg, std::vector<FeatureId>& out) {
    const auto add = [&](bool on, std::string_view name) {
        if (on) out.push_back(reg.intern("ge2d:" + std::string(name)));
    };
    add(t.vertex_color, "vertex_color");
    add(t.textured, "textured");
    add(t.solid, "solid");
    add(t.uv_remap, "uv_remap");
    add(t.region_label, "region_label");
    add(t.tex2, "tex2");
    add(t.multi_prim, "multi_prim");
    add(t.non_triangle, "non_triangle");
    add(t.hidden, "hidden_prim");
    add(t.bounds_rect, "bounds_rect");
    add(t.big_endian, "big_endian");
    add(t.textured && t.no_uvs, "no_uvs");
    const char* bucket = t.triangles <= 2u ? "1-2" : t.triangles <= 16u ? "3-16" : t.triangles <= 128u ? "17-128" : "129+";
    out.push_back(reg.intern("ge2d:tris:" + std::string(bucket)));
}

inline void add_tex_features(const TexTraits& t, FeatureRegistry& reg, std::vector<FeatureId>& out) {
    out.push_back(reg.intern("tex:fmt:" + t.format));
    if (t.nearest) out.push_back(reg.intern("tex:nearest"));
    if (t.repeat) out.push_back(reg.intern("tex:repeat"));
    if (t.whole) out.push_back(reg.intern("tex:whole_canvas"));
    else out.push_back(reg.intern("tex:members"));
    if (t.multi_image) out.push_back(reg.intern("tex:multi_image"));
    if (t.avslz) out.push_back(reg.intern("tex:avslz"));
    if (t.uvrect) out.push_back(reg.intern("tex:uvrect"));
    if (t.imgrect) out.push_back(reg.intern("tex:imgrect"));
    out.push_back(reg.intern("tex:size:" + std::string(size_bucket(std::max(t.width, t.height)))));
}

struct MovieRefs {
    std::set<std::string> shapes;
    std::set<std::string> images;
};

inline void collect_movie_features(const afp::format::Ap2Movie& movie, const afp::Dialect& dialect,
                                   FeatureRegistry& reg, std::vector<FeatureId>& out, MovieRefs& refs) {
    namespace fmt = afp::format;
    using fmt::Ap2ContainerBlock;
    using fmt::Ap2PlaceObjectTag;
    using fmt::BytecodeProgram;

    std::unordered_set<const Ap2ContainerBlock*> seen_blocks;
    std::map<std::uint16_t, std::string_view> char_kinds;
    const auto classify = [&](const auto& self, const Ap2ContainerBlock& block) -> void {
        if (!seen_blocks.insert(&block).second) return;
        for (const auto& tag : block.tags) {
            if (const auto* sprite = std::get_if<fmt::Ap2DefineSpriteTag>(&tag.payload)) {
                char_kinds.try_emplace(sprite->sprite_id, "sprite");
                if (sprite->block) self(self, *sprite->block);
            } else if (const auto* shape = std::get_if<fmt::Ap2ShapeTag>(&tag.payload)) {
                char_kinds.try_emplace(shape->shape_id, "shape");
            } else if (const auto* image = std::get_if<fmt::Ap2ImageTag>(&tag.payload)) {
                char_kinds.try_emplace(image->image_id, "image");
            } else if (const auto* text = std::get_if<fmt::Ap2DefineTextTag>(&tag.payload)) {
                char_kinds.try_emplace(text->text_id, "text");
            } else if (const auto* edit = std::get_if<fmt::Ap2DefineEditTextTag>(&tag.payload)) {
                char_kinds.try_emplace(edit->edit_text_id, "edit_text");
            } else if (const auto* button = std::get_if<fmt::Ap2DefineButtonTag>(&tag.payload)) {
                char_kinds.try_emplace(button->button_id, "button");
            } else if (const auto* morph = std::get_if<fmt::Ap2DefineMorphShapeTag>(&tag.payload)) {
                char_kinds.try_emplace(morph->shape_id, "morph");
            } else if (const auto* font = std::get_if<fmt::Ap2DefineFontTag>(&tag.payload)) {
                char_kinds.try_emplace(font->font_id, "font");
            }
        }
    };
    classify(classify, movie.root);

    int max_nest = 0;
    bool has_do_action = false, has_events = false;
    std::size_t max_filter_stack = 0;
    std::unordered_set<const BytecodeProgram*> seen_programs;
    const auto scan_program = [&](const auto& self, const BytecodeProgram& program) -> void {
        if (!seen_programs.insert(&program).second) return;
        if (!program.is_ap2_bytecode || !program.warnings.empty()) out.push_back(reg.intern("script:undecoded"));
        for (const auto& inst : program.instructions) {
            const auto info = fmt::lookup_opcode(inst.opcode);
            out.push_back(reg.intern(info.is_known ? "op:" + lower_ascii(info.mnemonic)
                                                   : "op:unknown:" + hex16(inst.opcode)));
            for (const auto& item : inst.push_items) {
                if (item.kind != fmt::PushItemKind::BuiltinSymbol) continue;
                out.push_back(item.resolved_string.empty() ? reg.intern("builtin:" + hex16(item.builtin_symbol_id))
                                                           : reg.intern("builtin:" + item.resolved_string));
            }
            if (inst.fn_body) self(self, *inst.fn_body);
            if (inst.with_program) self(self, *inst.with_program);
        }
    };

    const auto scan_block = [&](const auto& self, const Ap2ContainerBlock& block, int depth) -> void {
        max_nest = std::max(max_nest, depth);
        for (const auto& tag : block.tags) {
            const bool unknown = std::holds_alternative<fmt::Ap2UnknownTag>(tag.payload);
            const auto name = fmt::ap2_tag_name(tag.tag_id);
            out.push_back(reg.intern(unknown && name == "UNKNOWN_TAG"
                                         ? "tag:unknown:" + hex16(tag.tag_id)
                                         : "tag:" + hex16(tag.tag_id) + ":" + lower_ascii(name)));
            if (const auto* po = std::get_if<Ap2PlaceObjectTag>(&tag.payload)) {
                if (po->is_update) out.push_back(reg.intern("place:update"));
                if (po->unhandled_flags != 0u) out.push_back(reg.intern("place:unhandled_flags"));
                if (po->clip_depth.has_value()) out.push_back(reg.intern("place:clip_depth"));
                if (po->blend.has_value()) {
                    const auto mode = afp::render::resolve_blend_mode(*po->blend, dialect);
                    out.push_back(reg.intern("place:blend:" + std::to_string(*po->blend) + ":" +
                                             std::string(kBlendNames[blend_index(mode)])));
                }
                for (const auto& filter : po->filters) {
                    out.push_back(reg.intern("place:filter:" + std::string(kFilterNames[filter_index(filter.spec.kind)])));
                    if (filter.is_hybrid_color_matrix_hsv) out.push_back(reg.intern("place:filter:hybrid_88b"));
                    if (filter.spec.color_matrix_mode == afp::ColorMatrixMode::Rgba4x5) {
                        out.push_back(reg.intern("place:filter:colormatrix:rgba4x5"));
                    }
                    if (!filter.spec.gradient_stops.empty()) out.push_back(reg.intern("place:filter:gradient_stops"));
                    if (!filter.spec.lut_data.empty()) out.push_back(reg.intern("place:filter:lut_table"));
                }
                max_filter_stack = std::max(max_filter_stack, po->filters.size());
                if (po->hsl_shift.has_value()) {
                    out.push_back(reg.intern("place:hsl"));
                    if (po->hsl_shift->mono) out.push_back(reg.intern("place:hsl:mono"));
                }
                if (!po->vector_mask.empty()) {
                    out.push_back(reg.intern("place:vmask"));
                    for (const auto& contour : po->vector_mask) {
                        if (contour.has_bezier_handles) out.push_back(reg.intern("place:vmask:bezier"));
                        if (contour.coords_32bit) out.push_back(reg.intern("place:vmask:coords32"));
                        if ((contour.vertex_flags & 0x20u) != 0u) out.push_back(reg.intern("place:vmask:vf20"));
                    }
                }
                if (po->colored_vector_mask.has_value()) out.push_back(reg.intern("place:vmask:colored"));
                if (po->enable_3d) out.push_back(reg.intern("place:3d"));
                if (po->has_3x3_matrix) out.push_back(reg.intern("place:3d:matrix"));
                if (po->tz.has_value()) out.push_back(reg.intern("place:3d:tz"));
                if (po->has_color_mul) out.push_back(reg.intern("place:color_mul"));
                if (po->has_color_add) out.push_back(reg.intern("place:color_add"));
                if (po->transform_2d.b != 0.0f || po->transform_2d.c != 0.0f) out.push_back(reg.intern("place:rotate"));
                if (po->transform_2d.a != 1.0f || po->transform_2d.d != 1.0f) out.push_back(reg.intern("place:scale"));
                if (po->transform_2d.tx != 0.0f || po->transform_2d.ty != 0.0f) out.push_back(reg.intern("place:translate"));
                if (!po->name.empty()) out.push_back(reg.intern("place:named"));
                if (po->has_rotation_origin) out.push_back(reg.intern("place:rot_origin"));
                if (po->image_placement.has_value()) out.push_back(reg.intern("place:image_placement"));
                if (po->pes_flag_0x200000) out.push_back(reg.intern("place:pes"));
                if (po->dummy_class_id.has_value()) out.push_back(reg.intern("place:dummy_class"));
                if (!po->events.empty()) {
                    has_events = true;
                    out.push_back(reg.intern("place:events"));
                    for (const auto& event : po->events) {
                        if (event.bytecode.has_value()) scan_program(scan_program, *event.bytecode);
                    }
                }
                if (po->src_tag_id.has_value()) {
                    const auto kind = char_kinds.find(*po->src_tag_id);
                    out.push_back(reg.intern("place:" + std::string(kind != char_kinds.end() ? kind->second : "unknown_char")));
                }
            } else if (const auto* sprite = std::get_if<fmt::Ap2DefineSpriteTag>(&tag.payload)) {
                if (sprite->block) self(self, *sprite->block, depth + 1);
            } else if (const auto* action = std::get_if<fmt::Ap2DoActionTag>(&tag.payload)) {
                has_do_action = true;
                scan_program(scan_program, action->bytecode);
            } else if (const auto* shape = std::get_if<fmt::Ap2ShapeTag>(&tag.payload)) {
                refs.shapes.insert(shape->shape_reference);
            } else if (const auto* image = std::get_if<fmt::Ap2ImageTag>(&tag.payload)) {
                refs.images.insert(image->name);
            } else if (std::holds_alternative<fmt::Ap2RemoveObjectTag>(tag.payload)) {
                out.push_back(reg.intern("place:remove"));
            } else if (const auto* camera = std::get_if<fmt::Ap2PlaceCameraTag>(&tag.payload)) {
                out.push_back(reg.intern("place:camera"));
                if (camera->focal_length.has_value()) out.push_back(reg.intern("place:camera:focal"));
                if (camera->center.has_value()) out.push_back(reg.intern("place:camera:center"));
            }
        }
    };
    scan_block(scan_block, movie.root, 0);
    for (const auto& init : movie.initializers) {
        if (init.bytecode.has_value()) {
            out.push_back(reg.intern("script:init"));
            scan_program(scan_program, *init.bytecode);
        }
    }
    if (has_do_action) out.push_back(reg.intern("script:do_action"));
    if (has_events) out.push_back(reg.intern("script:events"));
    if (!has_do_action && !has_events && movie.initializers.empty()) out.push_back(reg.intern("script:none"));

    if (max_nest == 0) out.push_back(reg.intern("nest:none"));
    for (int depth = 1; depth <= std::min(max_nest, 4); ++depth) {
        out.push_back(reg.intern("nest:d" + std::to_string(depth) + (depth == 4 && max_nest > 4 ? "+" : "")));
    }
    if (max_filter_stack >= 2u) out.push_back(reg.intern("place:filter:multi"));

    out.push_back(reg.intern("frames:" + std::string(frame_bucket(static_cast<long long>(movie.root.frames.size())))));
    out.push_back(reg.intern("hdr:version:" + std::to_string(movie.header.container_version)));
    if (movie.header.has_bg_color) out.push_back(reg.intern("hdr:bg_color"));
    if (!movie.exports.empty()) out.push_back(reg.intern("hdr:exports"));
    if (!movie.imports.empty()) out.push_back(reg.intern("hdr:imports"));
    const auto& rect = movie.header.rect_lrtb;
    const long long width = rect[1] > rect[0] ? rect[1] - rect[0] : 640;
    const long long height = rect[3] > rect[2] ? rect[3] - rect[2] : 480;
    out.push_back(reg.intern("size:" + std::string(size_bucket(std::max(width, height)))));
}

inline void collect_ir_features(const afp::render::DrawList& list, const FeatureRegistry& reg,
                                const PackageBindings& bindings, std::vector<FeatureId>& out) {
    using namespace afp::render;
    const auto& ir = reg.ir();
    const auto base = [&](IrFeature feature) { out.push_back(ir.base[static_cast<std::size_t>(feature)]); };
    unsigned masks = 0, active_masks = 0, max_masks = 0, filters = 0;
    bool rect_active = false;
    std::uint32_t draws = 0;
    for (const auto& command : list.commands()) {
        if (const auto* layer = std::get_if<PushBlendLayerCmd>(&command)) {
            out.push_back(ir.layer[blend_index(layer->blend)]);
            if (layer->isolated) base(IrFeature::LayerIsolated);
            if (layer->raw_blend_id != 0u) out.push_back(ir.raw_blend[layer->raw_blend_id]);
        } else if (const auto* mask = std::get_if<PushMaskCmd>(&command)) {
            ++masks;
            max_masks = std::max(max_masks, masks);
            base(mask->clip_depth != 0u ? IrFeature::MaskStencil : IrFeature::MaskVector);
            if (mask->alpha_mask) base(IrFeature::MaskAlpha);
        } else if (std::holds_alternative<ActivateMaskCmd>(command)) {
            ++active_masks;
        } else if (std::holds_alternative<DeactivateMaskCmd>(command)) {
            if (active_masks > 0u) --active_masks;
        } else if (std::holds_alternative<PopMaskCmd>(command)) {
            if (masks > 0u) --masks;
        } else if (const auto* push = std::get_if<PushFilterCmd>(&command)) {
            ++filters;
            out.push_back(ir.filter[filter_index(push->filter.kind)]);
            if (push->filter.color_matrix_mode == afp::ColorMatrixMode::Rgba4x5) base(IrFeature::FilterRgba4x5);
        } else if (std::holds_alternative<PopFilterCmd>(command)) {
            if (filters > 0u) --filters;
        } else if (const auto* clip = std::get_if<SetRectClipCmd>(&command)) {
            rect_active = clip->local_rect.has_value();
            base(rect_active ? IrFeature::RectClip : IrFeature::RectClipClear);
        } else if (const auto* draw = std::get_if<DrawShapeCmd>(&command)) {
            ++draws;
            base(IrFeature::Draw);
            const auto shape = list.shape_reference(*draw);
            const auto texture = list.texture_name(*draw);
            const auto bound = shape.empty() ? bindings.geo_traits.end() : bindings.geo_traits.find(shape);
            if (!shape.empty()) {
                base(IrFeature::DrawGe2d);
                base(bound != bindings.geo_traits.end() ? IrFeature::Ge2dResolved : IrFeature::Ge2dUnresolved);
            }

            bool named_texture = false, resolved_texture = false;
            if (bound != bindings.geo_traits.end()) {
                if (bound->second.textured) {
                    named_texture = true;
                    if (bound->second.labels.empty()) {
                        resolved_texture = bindings.regions.count(texture) != 0u;
                    }
                    for (const auto& label : bound->second.labels) {
                        resolved_texture = resolved_texture || bindings.regions.count(label) != 0u;
                    }
                }
            } else if (!texture.empty()) {
                named_texture = true;
                resolved_texture = bindings.regions.count(texture) != 0u;
            }
            if (named_texture) {
                base(IrFeature::DrawTexture);
                base(resolved_texture ? IrFeature::TextureResolved : IrFeature::TextureUnresolved);
            }
            if (!resolved_texture) base(IrFeature::DrawSolid);
            if (draw->texture_id != 0u) base(IrFeature::TextureOverride);
            if (draw->text_span.length != 0u) base(IrFeature::Text);
            if (draw->dst_local.width <= 0.0f || draw->dst_local.height <= 0.0f) base(IrFeature::NativeSize);
            out.push_back(ir.blend[blend_index(draw->blend)]);
            if (draw->raw_blend_id != 0u) out.push_back(ir.raw_blend[draw->raw_blend_id]);
            if (draw->use_3d) base(IrFeature::ThreeD);
            const auto& add = draw->color.add;
            if (add.r != 0.0f || add.g != 0.0f || add.b != 0.0f || add.a != 0.0f) base(IrFeature::ColorAdd);
            const auto& mul = draw->color.mul;
            if (mul.r != 1.0f || mul.g != 1.0f || mul.b != 1.0f || mul.a != 1.0f) base(IrFeature::ColorMul);
            const auto& m = draw->transform;
            if (m.b != 0.0f || m.c != 0.0f) base(IrFeature::Rotate);
            if (m.a != 1.0f || m.d != 1.0f) base(IrFeature::Scale);
            if (draw->ge2d_uv_remap == afp::Ge2dUvRemapBehavior::RegionPercent) base(IrFeature::UvRemap);
            if (rect_active) base(IrFeature::DrawRectClipped);
            if (active_masks > 0u) base(IrFeature::DrawMasked);
            if (filters > 0u) base(IrFeature::DrawFiltered);
        } else if (const auto* vector = std::get_if<DrawVectorMaskCmd>(&command)) {
            if (vector->colored) base(IrFeature::VmaskColored);
            else {
                base(IrFeature::VmaskPlain);
                if (vector->indices.empty()) base(IrFeature::VmaskEmpty);
            }
            if (vector->use_3d) base(IrFeature::Vmask3d);
        }
    }
    if (max_masks >= 2u) base(IrFeature::MaskNest2);
    if (max_masks >= 3u) base(IrFeature::MaskNest3);
    if (list.empty()) base(IrFeature::FrameEmpty);
    if (draws == 1u) base(IrFeature::Draws1);
    else if (draws >= 2u && draws <= 8u) base(IrFeature::Draws2_8);
    else if (draws > 8u && draws <= 32u) base(IrFeature::Draws9_32);
    else if (draws > 32u && draws <= 128u) base(IrFeature::Draws33_128);
    else if (draws > 128u) base(IrFeature::Draws129);
    sort_unique(out);
}

struct TickFeatures {
    std::uint32_t tick = 0;
    std::uint32_t commands = 0;
    std::vector<FeatureId> features;
};

struct ClipFeatures {
    std::string file;
    std::string clip;
    std::uint32_t clip_index = 0;
    std::uint32_t width = 0, height = 0;
    std::int64_t frames = 0;
    bool truncated = false;
    std::uint64_t ticks_stepped = 0;
    std::vector<FeatureId> features;
    std::vector<FeatureId> runtime;
    std::vector<TickFeatures> ticks;
};

[[nodiscard]] inline std::vector<std::uint32_t> sample_ticks(std::int64_t frames, std::uint64_t last,
                                                             unsigned sample_count) {
    std::vector<std::uint32_t> ticks;
    const auto add = [&](std::uint64_t t) {
        if (t <= last) ticks.push_back(static_cast<std::uint32_t>(t));
    };
    const std::uint64_t heads[]{0u, 1u, 2u, 3u};
    for (const std::uint64_t head : heads) add(head);
    const std::uint64_t count = std::max<std::uint64_t>(sample_count, 2u);
    for (std::uint64_t i = 0; i < count; ++i) add(i * last / (count - 1u));
    const std::int64_t tails[]{frames - 2, frames - 1, frames, frames + 1, frames + 2};
    for (const std::int64_t tail : tails) {
        if (tail >= 0) add(static_cast<std::uint64_t>(tail));
    }
    sort_unique(ticks);
    return ticks;
}

inline void sample_clip_runtime(afp::stage::Stage& stage, const FingerprintOptions& opts, const FeatureRegistry& reg,
                                const PackageBindings& bindings, ClipFeatures& out, FingerprintScanStats& stats) {
    const std::int64_t frames = stage.frame_count(stage.root());
    const std::uint64_t horizon = static_cast<std::uint64_t>(std::max<std::int64_t>(frames, 0)) + 2u;
    out.frames = frames;
    out.truncated = horizon > opts.tick_cap;
    const auto ticks = sample_ticks(frames, std::min(horizon, opts.tick_cap), opts.sample_ticks);
    afp::render::DrawList list;
    std::size_t next = 0;
    const auto record = [&](std::uint32_t tick) {
        stage.emit_draw_list(list);
        TickFeatures tick_features;
        tick_features.tick = tick;
        tick_features.commands = static_cast<std::uint32_t>(list.size());
        collect_ir_features(list, reg, bindings, tick_features.features);
        sorted_union(out.runtime, tick_features.features);
        out.ticks.push_back(std::move(tick_features));
        ++stats.ticks_sampled;
    };
    if (!ticks.empty() && ticks.front() == 0u) {
        record(0u);
        next = 1u;
    }
    std::uint64_t t = 0;
    while (next < ticks.size()) {

        if (stage.step_ticks(1).ticks_advanced == 0u) break;
        ++t;
        ++stats.ticks_stepped;
        if (ticks[next] == t) {
            record(static_cast<std::uint32_t>(t));
            ++next;
        }
    }
    out.ticks_stepped = t;
}

[[nodiscard]] inline std::string pman_name(const std::optional<afp::format::PmanTable>& map, std::size_t index,
                                           std::string fallback) {
    if (map && index < map->ordered_names.size() && !map->ordered_names[index].empty()) return map->ordered_names[index];
    return fallback;
}

[[nodiscard]] inline const char* clip_count_bucket(std::size_t n) {
    if (n <= 1u) return "1";
    if (n <= 4u) return "2-4";
    if (n <= 16u) return "5-16";
    if (n <= 64u) return "17-64";
    return "65+";
}

inline void finalize_clip_names(std::vector<PendingClip>& clips, const std::string& file_stem) {
    for (auto& clip : clips) {
        if (clip.name.empty()) clip.name = clip.movie->movie().header.exported_name;
        if (clip.name.empty()) clip.name = "root";
    }
    if (clips.size() == 1u && clips.front().name == "root" && !file_stem.empty()) clips.front().name = file_stem;
}

inline bool scan_ifs_package(const std::string& label, afp::format::ByteSpan data, const afp::Dialect& dialect,
                             FeatureRegistry& reg, PackageBindings& bindings, std::vector<PendingClip>& clips,
                             std::vector<FeatureId>& package, FingerprintScanStats& stats, std::string& reject) {
    namespace fmt = afp::format;
    auto ifs_res = fmt::parse_ifs(data);
    if (!ifs_res.ok()) {
        reject = "ifs_parse_failed: " + ifs_res.error.message;
        return false;
    }
    const auto& arc = *ifs_res.value;
    bool ok = true;
    const auto reject_once = [&](std::string reason) {
        if (ok) reject = std::move(reason);
        ok = false;
    };

    AuditOptions audit_opts;
    if (arc.texture_list.has_value()) {
        package.push_back(reg.intern("pkg:textures"));
        if (arc.texture_list->compress_avslz) package.push_back(reg.intern("pkg:tex_avslz"));
        for (const auto& canvas : arc.texture_list->canvases) {
            AuditReport scratch;
            std::set<std::string> consumed;
            audit_ifs_canvas(data, arc, canvas, dialect, label, audit_opts, scratch, consumed);
            if (scratch.tex_decode_failed != 0u) {
                std::string detail = canvas.path.empty() ? "<images>" : canvas.path;
                for (const auto& entry : scratch.clusters) {
                    if (entry.second.samples.empty()) continue;
                    detail += ": " + entry.second.samples.front().signature + " " + entry.second.samples.front().detail;
                    break;
                }
                reject_once("texture_decode_failed: " + detail);
            }
            TexTraits traits;
            traits.format = canvas.format;
            traits.nearest = canvas.filter.starts_with("nearest");
            traits.repeat = canvas.wrap_s == "repeat" || canvas.wrap_t == "repeat";
            traits.whole = !canvas.path.empty() && arc.find_entry(canvas.path) != nullptr;
            traits.multi_image = canvas.images.size() > 1u;
            traits.avslz = arc.texture_list->compress_avslz;
            auto [width, height] = canvas.size;
            for (const auto& image : canvas.images) {
                traits.uvrect = traits.uvrect || image.has_uvrect;
                traits.imgrect = traits.imgrect || image.has_imgrect;
                const auto& rect = image.has_imgrect ? image.imgrect_2x : image.uvrect_2x;
                width = std::max(width, rect[1] / 2 + rect[1] % 2);
                height = std::max(height, rect[3] / 2 + rect[3] % 2);
                bindings.image_traits[image.name] = bindings.textures.size();
                bindings.regions.insert(image.name);
            }
            traits.width = width;
            traits.height = height;
            bindings.textures.push_back(std::move(traits));
        }
    } else {
        package.push_back(reg.intern("pkg:notex"));
    }

    bool has_geo = false, has_bsi = false;
    bool has_super = !arc.super_archives.empty();

    for (const auto& entry : arc.entries) {
        if (entry.super_ref.has_value()) {
            has_super = true;
            continue;
        }
        if (entry.path.ends_with(".xml") || entry.path.ends_with("/magic")) continue;
        const std::string path = "/" + entry.path;
        const auto geo = path.find("/geo/");
        const auto afp = path.find("/afp/");
        if (geo != std::string::npos) {
            has_geo = true;
            auto bytes = fmt::extract_ifs_entry(data, entry, true);
            if (!bytes.ok()) {
                reject_once("geo_extract_failed: " + entry.path + ": " + bytes.error.message);
                continue;
            }
            auto shape = fmt::parse_ge2d(*bytes.value, false);
            if (!shape.ok()) {
                reject_once("geo_parse_failed: " + entry.path + ": " + shape.error.message);
                continue;
            }
            const std::string name = path.substr(geo + 5u);
            bindings.geo_traits[name] = geo_traits(*shape.value);
        } else if (afp != std::string::npos && !path.substr(afp + 5u).starts_with("bsi/")) {
            auto bytes = fmt::extract_ifs_entry(data, entry, true);
            if (!bytes.ok()) {
                ++stats.clips_parse_failed;
                reject_once("ap2_extract_failed: " + entry.path + ": " + bytes.error.message);
                continue;
            }
            const std::string name = path.substr(afp + 5u);
            std::vector<std::byte> bsi;
            if (const auto* bsi_entry = arc.find_entry(path.substr(1u, afp + 4u) + "bsi/" + name)) {
                auto extracted = fmt::extract_ifs_entry(data, *bsi_entry, true);
                if (extracted.ok()) {
                    bsi = std::move(*extracted.value);
                    has_bsi = true;
                } else {
                    reject_once("bsi_extract_failed: " + entry.path + ": " + extracted.error.message);
                }
            }
            auto movie = afp::stage::LoadedMovie::parse(*bytes.value, bsi, dialect);
            if (!movie.ok()) {
                ++stats.clips_parse_failed;
                reject_once("ap2_parse_failed: " + entry.path + ": " + movie.error.message);
                continue;
            }
            clips.push_back(PendingClip{name, std::move(*movie.value), !bsi.empty()});
        }
    }

    package.push_back(reg.intern(has_geo ? "pkg:geo" : "pkg:nogeo"));
    if (has_bsi) package.push_back(reg.intern("pkg:bsi"));
    if (has_super) package.push_back(reg.intern("pkg:super"));
    package.push_back(reg.intern("pkg:ifs_version:" + std::to_string(arc.header.version)));
    if (clips.empty()) reject_once("no_ap2_clips");
    package.push_back(reg.intern("pkg:clips:" + std::string(clip_count_bucket(clips.size()))));
    return ok;
}

inline bool scan_txp2_package(afp::format::ByteSpan data, const afp::Dialect& dialect, FeatureRegistry& reg,
                              PackageBindings& bindings, std::vector<PendingClip>& clips, std::vector<FeatureId>& package,
                              FingerprintScanStats& stats, std::string& reject) {
    namespace fmt = afp::format;
    auto parsed = fmt::parse_txp2(data);
    if (!parsed.ok()) {
        reject = "txp2_parse_failed: " + parsed.error.message;
        return false;
    }
    const auto& arc = *parsed.value;
    bool ok = true;
    const auto reject_once = [&](std::string reason) {
        if (ok) reject = std::move(reason);
        ok = false;
    };
    const auto blob = [&](const fmt::Txp2BlobEntry& entry) -> fmt::ByteSpan {
        if (entry.data_offset > data.size() || entry.data_length > data.size() - entry.data_offset) return {};
        return data.subspan(entry.data_offset, entry.data_length);
    };
    package.push_back(reg.intern("pkg:txp2"));

    std::vector<TexTraits> atlases;
    for (std::size_t i = 0; i < arc.textures.size(); ++i) {
        auto raw = fmt::extract_txp2_texture(data, arc, i);
        if (!raw.ok()) {
            reject_once("texture_extract_failed: " + arc.textures[i].name + ": " + raw.error.message);
            break;
        }
        auto header = fmt::parse_tdxt(*raw.value, dialect.texture_format_dialect);
        if (!header.ok()) {
            reject_once("texture_parse_failed: " + arc.textures[i].name + ": " + header.error.message);
            break;
        }
        auto rgba = fmt::decode_tdxt_rgba8(*raw.value, *header.value, dialect.texture_format_dialect);
        if (!rgba.ok()) {
            reject_once("texture_decode_failed: " + arc.textures[i].name + ": " + rgba.error.message);
            break;
        }
        TexTraits traits;
        traits.format = header.value->format_info ? std::string(header.value->format_info->name) : "tdxt:0x" + hex16(header.value->format_id);
        traits.whole = true;
        traits.width = header.value->width;
        traits.height = header.value->height;
        const auto name = pman_name(arc.texture_map, i, arc.textures[i].name);
        if (!name.empty()) {
            bindings.image_traits[name] = bindings.textures.size();
            bindings.regions.insert(name);
        }
        atlases.push_back(traits);
        bindings.textures.push_back(std::move(traits));
    }
    package.push_back(atlases.empty() ? reg.intern("pkg:notex") : reg.intern("pkg:textures"));

    bool has_geo = false;
    for (std::size_t i = 0; i < arc.regions.size(); ++i) {
        const auto& region = arc.regions[i];
        if (region.texture_no >= atlases.size()) {
            reject_once("region_texture_out_of_range");
            continue;
        }
        const auto name = pman_name(arc.region_map, i, {});
        if (name.empty()) continue;
        TexTraits traits = atlases[region.texture_no];
        traits.whole = false;
        bindings.image_traits[name] = bindings.textures.size();
        bindings.regions.insert(name);
        bindings.textures.push_back(std::move(traits));
    }
    for (std::size_t i = 0; i < arc.ge2d_shapes.size(); ++i) {
        auto shape = fmt::parse_ge2d(blob(arc.ge2d_shapes[i]), arc.text_obfuscated);
        if (!shape.ok()) {
            reject_once("geo_parse_failed: " + arc.ge2d_shapes[i].name + ": " + shape.error.message);
            continue;
        }
        has_geo = true;
        const auto name = pman_name(arc.ge2d_map, i, arc.ge2d_shapes[i].name);
        if (name.empty()) continue;
        bindings.geo_traits[name] = geo_traits(*shape.value);
    }
    bool has_bsi = false;
    for (std::size_t i = 0; i < arc.ap2_clips.size(); ++i) {
        const auto bsi = i < arc.bsi_headers.size() ? blob(arc.bsi_headers[i]) : fmt::ByteSpan{};
        auto movie = afp::stage::LoadedMovie::parse(blob(arc.ap2_clips[i]), bsi, dialect);
        if (!movie.ok()) {
            ++stats.clips_parse_failed;
            reject_once("ap2_parse_failed: " + arc.ap2_clips[i].name + ": " + movie.error.message);
            continue;
        }
        has_bsi = has_bsi || !bsi.empty();
        clips.push_back(PendingClip{pman_name(arc.ap2_map, i, arc.ap2_clips[i].name), std::move(*movie.value), !bsi.empty()});
    }
    package.push_back(reg.intern(has_geo ? "pkg:geo" : "pkg:nogeo"));
    if (has_bsi) package.push_back(reg.intern("pkg:bsi"));
    if (clips.empty()) reject_once("no_ap2_clips");
    package.push_back(reg.intern("pkg:clips:" + std::string(clip_count_bucket(clips.size()))));
    return ok;
}

inline bool scan_ap2_stream(afp::format::ByteSpan data, const afp::Dialect& dialect, std::vector<PendingClip>& clips,
                            FingerprintScanStats& stats, std::string& reject) {
    auto movie = afp::stage::LoadedMovie::parse(data, {}, dialect);
    if (!movie.ok()) {
        ++stats.clips_parse_failed;
        reject = "ap2_parse_failed: " + movie.error.message;
        return false;
    }
    clips.push_back(PendingClip{{}, std::move(*movie.value), false});
    return true;
}

inline const char* vm_diag_kind_name(afp::vm::VmDiagnostic::Kind kind) noexcept {
    using K = afp::vm::VmDiagnostic::Kind;
    switch (kind) {
        case K::UnknownOpcode: return "unknown_opcode";
        case K::UnimplementedOpcode: return "unimplemented_opcode";
        case K::StackUnderflow: return "stack_underflow";
        case K::UnknownBuiltin: return "unknown_builtin";
        case K::TypeError: return "type_error";
        case K::ResolveFailed: return "resolve_failed";
        case K::Guard: return "guard";
    }
    return "unknown";
}

inline void fingerprint_scan_buffer(const std::string& label, afp::format::ByteSpan data, const afp::Dialect& dialect,
                                    const FingerprintOptions& opts, FeatureRegistry& reg,
                                    std::vector<ClipFeatures>& clips, FingerprintScanStats& stats) {
    namespace fmt = afp::format;
    ++stats.files_scanned;
    PackageBindings bindings;
    std::vector<FeatureId> package;
    std::vector<PendingClip> pending;
    std::string reject;
    bool ok = false;
    switch (fmt::probe_container(data).kind) {
        case fmt::ContainerKind::IfsArchive:
            package.push_back(reg.intern("pkg:ifs"));
            ok = scan_ifs_package(label, data, dialect, reg, bindings, pending, package, stats, reject);
            break;
        case fmt::ContainerKind::Txp2Texture:
            ok = scan_txp2_package(data, dialect, reg, bindings, pending, package, stats, reject);
            break;
        case fmt::ContainerKind::Ap2Stream:
            package.push_back(reg.intern("pkg:ap2"));
            ok = scan_ap2_stream(data, dialect, pending, stats, reject);
            break;
        case fmt::ContainerKind::TdxtTexture:
        case fmt::ContainerKind::Ge2dGeometry:
        case fmt::ContainerKind::PmanTable:
        case fmt::ContainerKind::KbinXml:
            ++stats.files_skipped;
            return;
        case fmt::ContainerKind::Unknown:
        case fmt::ContainerKind::AfpPackage:
        case fmt::ContainerKind::BsiScript:
            ++stats.files_failed;
            stats.record_error(label + ": unknown or unsupported container format");
            return;
    }
    if (ok) {

        afp::stage::Stage initial(dialect, nullptr);
        if (pending.empty() || !initial.load(pending.front().movie)) {
            reject = "initial_clip_load_failed";
            ok = false;
        }
    }
    if (!ok) {
        ++stats.packages_rejected;
        ++stats.reject_reasons[reject.substr(0u, reject.find(':'))];

        if (reject != "no_ap2_clips") stats.record_error(label + ": " + reject);
        return;
    }
    ++stats.packages_ok;
    const std::string stem = std::filesystem::path(label).stem().generic_string();
    finalize_clip_names(pending, stem);
    std::set<std::string> names;
    for (std::size_t i = 0; i < pending.size(); ++i) {
        ++stats.clips_parsed;
        if (!names.insert(pending[i].name).second) {
            ++stats.clips_duplicate_name;
            continue;
        }
        afp::stage::Stage stage(dialect, nullptr);
        if (!stage.load(pending[i].movie)) {
            ++stats.clips_stage_failed;
            stats.record_error(label + ":" + pending[i].name + ": stage load failed");
            continue;
        }
        ClipFeatures clip;
        clip.file = label;
        clip.clip = pending[i].name;
        clip.clip_index = static_cast<std::uint32_t>(i);
        const auto& header = pending[i].movie->movie().header;
        const auto& rect = header.rect_lrtb;

        clip.width = rect[1] > rect[0] ? static_cast<std::uint32_t>(rect[1] - rect[0]) : 640u;
        clip.height = rect[3] > rect[2] ? static_cast<std::uint32_t>(rect[3] - rect[2]) : 480u;
        clip.features = package;
        MovieRefs refs;
        collect_movie_features(pending[i].movie->movie(), dialect, reg, clip.features, refs);
        for (const auto& shape : refs.shapes) {
            const auto it = bindings.geo_traits.find(shape);
            if (it == bindings.geo_traits.end()) continue;
            add_geo_features(it->second, reg, clip.features);

            for (const auto& region : it->second.labels) {
                if (const auto tex = bindings.image_traits.find(region); tex != bindings.image_traits.end()) {
                    add_tex_features(bindings.textures[tex->second], reg, clip.features);
                }
            }
        }
        for (const auto& image : refs.images) {
            if (const auto it = bindings.image_traits.find(image); it != bindings.image_traits.end()) {
                add_tex_features(bindings.textures[it->second], reg, clip.features);
            }
        }
        sample_clip_runtime(stage, opts, reg, bindings, clip, stats);
        const auto& telemetry = stage.telemetry();
        const auto signal = [&](bool on, std::string_view name) {
            if (on) clip.features.push_back(reg.intern("run:" + std::string(name)));
        };
        signal(telemetry.unhandled_tag_count != 0u, "unhandled_tags");
        signal(telemetry.unhandled_flag_count != 0u, "unhandled_flags");
        signal(telemetry.empty_mask_contours != 0u, "empty_mask_contours");
        signal(telemetry.dropped_draw_items != 0u, "dropped_3d_items");
        std::set<std::string> diag_kinds;
        for (const auto& diagnostic : stage.vm_state().diagnostics) diag_kinds.insert(vm_diag_kind_name(diagnostic.kind));
        for (const auto& kind : diag_kinds) clip.features.push_back(reg.intern("run:vm_diag:" + kind));
        sort_unique(clip.features);
        ++stats.clips_candidates;
        clips.push_back(std::move(clip));
    }
}

struct CanaryFrame {
    std::uint32_t tick = 0;
    const char* role = "key";
    std::uint32_t commands = 0;
    std::vector<FeatureId> features;
};

struct Canary {
    std::size_t clip = 0;
    std::vector<CanaryFrame> frames;
    std::vector<FeatureId> cover;
    std::vector<FeatureId> fresh;
    std::vector<FeatureId> reinforced;
};

struct SetCoverResult {
    std::vector<Canary> canaries;
    std::vector<std::vector<FeatureId>> all;
    std::vector<std::size_t> clips_per_feature;
    std::vector<std::uint32_t> canaries_per_feature;
    std::size_t features_total = 0;
    std::size_t features_covered = 0;
    std::size_t features_secured = 0;
    std::size_t canaries_for_full_coverage = 0;
    std::vector<FeatureId> uncovered;
    std::vector<FeatureId> under_covered;
};

inline std::vector<CanaryFrame> choose_frames(const ClipFeatures& clip, const std::vector<std::uint32_t>& canaries_per_feature,
                                              std::size_t target, std::size_t budget, bool redundancy_phase) {
    const auto& ticks = clip.ticks;
    if (ticks.empty()) return {};
    std::vector<bool> picked(ticks.size(), false);
    const std::size_t last = ticks.size() - 1u;
    std::size_t tail = last;
    if (clip.frames > 0) {
        const auto terminal = static_cast<std::uint32_t>(clip.frames - 1);
        const auto it = std::lower_bound(ticks.begin(), ticks.end(), terminal,
                                         [](const TickFeatures& t, std::uint32_t tick) { return t.tick < tick; });

        if (it != ticks.end() && it->tick == terminal && it != ticks.begin()) {
            tail = static_cast<std::size_t>(it - ticks.begin());
        }
    }
    const auto terminal_tick = clip.frames > 0 ? static_cast<std::uint32_t>(clip.frames - 1) : 0u;

    const auto role_of = [&](std::size_t i) {
        return i == 0u ? "first" : i == tail ? "last" : ticks[i].tick > terminal_tick ? "wrap" : "key";
    };
    if (ticks.size() > budget) {
        std::vector<FeatureId> remaining = clip.runtime;
        const auto pick = [&](std::size_t i) {
            picked[i] = true;
            std::vector<FeatureId> rest;
            std::set_difference(remaining.begin(), remaining.end(), ticks[i].features.begin(), ticks[i].features.end(),
                                std::back_inserter(rest));
            remaining = std::move(rest);
        };
        pick(0u);
        std::size_t count = picked[tail] ? 1u : 2u;
        while (count < budget && !remaining.empty()) {
            std::size_t best = ticks.size(), best_gain = 0, best_fresh = 0;
            for (std::size_t i = 1u; i <= last; ++i) {
                if (picked[i] || i == tail) continue;
                const std::size_t gain = sorted_overlap(ticks[i].features, remaining);
                if (gain == 0u) continue;
                std::size_t fresh = 0;
                for (const FeatureId id : ticks[i].features) {
                    const std::uint32_t shown_by = canaries_per_feature[id];
                    fresh += shown_by == 0u ? 2u : (redundancy_phase && shown_by < target) ? 1u : 0u;
                }
                if (best == ticks.size() || gain > best_gain || (gain == best_gain && fresh > best_fresh)) {
                    best = i;
                    best_gain = gain;
                    best_fresh = fresh;
                }
            }
            if (best == ticks.size()) break;
            pick(best);
            ++count;
        }
        pick(tail);
    } else {
        std::fill(picked.begin(), picked.end(), true);
    }
    std::vector<CanaryFrame> frames;
    for (std::size_t i = 0; i < ticks.size(); ++i) {
        if (!picked[i]) continue;
        CanaryFrame frame;
        frame.tick = ticks[i].tick;
        frame.role = role_of(i);
        frame.commands = ticks[i].commands;
        frame.features = ticks[i].features;
        frames.push_back(std::move(frame));
    }
    return frames;
}

inline SetCoverResult greedy_set_cover(const std::vector<ClipFeatures>& clips, const FeatureRegistry& reg,
                                       const FingerprintOptions& opts) {
    const std::size_t feature_count = reg.names().size();
    const std::size_t none = clips.size();
    SetCoverResult result;
    result.all.resize(clips.size());
    result.clips_per_feature.assign(feature_count, 0);
    result.canaries_per_feature.assign(feature_count, 0);
    std::vector<bool> present(feature_count, false);
    std::size_t still_uncovered = 0;
    for (std::size_t c = 0; c < clips.size(); ++c) {
        result.all[c] = clips[c].features;
        sorted_union(result.all[c], clips[c].runtime);
        for (const FeatureId id : result.all[c]) {
            present[id] = true;
            ++result.clips_per_feature[id];
        }
    }
    for (const bool seen : present) still_uncovered += seen ? 1u : 0u;
    const std::size_t budget = std::max<std::size_t>(opts.max_canaries, 1u);
    const std::size_t target = std::max<std::size_t>(opts.min_coverage, 1u);
    const std::size_t frame_budget = std::max<std::size_t>(opts.max_frames, 2u);
    const auto narrower = [&](std::size_t a, std::size_t b) {

        return result.all[a].size() < result.all[b].size() ||
               (result.all[a].size() == result.all[b].size() && clips[a].ticks_stepped < clips[b].ticks_stepped);
    };
    std::vector<bool> chosen(clips.size(), false);
    bool full_coverage_reached = still_uncovered == 0u;
    while (result.canaries.size() < budget) {
        std::size_t best = none, best_new = 0, best_under = 0;
        for (std::size_t c = 0; c < clips.size(); ++c) {
            if (chosen[c]) continue;
            std::size_t fresh = 0, under = 0;
            for (const FeatureId id : result.all[c]) {
                const std::uint32_t shown_by = result.canaries_per_feature[id];
                fresh += shown_by == 0u ? 1u : 0u;
                under += shown_by < target ? 1u : 0u;
            }
            if (under == 0u) continue;
            bool better;
            if (best == none) better = true;
            else if (fresh != best_new) better = fresh > best_new;
            else if (fresh > 0u) better = narrower(c, best);
            else better = under != best_under ? under > best_under : narrower(c, best);
            if (better) {
                best = c;
                best_new = fresh;
                best_under = under;
            }
        }
        if (best == none) break;
        chosen[best] = true;
        Canary canary;
        canary.clip = best;
        canary.frames = choose_frames(clips[best], result.canaries_per_feature, target, frame_budget,
                                      still_uncovered == 0u);
        canary.cover = clips[best].features;
        for (const auto& frame : canary.frames) sorted_union(canary.cover, frame.features);
        for (const FeatureId id : canary.cover) {
            if (!present[id]) continue;
            if (result.canaries_per_feature[id] < target) canary.reinforced.push_back(id);
            if (result.canaries_per_feature[id] == 0u) {
                canary.fresh.push_back(id);
                --still_uncovered;
            }
            ++result.canaries_per_feature[id];
        }
        result.canaries.push_back(std::move(canary));
        if (!full_coverage_reached && still_uncovered == 0u) {
            full_coverage_reached = true;
            result.canaries_for_full_coverage = result.canaries.size();
        }
    }
    for (FeatureId id = 0; id < feature_count; ++id) {
        if (!present[id]) continue;
        ++result.features_total;
        const std::uint32_t shown_by = result.canaries_per_feature[id];
        if (shown_by == 0u) result.uncovered.push_back(id);
        else {
            ++result.features_covered;
            if (shown_by >= target) ++result.features_secured;
            else result.under_covered.push_back(id);
        }
    }
    return result;
}

[[nodiscard]] inline std::string canary_id(std::size_t index) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "c%02zu", index);
    return buffer;
}

struct FingerprintResult {
    FingerprintScanStats stats;
    std::vector<ClipFeatures> clips;
    SetCoverResult cover;
};

[[nodiscard]] inline afp_apps::json::Value build_manifest(const FingerprintResult& result, const FeatureRegistry& reg,
                                                          const std::string& target, const FingerprintOptions& opts) {
    using afp_apps::json::Value;
    const auto& names = reg.names();
    Value root = Value::object();
    root.set("format", Value::str("libafp-canary-manifest"))
        .set("schema_version", Value::of(std::int64_t{1}))
        .set("tool", Value::str("afp_inspect"))
        .set("libafp_version", Value::str(std::string(afp::kVersionString)))
        .set("mode", Value::str("fingerprint"))
        .set("target", Value::str(target));
    Value options = Value::object();

    options.set("max_files", Value::of(static_cast<std::uint64_t>(opts.max_files)))
        .set("max_canaries", Value::of(static_cast<std::uint64_t>(opts.max_canaries)))
        .set("min_coverage", Value::of(static_cast<std::uint64_t>(opts.min_coverage)))
        .set("max_frames", Value::of(static_cast<std::uint64_t>(opts.max_frames)))
        .set("sample_ticks", Value::of(static_cast<std::uint64_t>(opts.sample_ticks)))
        .set("tick_cap", Value::of(opts.tick_cap));
    root.set("options", std::move(options));

    const auto& s = result.stats;
    Value scan = Value::object();
    scan.set("files_scanned", Value::of(static_cast<std::uint64_t>(s.files_scanned)))
        .set("files_failed", Value::of(static_cast<std::uint64_t>(s.files_failed)))
        .set("files_skipped", Value::of(static_cast<std::uint64_t>(s.files_skipped)))
        .set("packages_ok", Value::of(static_cast<std::uint64_t>(s.packages_ok)))
        .set("packages_rejected", Value::of(static_cast<std::uint64_t>(s.packages_rejected)))
        .set("clips_parsed", Value::of(static_cast<std::uint64_t>(s.clips_parsed)))
        .set("clips_parse_failed", Value::of(static_cast<std::uint64_t>(s.clips_parse_failed)))
        .set("clips_stage_failed", Value::of(static_cast<std::uint64_t>(s.clips_stage_failed)))
        .set("clips_duplicate_name", Value::of(static_cast<std::uint64_t>(s.clips_duplicate_name)))
        .set("clips_candidates", Value::of(static_cast<std::uint64_t>(s.clips_candidates)))
        .set("ticks_stepped", Value::of(s.ticks_stepped))
        .set("ticks_sampled", Value::of(s.ticks_sampled));
    Value reasons = Value::object();
    for (const auto& reason : s.reject_reasons) reasons.set(reason.first, Value::of(reason.second));
    scan.set("reject_reasons", std::move(reasons));
    Value error_samples = Value::array();
    for (const auto& error : s.error_samples) error_samples.push(Value::str(error));
    scan.set("error_samples", std::move(error_samples));
    root.set("scan", std::move(scan));

    std::vector<std::vector<std::size_t>> canaries_of(names.size());
    for (std::size_t i = 0; i < result.cover.canaries.size(); ++i) {
        for (const FeatureId id : result.cover.canaries[i].cover) canaries_of[id].push_back(i);
    }
    const auto percent = [&](std::size_t part) {
        return result.cover.features_total == 0u ? std::int64_t{0}
            : static_cast<std::int64_t>(part * 10000u / result.cover.features_total);
    };
    const auto by_rarity = [&](FeatureId a, FeatureId b) {
        const std::size_t ca = result.cover.clips_per_feature[a], cb = result.cover.clips_per_feature[b];
        return ca != cb ? ca > cb : names[a] < names[b];
    };
    const auto feature_entries = [&](const std::vector<FeatureId>& ids) {
        std::vector<FeatureId> sorted = ids;
        std::sort(sorted.begin(), sorted.end(), by_rarity);
        Value list = Value::array();
        for (const FeatureId id : sorted) {
            Value entry = Value::object();
            entry.set("feature", Value::str(names[id]))
                .set("clips", Value::of(static_cast<std::uint64_t>(result.cover.clips_per_feature[id])))
                .set("canaries", Value::of(static_cast<std::uint64_t>(result.cover.canaries_per_feature[id])));
            list.push(std::move(entry));
        }
        return list;
    };
    Value coverage = Value::object();
    coverage.set("features_total", Value::of(static_cast<std::uint64_t>(result.cover.features_total)))
        .set("features_covered", Value::of(static_cast<std::uint64_t>(result.cover.features_covered)))
        .set("coverage_percent_x100", Value::of(percent(result.cover.features_covered)))
        .set("min_coverage", Value::of(static_cast<std::uint64_t>(std::max<std::size_t>(opts.min_coverage, 1u))))
        .set("features_at_min_coverage", Value::of(static_cast<std::uint64_t>(result.cover.features_secured)))
        .set("min_coverage_percent_x100", Value::of(percent(result.cover.features_secured)))
        .set("canaries_for_full_coverage", Value::of(static_cast<std::uint64_t>(result.cover.canaries_for_full_coverage)))
        .set("uncovered", feature_entries(result.cover.uncovered))
        .set("under_covered", feature_entries(result.cover.under_covered));
    root.set("coverage", std::move(coverage));

    Value features = Value::object();
    std::vector<FeatureId> by_name(names.size());
    for (FeatureId id = 0; id < names.size(); ++id) by_name[id] = id;
    std::sort(by_name.begin(), by_name.end(), [&](FeatureId a, FeatureId b) { return names[a] < names[b]; });
    for (const FeatureId id : by_name) {
        if (result.cover.clips_per_feature[id] == 0u) continue;
        Value entry = Value::object();
        entry.set("clips", Value::of(static_cast<std::uint64_t>(result.cover.clips_per_feature[id])));
        Value owners = Value::array();
        for (const std::size_t i : canaries_of[id]) owners.push(Value::str(canary_id(i)));
        entry.set("canaries", std::move(owners));
        features.set(names[id], std::move(entry));
    }
    root.set("features", std::move(features));

    const std::filesystem::path target_dir(target);

    const auto name_list = [&](const std::vector<FeatureId>& ids) {
        std::vector<std::string_view> sorted;
        sorted.reserve(ids.size());
        for (const FeatureId id : ids) sorted.push_back(names[id]);
        std::sort(sorted.begin(), sorted.end());
        Value list = Value::array();
        for (const std::string_view name : sorted) list.push(Value::str(std::string(name)));
        return list;
    };
    Value canaries = Value::array();
    for (std::size_t i = 0; i < result.cover.canaries.size(); ++i) {
        const auto& selection = result.cover.canaries[i];
        const auto& clip = result.clips[selection.clip];
        std::error_code ec;
        const auto relative = std::filesystem::relative(std::filesystem::path(clip.file), target_dir, ec);
        Value entry = Value::object();
        entry.set("id", Value::str(canary_id(i)))
            .set("file", Value::str(clip.file))
            .set("file_rel", Value::str(ec ? clip.file : relative.generic_string()))
            .set("clip", Value::str(clip.clip))
            .set("clip_index", Value::of(clip.clip_index))
            .set("frames_total", Value::of(clip.frames))
            .set("width", Value::of(clip.width))
            .set("height", Value::of(clip.height))
            .set("ticks_stepped", Value::of(clip.ticks_stepped))
            .set("truncated", Value::of(clip.truncated))
            .set("feature_count", Value::of(static_cast<std::uint64_t>(selection.cover.size())));
        entry.set("features", name_list(selection.cover));
        entry.set("new_coverage", name_list(selection.fresh));
        entry.set("reinforced_coverage", name_list(selection.reinforced));
        Value frames = Value::array();
        for (const auto& frame : selection.frames) {
            Value tick = Value::object();
            tick.set("tick", Value::of(frame.tick))
                .set("role", Value::str(frame.role))
                .set("commands", Value::of(frame.commands))
                .set("runtime_features", name_list(frame.features));
            frames.push(std::move(tick));
        }
        entry.set("frames", std::move(frames));
        canaries.push(std::move(entry));
    }
    root.set("canaries", std::move(canaries));
    return root;
}

inline void print_fingerprint_text(std::ostream& os, const FingerprintResult& result, const FeatureRegistry& reg,
                                   const std::string& target, const FingerprintOptions& opts, double elapsed_seconds) {
    const auto& s = result.stats;
    const auto& names = reg.names();
    os << "afp_inspect fingerprint (" << afp::kVersionString << ") target: " << target << "\n";
    os << "  elapsed=" << elapsed_seconds << "s jobs=" << opts.jobs << "\n";
    os << "  files: scanned=" << s.files_scanned << " failed=" << s.files_failed << " skipped=" << s.files_skipped
       << " packages_ok=" << s.packages_ok << " rejected=" << s.packages_rejected << "\n";
    os << "  clips: parsed=" << s.clips_parsed << " parse_failed=" << s.clips_parse_failed
       << " stage_failed=" << s.clips_stage_failed << " duplicate_name=" << s.clips_duplicate_name
       << " candidates=" << s.clips_candidates << "\n";
    os << "  ticks: stepped=" << s.ticks_stepped << " sampled=" << s.ticks_sampled << "\n";
    std::size_t frames = 0;
    for (const auto& canary : result.cover.canaries) frames += canary.frames.size();
    const auto& cover = result.cover;
    os << "  features: total=" << cover.features_total << " covered=" << cover.features_covered
       << " uncovered=" << cover.uncovered.size() << " | canaries=" << cover.canaries.size()
       << " frames=" << frames << "\n";
    os << "  coverage: single=" << cover.features_covered << "/" << cover.features_total
       << " (full after " << cover.canaries_for_full_coverage << " canaries) x" << std::max<std::size_t>(opts.min_coverage, 1u)
       << "=" << cover.features_secured << "/" << cover.features_total << " (under-covered=" << cover.under_covered.size() << ")\n";
    for (const auto& reason : s.reject_reasons) {
        os << "  rejected: " << reason.first << " x" << reason.second << "\n";
    }
    std::size_t shown = 0;
    for (const auto& error : s.error_samples) {
        if (shown++ >= 8u) break;
        os << "    - " << error << "\n";
    }
    const auto by_rarity = [&](FeatureId a, FeatureId b) {
        const std::size_t ca = cover.clips_per_feature[a], cb = cover.clips_per_feature[b];
        return ca != cb ? ca > cb : names[a] < names[b];
    };
    for (std::size_t i = 0; i < cover.canaries.size(); ++i) {
        const auto& canary = cover.canaries[i];
        const auto& clip = result.clips[canary.clip];
        std::string ticks;
        for (const auto& frame : canary.frames) ticks += std::to_string(frame.tick) + ",";
        if (!ticks.empty()) ticks.pop_back();
        os << "  " << canary_id(i) << " " << clip.file << " :: " << clip.clip << " [" << clip.width << "x" << clip.height
           << " frames=" << clip.frames << "] +" << canary.fresh.size() << " new / " << canary.reinforced.size()
           << " reinforced / " << canary.cover.size() << " features @[" << ticks << "]\n";
    }
    const auto list_features = [&](const char* title, const std::vector<FeatureId>& ids) {
        if (ids.empty()) return;
        std::vector<FeatureId> ordered = ids;
        std::sort(ordered.begin(), ordered.end(), by_rarity);
        os << "  " << title << " (clips having it / canaries showing it):\n";
        for (std::size_t i = 0; i < ordered.size() && i < opts.top_uncovered; ++i) {
            os << "    " << names[ordered[i]] << " (clips=" << cover.clips_per_feature[ordered[i]]
               << " canaries=" << cover.canaries_per_feature[ordered[i]] << ")\n";
        }
        if (ordered.size() > opts.top_uncovered) os << "    ... " << (ordered.size() - opts.top_uncovered) << " more\n";
    };
    list_features("uncovered features", cover.uncovered);
    list_features("under-covered features", cover.under_covered);
}

}
