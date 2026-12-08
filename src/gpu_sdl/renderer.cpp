#include "libafp/gpu_sdl/renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <tuple>
#include <unordered_map>

namespace afp::gpu_sdl {
namespace {

#ifdef LIBAFP_SHADER_DXIL
#include "vs_main_dxil.inc"
#include "ps_main_dxil.inc"
#endif
#ifdef LIBAFP_SHADER_SPIRV
#include "vs_main_spirv.inc"
#include "ps_main_spirv.inc"
#endif
#ifdef LIBAFP_SHADER_MSL
#include "vs_main_msl.inc"
#include "ps_main_msl.inc"
#endif

struct ShaderPair {
    SDL_GPUShaderFormat format;
    std::span<const unsigned char> vertex;
    std::span<const unsigned char> fragment;
    const char* vertex_entry = "vs_main";
    const char* fragment_entry = "ps_main";
};

constexpr ShaderPair shaders[]{
#ifdef LIBAFP_SHADER_DXIL
    {SDL_GPU_SHADERFORMAT_DXIL, vs_main_dxil, ps_main_dxil},
#endif
#ifdef LIBAFP_SHADER_SPIRV
    {SDL_GPU_SHADERFORMAT_SPIRV, vs_main_spirv, ps_main_spirv},
#endif
#ifdef LIBAFP_SHADER_MSL
    {SDL_GPU_SHADERFORMAT_MSL, vs_main_msl, ps_main_msl, "main0", "main0"},
#endif
};

using render::BlendMode;
enum class Stencil { Test, Increment, Decrement };

Error gpu_error(std::string operation) {
    return {ErrorCode::NotImplemented, operation + ": " + SDL_GetError()};
}

template <auto Release, typename T>
auto own(SDL_GPUDevice* device, T* resource) {
    const auto deleter = [device](T* p) { Release(device, p); };
    return std::unique_ptr<T, decltype(deleter)>{resource, deleter};
}

struct Vertex {
    std::array<float, 4> position;
    Vec2 uv;
    Color4 color;
};

struct Effects {
    Color4 add{0, 0, 0, 0};
    std::array<float, 4> hsv{360, 1, 1, 0};
    std::array<std::array<float, 4>, 4> matrix{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    std::array<float, 4> matrix_bias{};
    std::array<float, 4> adjustment{0, 1, 0, 0};
    std::array<std::uint32_t, 256> lut{};
};
static_assert(sizeof(Effects) == (256 + 32) * sizeof(float));

bool lut_tables(const render::FilterSpec& filter, std::array<std::span<const std::uint8_t>, 4>& tables) {
    const std::span<const std::uint8_t> data(filter.lut_data);
    tables = {};
    if (filter.lut_mode == 0) return data.empty();
    if (filter.lut_mode == 1) {
        if (data.empty()) return false;
        tables = {data, data, data, {}};
    } else if (filter.lut_mode == 2) {
        const auto flags = static_cast<unsigned>(filter.lut_channel_flags);
        if ((flags & 0x3Eu) == 0) return data.empty();
        const bool shared = (flags & 2u) != 0;
        if (shared && data.size() < 256) return false;
        std::size_t offset = shared ? 256u : 0u;
        if (shared) tables = {data.first(256), data.first(256), data.first(256), {}};
        for (std::size_t ch = 0; ch < tables.size(); ++ch) {
            if ((flags & (4u << ch)) == 0) continue;
            if (offset + 256 > data.size()) return false;
            tables[ch] = data.subspan(offset, 256);
            offset += 256;
        }
    } else {
        return false;
    }
    return true;
}

void apply_lut(Effects& effects, const render::FilterSpec& filter) {
    std::array<std::span<const std::uint8_t>, 4> tables{};
    if (!lut_tables(filter, tables) ||
        std::ranges::all_of(tables, [](const auto& table) { return table.empty(); })) return;
    for (std::size_t i = 0; i < effects.lut.size(); ++i) {
        const auto input = effects.adjustment[3] != 0 ? effects.lut[i] : static_cast<std::uint32_t>(i) * 0x01010101u;
        std::uint32_t output = 0;
        for (std::size_t ch = 0; ch < tables.size(); ++ch) {
            const auto index = (input >> (ch * 8)) & 255u;
            const auto table = tables[ch];
            const auto mapped = table.empty() ? index : table[std::min<std::size_t>(index, table.size() - 1)];
            output |= mapped << (ch * 8);
        }
        effects.lut[i] = output;
    }
    effects.adjustment[3] = 1;
}

Effects effects_for(Color4 add, BlendMode blend, const std::vector<const render::FilterSpec*>& filters) {
    Effects out;
    out.add = add;
    if (blend == BlendMode::Multiply) out.adjustment[2] = 1;
    if (blend == BlendMode::Lighten || blend == BlendMode::Darken) out.adjustment[2] = 2;
    for (const auto* f : filters) {
        switch (f->kind) {
            case render::FilterKind::Hsv:
            case render::FilterKind::HsvMono:

                out.hsv = {360.0f - f->hsv_hue, 1.0f + f->hsv_saturation / 100.0f,
                           1.0f + f->hsv_value / 100.0f,
                           f->kind == render::FilterKind::HsvMono ? 1.0f : 0.0f};
                break;
            case render::FilterKind::ColorMatrix: {
                const auto previous = out.matrix;
                const auto previous_bias = out.matrix_bias;
                const bool rgba = f->color_matrix_mode == ColorMatrixMode::Rgba4x5;
                const std::size_t channels = rgba ? 4u : 3u;
                for (std::size_t row = 0; row < channels; ++row) {
                    out.matrix[row] = {};
                    out.matrix_bias[row] = rgba ? f->color_matrix[row * 5 + 4] : 0.0f;
                    for (std::size_t k = 0; k < channels; ++k) {
                        const auto coefficient = f->color_matrix[row * 5 + k];
                        out.matrix_bias[row] += coefficient * previous_bias[k];
                        for (std::size_t col = 0; col < 4; ++col) {
                            out.matrix[row][col] += coefficient * previous[k][col];
                        }
                    }
                }
                break;
            }
            case render::FilterKind::Custom2Param:
                out.adjustment[0] = out.adjustment[0] * f->blur_y + f->blur_x;
                out.adjustment[1] *= f->blur_y;
                break;
            case render::FilterKind::LookupTable: apply_lut(out, *f); break;
            default: break;
        }
    }
    return out;
}

SDL_GPUColorTargetBlendState blend_state(BlendMode mode, Stencil stencil) {
    SDL_GPUColorTargetBlendState s{};
    s.enable_color_write_mask = stencil != Stencil::Test;
    s.enable_blend = stencil == Stencil::Test;
    s.src_alpha_blendfactor = s.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    s.alpha_blend_op = SDL_GPU_BLENDOP_MAX;
    s.color_blend_op = SDL_GPU_BLENDOP_ADD;
    s.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    s.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    switch (mode) {
        case BlendMode::Multiply:
            s.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            s.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_COLOR;
            break;
        case BlendMode::Screen:
            s.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            s.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
            break;
        case BlendMode::Additive:
        case BlendMode::AdditiveExt79:
            s.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            break;
        case BlendMode::Lighten:
        case BlendMode::Darken:

            s.src_color_blendfactor = s.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            s.color_blend_op = mode == BlendMode::Lighten ? SDL_GPU_BLENDOP_MAX : SDL_GPU_BLENDOP_MIN;
            break;
        case BlendMode::Subtractive:
        case BlendMode::SubtractiveExt70:
            s.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            s.color_blend_op = SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
            break;
        case BlendMode::Overlay:
            s.src_color_blendfactor = SDL_GPU_BLENDFACTOR_DST_COLOR;
            s.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_COLOR;
            break;
        case BlendMode::ExclusionExt75:
            s.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR;
            s.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
            break;
        default: break;
    }
    return s;
}

constexpr bool blend_has_equation(BlendMode mode) noexcept {
    switch (mode) {
        case BlendMode::Multiply:
        case BlendMode::Screen:
        case BlendMode::Additive:
        case BlendMode::AdditiveExt79:
        case BlendMode::Lighten:
        case BlendMode::Darken:
        case BlendMode::Subtractive:
        case BlendMode::SubtractiveExt70:
        case BlendMode::Overlay:
        case BlendMode::ExclusionExt75:
            return true;
        default:
            return false;
    }
}

constexpr bool blend_is_normal(BlendMode mode) noexcept {
    return mode == BlendMode::Normal || mode == BlendMode::NormalSwf1 || mode == BlendMode::Layer;
}

constexpr bool filter_has_gpu_effect(render::FilterKind kind) noexcept {
    switch (kind) {
        case render::FilterKind::Hsv:
        case render::FilterKind::HsvMono:
        case render::FilterKind::ColorMatrix:
        case render::FilterKind::Custom2Param:
        case render::FilterKind::LookupTable:
            return true;
        default:
            return false;
    }
}

std::array<float, 4> clip_position(Vec2 p, const render::DrawShapeCmd& draw, Rect bounds) {
    float x, y, w = 1.0f;
    if (draw.use_3d) {
        const auto& m = draw.transform_3d.m;
        x = m[0] * p.x + m[4] * p.y + m[12];
        y = m[1] * p.x + m[5] * p.y + m[13];
        w = m[3] * p.x + m[7] * p.y + m[15];
    } else {
        const auto point = draw.transform.transform_point(p);
        x = point.x;
        y = point.y;
    }
    return {2 * (x - bounds.x * w) / bounds.width - w,
            w - 2 * (y - bounds.y * w) / bounds.height, 0.0f, w};
}

SDL_Rect scissor_for(const render::SetRectClipCmd& cmd, Rect bounds, int w, int h) {
    if (!cmd.local_rect) return {0, 0, w, h};
    const auto r = *cmd.local_rect;
    if (r.width < 0 || r.height < 0) return {};
    const auto& m = cmd.transform;
    const auto a = m.transform_point({r.x, r.y});
    const auto b = m.transform_point({r.x + r.width, r.y});
    const auto c = m.transform_point({r.x, r.y + r.height});
    const auto d = m.transform_point({r.x + r.width, r.y + r.height});
    const auto pixel = [](float p, float origin, float span, int limit, bool inclusive_end) {
        const auto center = (static_cast<double>(p) - origin) * limit / span - 0.5;
        const auto edge = inclusive_end ? std::floor(center) + 1 : std::ceil(center);
        return std::isfinite(edge) ? static_cast<int>(std::clamp(edge, 0.0, static_cast<double>(limit))) : 0;
    };
    const int l = pixel(std::min({a.x, b.x, c.x, d.x}), bounds.x, bounds.width, w, false);
    const int t = pixel(std::min({a.y, b.y, c.y, d.y}), bounds.y, bounds.height, h, false);
    const int right = pixel(std::max({a.x, b.x, c.x, d.x}), bounds.x, bounds.width, w, true);
    const int bottom = pixel(std::max({a.y, b.y, c.y, d.y}), bounds.y, bounds.height, h, true);
    return {l, t, right - l, bottom - t};
}

Color4 multiply(Color4 a, Color4 b) {
    return {a.r * b.r, a.g * b.g, a.b * b.b, a.a * b.a};
}

SDL_GPUTexture* make_texture(SDL_GPUDevice* device, SDL_GPUTextureFormat format,
                             SDL_GPUTextureUsageFlags usage, Uint32 width, Uint32 height) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    return SDL_CreateGPUTexture(device, &info);
}

bool valid_dimensions(Uint32 width, Uint32 height) {
    return width > 0 && height > 0 && std::uint64_t{width} * height <= std::numeric_limits<Uint32>::max() / 4;
}

}

struct SdlGpuRenderer::Impl {
    struct Texture {
        SDL_GPUTexture* handle;
        SDL_GPUSampler* sampler;
        Vec2 size;
    };
    struct Shape {
        format::Ge2dShape geometry;
        std::optional<Ge2dUvRemapBehavior> uv_remap;
    };
    struct Batch {
        Uint32 first;
        Uint32 count;
        std::uint64_t texture;
        BlendMode blend;
        Stencil stencil;
        Uint8 reference;
        SDL_Rect scissor;
        Effects effects;
    };
    struct Frame {
        std::vector<Vertex> vertices;
        std::vector<Batch> batches;
    };

    SDL_GPUDevice* device = nullptr;
    SDL_GPUShader* vertex_shader = nullptr;
    SDL_GPUShader* fragment_shader = nullptr;
    SDL_GPUTexture* depth = nullptr;
    SDL_GPUTextureFormat depth_format = SDL_GPU_TEXTUREFORMAT_INVALID;
    Uint32 depth_width = 0, depth_height = 0;
    std::map<std::tuple<SDL_GPUTextureFormat, BlendMode, Stencil>, SDL_GPUGraphicsPipeline*> pipelines;
    std::unordered_map<unsigned, SDL_GPUSampler*> samplers;
    std::unordered_map<std::uint64_t, Texture> textures;
    struct NameHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view name) const noexcept {
            return std::hash<std::string_view>{}(name);
        }
    };
    std::unordered_map<std::string, TextureRegion, NameHash, std::equal_to<>> regions;
    std::unordered_map<std::string, Shape, NameHash, std::equal_to<>> shapes;
    std::uint64_t next_id = 1;
    std::uint64_t white = 0;

    ~Impl() {
        if (!device) return;
        for (const auto& [id, texture] : textures) SDL_ReleaseGPUTexture(device, texture.handle);
        for (const auto& [mode, sampler] : samplers) SDL_ReleaseGPUSampler(device, sampler);
        for (const auto& [key, pipeline] : pipelines) SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
        if (vertex_shader) SDL_ReleaseGPUShader(device, vertex_shader);
        if (fragment_shader) SDL_ReleaseGPUShader(device, fragment_shader);
        if (depth) SDL_ReleaseGPUTexture(device, depth);
        SDL_DestroyGPUDevice(device);
    }

    SDL_GPUSampler* get_sampler(SamplerSettings settings) {
        const unsigned key = (settings.nearest ? 1u : 0u) | (settings.repeat_u ? 2u : 0u) |
                             (settings.repeat_v ? 4u : 0u);
        if (const auto it = samplers.find(key); it != samplers.end()) return it->second;
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter = info.mag_filter = settings.nearest ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
        info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        info.address_mode_u = settings.repeat_u ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.address_mode_v = settings.repeat_v ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        auto* result = SDL_CreateGPUSampler(device, &info);
        if (result) samplers.emplace(key, result);
        return result;
    }

    SDL_GPUGraphicsPipeline* pipeline(SDL_GPUTextureFormat format, BlendMode blend, Stencil stencil) {
        const auto key = std::tuple{format, blend, stencil};
        if (const auto it = pipelines.find(key); it != pipelines.end()) return it->second;
        const SDL_GPUColorTargetDescription color{format, blend_state(blend, stencil)};
        const SDL_GPUVertexBufferDescription buffer{0, sizeof(Vertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
        const SDL_GPUVertexAttribute attributes[]{
            {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Vertex, position)},
            {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, uv)},
            {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Vertex, color)},
        };
        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vertex_shader;
        info.fragment_shader = fragment_shader;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.vertex_input_state = {&buffer, 1, attributes, 3};
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.enable_depth_clip = true;
        info.target_info = {&color, 1, depth_format, true, 0, 0, 0};
        auto& state = info.depth_stencil_state;
        state.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
        state.enable_stencil_test = true;
        state.compare_mask = state.write_mask = 0xFF;
        auto op = SDL_GPU_STENCILOP_KEEP;
        if (stencil == Stencil::Increment) op = SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP;
        if (stencil == Stencil::Decrement) op = SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP;
        state.front_stencil_state = {SDL_GPU_STENCILOP_KEEP, op, SDL_GPU_STENCILOP_KEEP, SDL_GPU_COMPAREOP_EQUAL};
        state.back_stencil_state = state.front_stencil_state;
        auto* result = SDL_CreateGPUGraphicsPipeline(device, &info);
        if (result) pipelines.emplace(key, result);
        return result;
    }

    template <typename Append>
    void shape_vertices(const render::DrawList& list, const render::DrawShapeCmd& cmd, Append&& append,
                        RenderStats& stats) const {
        const auto lookup_region = [&](std::string_view name) -> const TextureRegion* {
            const auto it = regions.find(name);
            return it == regions.end() ? nullptr : &it->second;
        };
        const auto shape = shapes.find(list.shape_reference(cmd));
        const auto* fallback = lookup_region(list.texture_name(cmd));
        if (shape != shapes.end()) {
            const auto& [geo, uv_remap] = shape->second;
            for (const auto& prim : geo.primitives) {
                if (prim.kind != 4 || (prim.draw_flags & 1u) == 0) {
                    ++stats.dropped_unsupported_primitive;
                    continue;
                }
                if (!std::all_of(prim.indices.begin(), prim.indices.end(),
                                 [&](auto i) { return i < geo.vertices.size(); })) {
                    ++stats.dropped_bad_indices;
                    continue;
                }
                const bool textured = (prim.draw_flags & 2u) != 0;
                const auto* region = prim.region_label ? lookup_region(*prim.region_label) : fallback;
                const auto texture = textured ? (cmd.texture_id ? cmd.texture_id : region ? region->texture_id : 0) : white;
                if (texture == 0) {
                    ++stats.dropped_missing_texture;
                    continue;
                }
                const auto region_uv = cmd.texture_id ? cmd.src_uv : region ? region->uv : Rect{0, 0, 1, 1};
                append(cmd, texture, prim.indices, [&](std::uint16_t i) {
                    Vec2 uv = i < geo.uvs.size() ? geo.uvs[i] : Vec2{};
                    uv = format::remap_ge2d_uv(uv, region_uv, prim.draw_flags, uv_remap.value_or(cmd.ge2d_uv_remap));
                    auto color = cmd.color.mul;
                    if ((prim.draw_flags & 4u) != 0 && i < geo.colors.size()) color = multiply(color, geo.colors[i]);
                    if ((prim.draw_flags & 8u) != 0) color = multiply(color, prim.rgba);
                    return std::tuple{geo.vertices[i], uv, color};
                });
            }
            return;
        }
        Rect dst = cmd.dst_local;
        const auto id = cmd.texture_id ? cmd.texture_id : fallback ? fallback->texture_id : white;
        const auto info = textures.find(id);
        if (info == textures.end()) {
            ++stats.dropped_missing_texture;
            return;
        }
        const auto uv = cmd.texture_id ? cmd.src_uv : fallback ? fallback->uv : cmd.src_uv;
        const auto size = (!cmd.texture_id && fallback) ? fallback->size : info->second.size;
        if (dst.width <= 0 && id != white) dst.width = size.x;
        if (dst.height <= 0 && id != white) dst.height = size.y;
        if (dst.width <= 0 || dst.height <= 0) {
            ++stats.dropped_invalid_quad;
            return;
        }
        constexpr std::array<std::uint16_t, 6> quad{0, 1, 2, 0, 2, 3};
        constexpr Vec2 corners[]{{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        append(cmd, id, quad, [&](std::uint16_t i) {
            const auto p = corners[i];
            return std::tuple{Vec2{dst.x + p.x * dst.width, dst.y + p.y * dst.height},
                              Vec2{uv.x + p.x * uv.width, uv.y + p.y * uv.height}, cmd.color.mul};
        });
    }

    Result<Frame> make_frame(const render::DrawList& list, Rect bounds, int w, int h, RenderStats& stats) const {
        enum class MaskState { Writing, Active, Inactive };
        struct Mask {
            MaskState state = MaskState::Writing;
            std::vector<std::size_t> batches;
        };
        using Output = Result<Frame>;
        std::vector<Mask> masks;
        std::vector<BlendMode> blends;
        std::vector<const render::FilterSpec*> filters;
        Frame frame;
        Uint8 depth_ref = 0;
        SDL_Rect scissor{0, 0, w, h};
        bool overflow = false;
        const auto append = [&](const render::DrawShapeCmd& draw, std::uint64_t id, const auto& indices, auto vertex) {
            const auto count = indices.size() - indices.size() % 3;
            if (!count) {
                ++stats.dropped_no_triangles;
                return;
            }
            if (scissor.w <= 0 || scissor.h <= 0) {
                ++stats.dropped_empty_scissor;
                return;
            }
            if (!textures.contains(id)) {
                ++stats.dropped_missing_texture;
                return;
            }
            constexpr std::size_t vertex_limit = std::numeric_limits<Uint32>::max() / sizeof(Vertex);
            if (count > vertex_limit - frame.vertices.size()) {
                overflow = true;
                return;
            }
            const bool writing = !masks.empty() && masks.back().state == MaskState::Writing;
            auto blend = draw.blend;
            if (blend == BlendMode::Normal && !blends.empty()) blend = blends.back();
            if (writing) {
                masks.back().batches.push_back(frame.batches.size());
                blend = BlendMode::Normal;
            } else if (!blend_has_equation(blend) && !blend_is_normal(blend)) {

                ++stats.dropped_unsupported_blend;
            }
            frame.batches.push_back({static_cast<Uint32>(frame.vertices.size()), static_cast<Uint32>(count),
                                     id, blend, writing ? Stencil::Increment : Stencil::Test,
                                     depth_ref, scissor, effects_for(draw.color.add, blend, filters)});
            ++stats.draw_calls;
            if (writing) ++stats.mask_draw_calls;
            stats.triangles += static_cast<std::uint32_t>(count / 3);
            for (std::size_t j = 0; j < count; ++j) {
                const auto [position, uv, color] = vertex(indices[j]);
                frame.vertices.push_back({clip_position(position, draw, bounds), uv, color});
            }
        };
        for (const auto& command : list.commands()) {
            ++stats.commands;
            if (std::holds_alternative<render::PushMaskCmd>(command)) {
                ++stats.mask_scopes;
                if (masks.size() == 255 || (!masks.empty() && masks.back().state != MaskState::Active)) {
                    return Output::failure(ErrorCode::InvalidArgument, "invalid or excessive stencil mask nesting");
                }
                masks.emplace_back();
            } else if (std::holds_alternative<render::ActivateMaskCmd>(command)) {
                if (masks.empty() || masks.back().state != MaskState::Writing) {
                    return Output::failure(ErrorCode::InvalidArgument, "mask activation without push");
                }
                masks.back().state = MaskState::Active;
                ++depth_ref;
            } else if (std::holds_alternative<render::DeactivateMaskCmd>(command)) {
                if (masks.empty() || masks.back().state != MaskState::Active) {
                    return Output::failure(ErrorCode::InvalidArgument, "mask deactivation without activation");
                }
                masks.back().state = MaskState::Inactive;
                --depth_ref;
            } else if (std::holds_alternative<render::PopMaskCmd>(command)) {
                if (masks.empty() || masks.back().state != MaskState::Inactive) {
                    return Output::failure(ErrorCode::InvalidArgument, "mask pop without deactivation");
                }

                for (auto i : masks.back().batches) {
                    auto batch = frame.batches[i];
                    batch.stencil = Stencil::Decrement;
                    batch.reference = static_cast<Uint8>(depth_ref + 1);
                    frame.batches.push_back(batch);
                    ++stats.draw_calls;
                    ++stats.mask_draw_calls;
                    stats.triangles += static_cast<std::uint32_t>(batch.count / 3);
                }
                if (masks.back().batches.empty()) ++stats.dropped_empty_mask;
                masks.pop_back();
            } else if (const auto* layer = std::get_if<render::PushBlendLayerCmd>(&command)) {
                ++stats.blend_layers;
                blends.push_back(layer->blend);
            } else if (std::holds_alternative<render::PopBlendLayerCmd>(command)) {
                if (!blends.empty()) blends.pop_back();
            } else if (const auto* filter = std::get_if<render::PushFilterCmd>(&command)) {
                ++stats.filters;
                if (!filter_has_gpu_effect(filter->filter.kind)) {
                    ++stats.dropped_unsupported_filter;
                } else if (filter->filter.kind == render::FilterKind::LookupTable) {
                    std::array<std::span<const std::uint8_t>, 4> tables{};
                    if (!lut_tables(filter->filter, tables)) ++stats.dropped_invalid_lut;
                }
                filters.push_back(&filter->filter);
            } else if (std::holds_alternative<render::PopFilterCmd>(command)) {
                if (!filters.empty()) filters.pop_back();
            } else if (const auto* rect = std::get_if<render::SetRectClipCmd>(&command)) {
                ++stats.rect_clips;
                scissor = scissor_for(*rect, bounds, w, h);
            } else if (const auto* draw = std::get_if<render::DrawShapeCmd>(&command)) {
                ++stats.draw_shapes;
                shape_vertices(list, *draw, append, stats);
            } else if (const auto* vector = std::get_if<render::DrawVectorMaskCmd>(&command)) {
                ++stats.vector_masks;
                if (!vector->colored && vector->indices.empty()) continue;
                if (!std::all_of(vector->indices.begin(), vector->indices.end(),
                                 [&](auto i) { return i < vector->vertices.size(); })) {
                    ++stats.dropped_bad_indices;
                    continue;
                }
                render::DrawShapeCmd style;
                style.transform = vector->transform;
                style.use_3d = vector->use_3d;
                style.transform_3d = vector->transform_3d;
                const auto color = vector->colored ? vector->color : Color4{};
                append(style, white, vector->indices, [&](auto i) {
                    return std::tuple{vector->vertices[i], Vec2{}, color};
                });
            }
        }
        if (!masks.empty()) return Output::failure(ErrorCode::InvalidArgument, "unclosed stencil mask");
        if (overflow) return Output::failure(ErrorCode::InvalidArgument, "too many vertices");
        return Output::success(std::move(frame));
    }

    Error record(SDL_GPUCommandBuffer* command, SDL_GPUTexture* target, SDL_GPUTextureFormat format,
                 Uint32 width, Uint32 height, const render::DrawList& list, const RenderOptions& options,
                 RenderStats* stats) {
        const auto bounds = options.logical_bounds.value_or(Rect{0, 0, static_cast<float>(width), static_cast<float>(height)});
        if (!valid_dimensions(width, height) || !std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
            !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
            bounds.width <= 0 || bounds.height <= 0) {
            return {ErrorCode::InvalidArgument, "invalid render bounds"};
        }
        RenderStats local;
        const auto frame = make_frame(list, bounds, static_cast<int>(width), static_cast<int>(height), local);
        if (stats != nullptr) {
            *stats = local;
            if (!frame.ok()) stats->aborted = 1;
        }
        if (!frame.ok()) return frame.error;
        if (!depth || depth_width != width || depth_height != height) {
            auto* replacement = make_texture(device, depth_format, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height);
            if (!replacement) return gpu_error("create stencil target");
            if (depth) SDL_ReleaseGPUTexture(device, depth);
            depth = replacement;
            depth_width = width;
            depth_height = height;
        }
        for (const auto& batch : frame.value->batches) {
            if (!pipeline(format, batch.blend, batch.stencil)) return gpu_error("create graphics pipeline");
        }
        auto buffer = own<SDL_ReleaseGPUBuffer>(device, static_cast<SDL_GPUBuffer*>(nullptr));
        if (!frame.value->vertices.empty()) {
            const auto size = static_cast<Uint32>(frame.value->vertices.size() * sizeof(Vertex));
            const SDL_GPUBufferCreateInfo buffer_info{SDL_GPU_BUFFERUSAGE_VERTEX, size, 0};
            buffer.reset(SDL_CreateGPUBuffer(device, &buffer_info));
            const SDL_GPUTransferBufferCreateInfo transfer_info{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, size, 0};
            auto upload = own<SDL_ReleaseGPUTransferBuffer>(device, SDL_CreateGPUTransferBuffer(device, &transfer_info));
            if (!buffer || !upload) return gpu_error("allocate vertex upload");
            void* data = SDL_MapGPUTransferBuffer(device, upload.get(), false);
            if (!data) return gpu_error("map vertex upload");
            std::memcpy(data, frame.value->vertices.data(), size);
            SDL_UnmapGPUTransferBuffer(device, upload.get());
            auto* copy = SDL_BeginGPUCopyPass(command);
            const SDL_GPUTransferBufferLocation src{upload.get(), 0};
            const SDL_GPUBufferRegion dst{buffer.get(), 0, size};
            SDL_UploadToGPUBuffer(copy, &src, &dst, false);
            SDL_EndGPUCopyPass(copy);
        }
        SDL_GPUColorTargetInfo color{};
        color.texture = target;
        color.clear_color = {options.clear.r, options.clear.g, options.clear.b, options.clear.a};
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo stencil{};
        stencil.texture = depth;
        stencil.clear_depth = 1;
        stencil.load_op = SDL_GPU_LOADOP_CLEAR;
        stencil.store_op = SDL_GPU_STOREOP_DONT_CARE;
        stencil.stencil_load_op = SDL_GPU_LOADOP_CLEAR;
        stencil.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        stencil.cycle = true;
        auto* pass = SDL_BeginGPURenderPass(command, &color, 1, &stencil);
        if (buffer) {
            const SDL_GPUBufferBinding binding{buffer.get(), 0};
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
        }
        for (const auto& batch : frame.value->batches) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline(format, batch.blend, batch.stencil));
            SDL_SetGPUStencilReference(pass, batch.reference);
            SDL_SetGPUScissor(pass, &batch.scissor);
            const auto& texture = textures.at(batch.texture);
            const SDL_GPUTextureSamplerBinding binding{texture.handle, texture.sampler};
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            SDL_PushGPUFragmentUniformData(command, 0, &batch.effects, sizeof(Effects));
            SDL_DrawGPUPrimitives(pass, batch.count, 1, batch.first, 0);
        }
        SDL_EndGPURenderPass(pass);
        return {};
    }
};

SdlGpuRenderer::SdlGpuRenderer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
SdlGpuRenderer::~SdlGpuRenderer() = default;

Result<std::unique_ptr<SdlGpuRenderer>> SdlGpuRenderer::create(bool debug, const char* driver) {
    using Output = Result<std::unique_ptr<SdlGpuRenderer>>;
    auto impl = std::make_unique<Impl>();
    SDL_GPUShaderFormat formats = 0;
    for (const auto& pair : shaders) formats |= pair.format;
    impl->device = SDL_CreateGPUDevice(formats, debug, driver);
    if (!impl->device) return Output::failure(ErrorCode::NotImplemented, gpu_error("create SDL GPU device").message);
    const auto supported = SDL_GetGPUShaderFormats(impl->device);
    const auto* pair = std::find_if(std::begin(shaders), std::end(shaders),
                                    [&](const auto& format) { return (format.format & supported) != 0; });
    if (pair == std::end(shaders)) return Output::failure(ErrorCode::UnsupportedFormat, "no matching embedded GPU shader");
    const SDL_GPUShaderCreateInfo vs{pair->vertex.size(), pair->vertex.data(), pair->vertex_entry,
                                     pair->format, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0, 0, 0};
    const SDL_GPUShaderCreateInfo ps{pair->fragment.size(), pair->fragment.data(), pair->fragment_entry,
                                     pair->format, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0, 1, 0};
    impl->vertex_shader = SDL_CreateGPUShader(impl->device, &vs);
    if (!impl->vertex_shader) return Output::failure(ErrorCode::NotImplemented, gpu_error("create vertex shader").message);
    impl->fragment_shader = SDL_CreateGPUShader(impl->device, &ps);
    if (!impl->fragment_shader) return Output::failure(ErrorCode::NotImplemented, gpu_error("create fragment shader").message);
    for (auto format : {SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT}) {
        if (SDL_GPUTextureSupportsFormat(impl->device, format, SDL_GPU_TEXTURETYPE_2D,
                                         SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
            impl->depth_format = format;
            break;
        }
    }
    if (impl->depth_format == SDL_GPU_TEXTUREFORMAT_INVALID) {
        return Output::failure(ErrorCode::UnsupportedFormat, "device has no supported depth/stencil format");
    }
    auto renderer = std::unique_ptr<SdlGpuRenderer>(new SdlGpuRenderer(std::move(impl)));
    constexpr std::uint8_t white[]{255, 255, 255, 255};
    const auto tex = renderer->upload_texture(1, 1, white);
    if (!tex.ok()) return Output::failure(tex.error.code, tex.error.message);
    renderer->impl_->white = *tex.value;
    return Output::success(std::move(renderer));
}

SDL_GPUDevice* SdlGpuRenderer::device() const noexcept { return impl_->device; }

Result<std::uint64_t> SdlGpuRenderer::upload_texture(Uint32 width, Uint32 height,
                                                      std::span<const std::uint8_t> rgba,
                                                      SamplerSettings settings) {
    using Output = Result<std::uint64_t>;
    if (!valid_dimensions(width, height) || rgba.size() != static_cast<std::size_t>(width) * height * 4) {
        return Output::failure(ErrorCode::InvalidArgument, "invalid RGBA8 upload dimensions or data length");
    }
    auto* dev = device();
    auto* sampler = impl_->get_sampler(settings);
    if (!sampler) return Output::failure(ErrorCode::NotImplemented, gpu_error("create sampler").message);
    auto texture = own<SDL_ReleaseGPUTexture>(dev, make_texture(
        dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_SAMPLER, width, height));
    const SDL_GPUTransferBufferCreateInfo buffer_info{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                       static_cast<Uint32>(rgba.size()), 0};
    auto staging = own<SDL_ReleaseGPUTransferBuffer>(dev, SDL_CreateGPUTransferBuffer(dev, &buffer_info));
    if (!texture || !staging) return Output::failure(ErrorCode::NotImplemented, gpu_error("allocate texture upload").message);
    void* bytes = SDL_MapGPUTransferBuffer(dev, staging.get(), false);
    if (!bytes) return Output::failure(ErrorCode::NotImplemented, gpu_error("map texture upload").message);
    std::memcpy(bytes, rgba.data(), rgba.size());
    SDL_UnmapGPUTransferBuffer(dev, staging.get());
    auto* commands = SDL_AcquireGPUCommandBuffer(dev);
    if (!commands) return Output::failure(ErrorCode::NotImplemented, gpu_error("acquire texture command buffer").message);
    auto* pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = staging.get();
    SDL_GPUTextureRegion destination{};
    destination.texture = texture.get();
    destination.w = width;
    destination.h = height;
    destination.d = 1;
    SDL_UploadToGPUTexture(pass, &source, &destination, false);
    SDL_EndGPUCopyPass(pass);
    if (!SDL_SubmitGPUCommandBuffer(commands)) return Output::failure(ErrorCode::NotImplemented, gpu_error("submit texture upload").message);
    const auto id = impl_->next_id++;
    impl_->textures.emplace(id, Impl::Texture{texture.get(), sampler, {static_cast<float>(width), static_cast<float>(height)}});
    static_cast<void>(texture.release());
    return Output::success(id);
}

void SdlGpuRenderer::release_texture(std::uint64_t id) {
    if (id == impl_->white) return;
    const auto i = impl_->textures.find(id);
    if (i == impl_->textures.end()) return;
    SDL_ReleaseGPUTexture(device(), i->second.handle);
    impl_->textures.erase(i);
}

void SdlGpuRenderer::bind_region(std::string name, TextureRegion region) {
    impl_->regions.insert_or_assign(std::move(name), region);
}

void SdlGpuRenderer::bind_shape(std::string name, format::Ge2dShape shape, std::optional<Dialect> dialect) {
    impl_->shapes.insert_or_assign(std::move(name), Impl::Shape{std::move(shape), dialect ? std::optional{dialect->ge2d_uv_remap} : std::nullopt});
}

void SdlGpuRenderer::clear_bindings() {
    impl_->shapes.clear();
    impl_->regions.clear();
}

Result<std::vector<std::uint8_t>> SdlGpuRenderer::render_to_rgba8(
    const render::DrawList& list, Uint32 width, Uint32 height, const RenderOptions& options,
    RenderStats* stats) {
    using Output = Result<std::vector<std::uint8_t>>;
    if (stats != nullptr) *stats = RenderStats{};
    if (!valid_dimensions(width, height)) return Output::failure(ErrorCode::InvalidArgument, "invalid readback dimensions");
    auto* dev = device();
    constexpr auto format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    auto target = own<SDL_ReleaseGPUTexture>(dev, make_texture(dev, format, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height));

    const auto pitch = (std::uint64_t{width} * 4 + 255u) & ~std::uint64_t{255};
    if (pitch * height > std::numeric_limits<Uint32>::max()) {
        return Output::failure(ErrorCode::InvalidArgument, "readback staging buffer exceeds SDL transfer limit");
    }
    const SDL_GPUTransferBufferCreateInfo info{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                                static_cast<Uint32>(pitch * height), 0};
    auto staging = own<SDL_ReleaseGPUTransferBuffer>(dev, SDL_CreateGPUTransferBuffer(dev, &info));
    if (!target || !staging) return Output::failure(ErrorCode::NotImplemented, gpu_error("allocate readback targets").message);
    auto* commands = SDL_AcquireGPUCommandBuffer(dev);
    if (!commands) return Output::failure(ErrorCode::NotImplemented, gpu_error("acquire readback command buffer").message);
    if (const auto err = impl_->record(commands, target.get(), format, width, height, list, options, stats); !err.ok()) {
        SDL_CancelGPUCommandBuffer(commands);
        return Output::failure(err.code, err.message);
    }
    auto* copy = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureRegion source{};
    source.texture = target.get();
    source.w = width;
    source.h = height;
    source.d = 1;
    SDL_GPUTextureTransferInfo dest{};
    dest.transfer_buffer = staging.get();
    dest.pixels_per_row = static_cast<Uint32>(pitch / 4);
    dest.rows_per_layer = height;
    SDL_DownloadFromGPUTexture(copy, &source, &dest);
    SDL_EndGPUCopyPass(copy);
    auto fence = own<SDL_ReleaseGPUFence>(dev, SDL_SubmitGPUCommandBufferAndAcquireFence(commands));
    auto* fence_ptr = fence.get();
    if (!fence || !SDL_WaitForGPUFences(dev, true, &fence_ptr, 1)) {
        return Output::failure(ErrorCode::NotImplemented, gpu_error("wait for GPU readback").message);
    }
    const auto* mapped = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(dev, staging.get(), false));
    if (!mapped) return Output::failure(ErrorCode::NotImplemented, gpu_error("map GPU readback").message);
    const std::size_t row = static_cast<std::size_t>(width) * 4;
    std::vector<std::uint8_t> result(row * height);
    for (std::size_t y = 0; y < height; ++y) std::memcpy(result.data() + y * row, mapped + y * pitch, row);
    SDL_UnmapGPUTransferBuffer(dev, staging.get());
    return Output::success(std::move(result));
}

Error SdlGpuRenderer::render_to_window(const render::DrawList& list, SDL_Window* window,
                                       const RenderOptions& options, RenderStats* stats) {
    if (stats != nullptr) *stats = RenderStats{};
    auto* commands = SDL_AcquireGPUCommandBuffer(device());
    if (!commands) return gpu_error("acquire swapchain command buffer");
    SDL_GPUTexture* target = nullptr;
    Uint32 width = 0, height = 0;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, window, &target, &width, &height)) {
        const auto error = gpu_error("acquire swapchain texture");
        SDL_CancelGPUCommandBuffer(commands);
        return error;
    }
    Error result;
    if (target) result = impl_->record(commands, target, SDL_GetGPUSwapchainTextureFormat(device(), window),
                                        width, height, list, options, stats);
    if (!SDL_SubmitGPUCommandBuffer(commands) && result.ok()) return gpu_error("submit swapchain render");
    return result;
}

}
