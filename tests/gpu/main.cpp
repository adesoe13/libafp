#include "libafp/gpu_sdl/renderer.hpp"
#include "libafp/libafp.hpp"
#include "pixel_reference.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

using namespace afp;
using namespace afp::render;
using namespace afp::gpu_sdl;

using Pixel = std::array<std::uint8_t, 4>;
constexpr Pixel clear{0, 0, 0, 0};
constexpr Pixel red{255, 0, 0, 255};
constexpr Pixel green{0, 255, 0, 255};
constexpr Pixel blue{0, 0, 255, 255};
constexpr Pixel white{255, 255, 255, 255};

int failures = 0;

Color4 color(Pixel p) {
    return {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f};
}

void print(Pixel p) {
    for (auto v : p) std::cerr << ' ' << static_cast<unsigned>(v);
}

void expect_pixel(std::string_view label, const std::vector<std::uint8_t>& pixels,
                  std::size_t width, std::size_t x, std::size_t y, Pixel expected) {
    const auto offset = (y * width + x) * 4;
    if (offset + 4 > pixels.size()) {
        ++failures;
        return;
    }
    Pixel actual{};
    std::copy_n(pixels.data() + offset, 4, actual.data());
    if (actual != expected) {
        std::cerr << label << " (" << x << ',' << y << "): expected";
        print(expected);
        std::cerr << ", got";
        print(actual);
        std::cerr << '\n';
        ++failures;
    }
}

std::vector<std::uint8_t> read(SdlGpuRenderer& gpu, const DrawList& list,
                               unsigned width, unsigned height, Pixel background = clear) {
    auto result = gpu.render_to_rgba8(list, width, height, {color(background), {}});
    if (result.ok()) return std::move(*result.value);
    std::cerr << result.error.message << '\n';
    ++failures;
    return {};
}

DrawShapeCmd quad(Rect rect, Pixel c, BlendMode blend = BlendMode::Normal) {
    DrawShapeCmd draw;
    draw.dst_local = rect;
    draw.color.mul = color(c);
    draw.blend = blend;
    return draw;
}

void test_pixel_centers(SdlGpuRenderer& gpu) {
    DrawList list;
    list.draw_shape(quad({0.75f, 0.75f, 1, 1}, {255, 0, 0, 128}));
    const auto pixels = read(gpu, list, 3, 3, {0, 0, 100, 64});
    expect_pixel("logical pixel center", pixels, 3, 0, 0, {0, 0, 100, 64});
    expect_pixel("normal max alpha", pixels, 3, 1, 1, {128, 0, 50, 128});
    expect_pixel("no right bleed", pixels, 3, 2, 1, {0, 0, 100, 64});
    expect_pixel("no bottom bleed", pixels, 3, 1, 2, {0, 0, 100, 64});
}

void test_blends(SdlGpuRenderer& gpu) {
    constexpr Pixel destination{64, 50, 90, 200};
    constexpr Pixel source{128, 24, 64, 128};
    const std::array modes{BlendMode::Additive, BlendMode::Subtractive, BlendMode::Multiply,
                           BlendMode::Overlay, BlendMode::ExclusionExt75, BlendMode::Screen,
                           BlendMode::Lighten, BlendMode::Darken, BlendMode::Multiply};
    DrawList list;
    for (std::size_t i = 0; i < modes.size(); ++i) {
        auto rgba = source;
        if (i + 1 == modes.size()) rgba[3] = 0;
        list.draw_shape(quad({static_cast<float>(i), 0, 1, 1}, rgba, modes[i]));
    }
    const auto pixels = read(gpu, list, static_cast<unsigned>(modes.size()), 1, destination);
    for (std::size_t i = 0; i < modes.size(); ++i) {
        Pixel expected = destination;
        for (std::size_t c = 0; c < 3; ++c) {
            const double s = source[c] / 255.0, d = destination[c] / 255.0;
            const double a = i + 1 == modes.size() ? 0 : source[3] / 255.0;
            double out = 0;
            switch (modes[i]) {
                case BlendMode::Additive: out = d + s * a; break;
                case BlendMode::Subtractive: out = d - s * a; break;
                case BlendMode::Multiply: out = d * (1 - a + a * s); break;
                case BlendMode::Overlay: out = 2 * s * d; break;
                case BlendMode::ExclusionExt75: out = s * (1 - d) + d * (1 - s); break;
                case BlendMode::Screen: out = d + s * (1 - d); break;
                case BlendMode::Lighten: out = std::max(s * a, d); break;
                case BlendMode::Darken: out = std::min(s * a, d); break;
                default: break;
            }
            expected[c] = static_cast<std::uint8_t>(std::lround(std::clamp(out, 0.0, 1.0) * 255));
        }
        expect_pixel("blend " + std::to_string(static_cast<unsigned>(modes[i])), pixels, modes.size(), i, 0, expected);
    }
}

void test_filters(SdlGpuRenderer& gpu) {
    FilterSpec hsv;
    hsv.kind = FilterKind::Hsv;
    hsv.hsv_hue = 120;
    FilterSpec matrix;
    matrix.kind = FilterKind::ColorMatrix;
    matrix.color_matrix = {0, 1, 0, 12, 1, 0, 0, 1, 12, 1, 1, 0, 0, 12, 1, 1, 1, 1, 0, 1};
    FilterSpec mono;
    mono.kind = FilterKind::HsvMono;
    FilterSpec adjust;
    adjust.kind = FilterKind::Custom2Param;
    adjust.blur_x = 32.0f / 255;
    adjust.blur_y = 1;
    FilterSpec lut;
    lut.kind = FilterKind::LookupTable;
    lut.lut_mode = 1;
    lut.lut_data.resize(256);
    lut.lut_data[32] = 10;
    lut.lut_data[96] = 250;

    DrawList list;
    list.push_filter({matrix});
    list.push_filter({hsv});
    auto draw = quad({0, 0, 1, 1}, {0, 0, 0, 128});
    draw.color.add = {1, 0, 0, 0};
    list.draw_shape(draw);
    list.pop_filter();
    list.pop_filter();
    list.push_filter({mono});
    list.draw_shape(quad({1, 0, 1, 1}, red));
    list.pop_filter();
    list.push_filter({lut});
    list.push_filter({adjust});
    list.draw_shape(quad({2, 0, 1, 1}, {0, 64, 0, 255}));
    list.pop_filter();
    list.pop_filter();

    const auto pixels = read(gpu, list, 3, 1);
    expect_pixel("addColor, HSV, then RGB matrix with alpha preserved", pixels, 3, 0, 0, {0, 128, 0, 128});
    expect_pixel("zero-offset HSV mono", pixels, 3, 1, 0, white);
    expect_pixel("brightness then LUT", pixels, 3, 2, 0, {10, 250, 10, 255});

    FilterSpec affine;
    affine.kind = FilterKind::ColorMatrix;
    affine.color_matrix[4] = 32.0f / 255;
    affine.color_matrix[8] = 1;
    affine.color_matrix[18] = 0;
    affine.color_matrix[19] = 128.0f / 255;
    list.clear();
    list.push_filter(affine);
    list.draw_shape(quad({0, 0, 1, 1}, {0, 0, 0, 64}));
    list.pop_filter();
    affine.color_matrix_mode = ColorMatrixMode::Rgba4x5;
    list.push_filter(affine);
    list.draw_shape(quad({1, 0, 1, 1}, {0, 0, 0, 64}));
    list.pop_filter();
    const auto affine_pixels = read(gpu, list, 2, 1);
    expect_pixel("RGB matrix preserves input alpha", affine_pixels, 2, 0, 0, {0, 0, 0, 64});
    expect_pixel("RGBA matrix applies alpha coefficients and offsets", affine_pixels, 2, 1, 0, {16, 32, 0, 128});
}

format::Ge2dShape rectangle(Rect rect, Pixel rgba) {
    format::Ge2dShape shape;
    shape.vertices = {{rect.x, rect.y}, {rect.x + rect.width, rect.y},
                      {rect.x + rect.width, rect.y + rect.height}, {rect.x, rect.y + rect.height}};
    format::Ge2dPrimitive prim;
    prim.kind = 4;
    prim.draw_flags = 9;
    prim.rgba = color(rgba);
    prim.indices = {0, 1, 2, 0, 2, 3};
    shape.primitives.push_back(std::move(prim));
    return shape;
}

void place(format::Ap2Movie& movie, std::uint16_t id, std::string name, std::uint16_t depth,
           std::optional<std::uint16_t> clip_depth = {}) {
    movie.root.tags.push_back({0x84, 0, 0, format::Ap2ShapeTag{0, id, std::move(name)}});
    format::Ap2PlaceObjectTag place;
    place.src_tag_id = id;
    place.depth = depth;
    place.clip_depth = clip_depth;
    movie.root.tags.push_back({0x7F, 0, 0, place});
}

bool load_stage(stage::Stage& stage, format::Ap2Movie& movie) {
    movie.root.frames.push_back({0, static_cast<std::uint32_t>(movie.root.tags.size())});
    if (stage.load(movie)) return true;
    std::cerr << "could not load synthetic stage\n";
    ++failures;
    return false;
}

void test_empty_mask_and_hsv_restore(SdlGpuRenderer& gpu) {
    format::Ap2Movie movie;
    place(movie, 1, "solid", 1);
    auto& placed = std::get<format::Ap2PlaceObjectTag>(movie.root.tags.back().payload);
    format::Ap2VectorMaskContour line;
    line.anchors = {{0, 0}, {1, 0}, {2, 0}};
    placed.vector_mask.push_back(line);
    gpu.bind_shape("solid", rectangle({0, 0, 2, 1}, red));
    stage::Stage stage;
    if (!load_stage(stage, movie)) return;
    DrawList list;
    stage.emit_draw_list(list);
    expect_pixel("zero-area mask clips all", read(gpu, list, 2, 1), 2, 0, 0, clear);

    auto* root = stage.clip(stage.root());
    auto* child = root->children.at(1).get();
    child->vector_mask.clear();
    root->hsv_shift.hue = 120;
    child->hsv_shift.hue = -120;
    stage.set_rect_mask(stage.root(), -1, 3e38f, 0, 1);
    stage.emit_draw_list(list);
    expect_pixel("cancel inherited hue within clamped scissor", read(gpu, list, 2, 1), 2, 1, 0, red);
    stage.set_rect_mask(stage.root(), 0.5f, 1.5f, 0.0f, 1.0f);
    stage.emit_draw_list(list);
    expect_pixel("inclusive right pixel center", read(gpu, list, 2, 1), 2, 1, 0, red);
    stage.set_rect_mask(stage.root(), 0, 1, 0, 1);
    stage.set_rect_mask(child->handle, 1.5f, 2, 0, 1);
    stage.emit_draw_list(list);
    expect_pixel("disjoint nested scissors", read(gpu, list, 2, 1), 2, 1, 0, clear);
}

void test_nested_masks(SdlGpuRenderer& gpu) {
    constexpr unsigned size = 8;
    format::Ap2Movie movie;
    place(movie, 1, "outer", 1, std::uint16_t{5});
    place(movie, 2, "inner", 2, std::uint16_t{3});
    place(movie, 3, "blue", 3);
    place(movie, 4, "green", 4);
    place(movie, 5, "red", 6);
    gpu.bind_shape("outer", rectangle({1, 1, 5, 5}, white));
    gpu.bind_shape("inner", rectangle({3, 0, 4, 4}, white));
    gpu.bind_shape("blue", rectangle({0, 0, 8, 8}, blue));
    gpu.bind_shape("green", rectangle({1, 4, 4, 3}, green));
    gpu.bind_shape("red", rectangle({0, 6, 8, 2}, red));
    stage::Stage stage;
    if (!load_stage(stage, movie)) return;
    stage.set_rect_mask(stage.root(), 1, 7, 0, 7);
    DrawList list;
    stage.emit_draw_list(list);
    const auto pixels = read(gpu, list, size, size);

    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            Pixel expected = clear;
            if (x >= 3 && x < 6 && y >= 1 && y < 4) expected = blue;
            if (x >= 1 && x < 5 && y >= 4 && y < 6) expected = green;
            if (x >= 1 && x < 7 && y == 6) expected = red;
            expect_pixel("nested clipDepth and scissor", pixels, size, x, y, expected);
        }
    }
}

void test_transparent_masker_still_masks(SdlGpuRenderer& gpu) {
    constexpr unsigned size = 6;
    format::Ap2Movie movie;
    place(movie, 1, "stencil", 1, std::uint16_t{3});
    place(movie, 2, "fill", 2);
    gpu.bind_shape("stencil", rectangle({1, 1, 3, 3}, white));
    gpu.bind_shape("fill", rectangle({0, 0, 6, 6}, blue));
    stage::Stage stage(Dialect::swf_screen());
    if (!load_stage(stage, movie)) return;
    auto* root = stage.clip(stage.root());

    root->children.at(1)->color.mul.a = 0;
    DrawList list;
    stage.emit_draw_list(list);
    const auto pixels = read(gpu, list, size, size);
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            expect_pixel("transparent stencil masker", pixels, size, x, y,
                         x >= 1 && x < 4 && y >= 1 && y < 4 ? blue : clear);
        }
    }

    root->children.at(2)->color.mul.a = 0;
    root->children.at(2)->raw_blend = 4;
    stage.emit_draw_list(list);
    const auto culled = read(gpu, list, size, size);
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            expect_pixel("transparent maskee is culled", culled, size, x, y, clear);
        }
    }
}

void test_preserved_blend_layer(SdlGpuRenderer& gpu) {

    DrawList list;
    list.push_blend_layer(PushBlendLayerCmd{BlendMode::Additive, 8});
    list.push_blend_layer(PushBlendLayerCmd{BlendMode::Normal, 68});
    list.draw_shape(quad({0, 0, 1, 1}, {255, 0, 0, 128}));
    list.pop_blend_layer();
    list.pop_blend_layer();
    const auto scoped = read(gpu, list, 1, 1, {0, 0, 100, 64});
    expect_pixel("normal layer blocks the additive ancestor", scoped, 1, 0, 0, {128, 0, 50, 128});

    list.clear();
    list.push_blend_layer(PushBlendLayerCmd{BlendMode::Additive, 8});
    list.draw_shape(quad({0, 0, 1, 1}, {255, 0, 0, 128}));
    list.pop_blend_layer();
    const auto inherited = read(gpu, list, 1, 1, {0, 0, 100, 64});
    expect_pixel("additive ancestor without the normal layer", inherited, 1, 0, 0, {128, 0, 100, 128});
}

void test_concave_vectors_and_texture_upload(SdlGpuRenderer& gpu) {
    format::Ap2Movie movie;
    place(movie, 1, "concave", 1);
    const std::vector<Vec2> contour{{0, 0}, {4, 0}, {4, 1}, {1, 1}, {1, 4}, {0, 4}};
    auto& placed = std::get<format::Ap2PlaceObjectTag>(movie.root.tags.back().payload);
    format::Ap2VectorMaskContour plain;
    plain.anchors = contour;
    placed.vector_mask.push_back(plain);
    format::Ap2ColoredVectorMask painted;
    painted.contours.push_back(plain);
    painted.palette.emplace_back(std::uint8_t{13}, color(green));
    painted.slot_color_indices.push_back(13);

    placed.colored_vector_mask = painted;
    gpu.bind_shape("concave", rectangle({0, 0, 4, 2}, blue));
    movie.root.frames = {{0, 2}, {2, 1}, {3, 1}};
    format::Ap2PlaceObjectTag update;
    update.flags1 = 1;
    update.is_update = true;
    update.depth = 1;
    update.colored_vector_mask.emplace().palette.emplace_back(std::uint8_t{13}, color(red));
    movie.root.tags.push_back({0x7F, 0, 0, update});
    update.colored_vector_mask.reset();
    auto later = plain;
    later.slot = 2;
    later.anchors = {{2, 2}, {4, 2}, {4, 4}, {2, 4}};
    update.vector_mask.push_back(later);
    movie.root.tags.push_back({0x7F, 0, 0, update});
    stage::Stage stage;
    if (!stage.load(movie)) { ++failures; return; }
    DrawList list;
    stage.emit_draw_list(list);

    constexpr std::array<std::uint8_t, 8> dxt1{0, 0xF8, 0, 0, 0, 0, 0, 0};
    constexpr std::array<std::uint8_t, 16> dxt5{
        255, 0, 0, 0, 0, 0, 0, 0, 0xE0, 0x07, 0, 0, 0, 0, 0, 0};
    constexpr std::array<std::uint8_t, 2> argb4444{0x0F, 0xF0};
    const auto upload = [&](std::span<const std::uint8_t> bytes, std::uint16_t size,
                            std::uint8_t format, float x) {
        const auto rgba = format::decode_texture_rgba8(std::as_bytes(bytes), size, size, format);
        if (!rgba.ok()) {
            std::cerr << rgba.error.message << '\n';
            ++failures;
            return;
        }
        const auto id = gpu.upload_texture(size, size, *rgba.value, {true, false, false});
        if (!id.ok()) {
            std::cerr << id.error.message << '\n';
            ++failures;
            return;
        }
        auto draw = quad({x, 0, 4, 4}, white);
        draw.texture_id = *id.value;
        list.draw_shape(draw);
    };
    upload(dxt1, 4, 0x16, 4);
    upload(dxt5, 4, 0x1A, 8);
    upload(argb4444, 1, 0x1F, 12);
    const auto pixels = read(gpu, list, 16, 4);
    for (std::size_t y = 0; y < 4; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            const auto expected = x < 4 ? (y == 0 || (y == 1 && x == 0) ? blue : x == 0 ? green : clear) :
                                  x < 8 ? red : x < 12 ? green : blue;
            expect_pixel("concave plain/colored masks and CPU texture upload", pixels, 16, x, y, expected);
        }
    }
    stage.next_frame(stage.root());
    stage.emit_draw_list(list);
    expect_pixel("palette-only update", read(gpu, list, 4, 4), 4, 0, 3, red);
    stage.next_frame(stage.root());
    stage.goto_frame(stage.root(), 0, false);
    stage.emit_draw_list(list);
    for (const auto& cmd : list.commands()) {
        const auto* mask = std::get_if<DrawVectorMaskCmd>(&cmd);
        if (mask && mask->slot_index == 2) { std::cerr << "later mask survived rewind\n"; ++failures; }
    }
    expect_pixel("rewound palette", read(gpu, list, 4, 4), 4, 0, 3, green);
}

void test_ge2d_uv_and_perspective(SdlGpuRenderer& gpu) {
    constexpr std::array<std::uint8_t, 8> rg{255, 0, 0, 255, 0, 255, 0, 255};
    const auto texture = gpu.upload_texture(2, 1, rg, {true, false, false});
    if (!texture.ok()) {
        std::cerr << texture.error.message << '\n';
        ++failures;
        return;
    }
    gpu.bind_region("right", {*texture.value, {0.5f, 0, 0.5f, 1}, {1, 1}});
    auto mesh = rectangle({0, 0, 1, 1}, white);
    mesh.uvs = {{0, 0}, {0.5f, 0}, {0.5f, 1}, {0, 1}};
    mesh.primitives[0].draw_flags = 0x43;
    mesh.primitives[0].region_label = "right";
    gpu.bind_shape("percent_uv", mesh);
    mesh.primitives[0].draw_flags = 0x03;
    gpu.bind_shape("atlas_uv", std::move(mesh));

    DrawList list;
    format::Ap2Movie movie;
    place(movie, 1, "percent_uv", 1);
    movie.root.frames = {{0, 2}};
    auto symbols = std::make_shared<SymbolTable>();
    const auto percent_id = symbols->intern("percent_uv");
    const auto atlas_id = symbols->intern("atlas_uv");
    list.set_symbols(std::move(symbols));
    float x = 0;
    for (const auto& dialect : {Dialect::pes_compat(), Dialect::ap2_modern()}) {
        stage::Stage stage(dialect);
        if (!stage.load(movie)) { ++failures; return; }
        stage.clip(stage.root())->transform.tx = x++;
        DrawList clip;
        stage.emit_draw_list(clip);
        for (auto command : clip.commands()) {
            if (auto* draw = std::get_if<DrawShapeCmd>(&command)) {
                draw->shape_ref_id = percent_id;
                draw->texture_name_id = percent_id;
            }
            list.push_command(std::move(command));
        }
    }
    auto absolute = quad({0, 0, 1, 1}, white);
    absolute.shape_ref_id = atlas_id;
    absolute.transform.tx = x;
    list.draw_shape(absolute);
    const auto uv_pixels = read(gpu, list, 3, 1);
    expect_pixel("PES region-percent UV", uv_pixels, 3, 0, 0, green);
    expect_pixel("modern AP2 region-percent UV", uv_pixels, 3, 1, 0, green);
    expect_pixel("ordinary GE2D atlas UV", uv_pixels, 3, 2, 0, red);

    list.clear();
    auto projected = quad({0, 0, 2, 2}, blue);
    projected.use_3d = true;
    projected.transform_3d.m[12] = 4;
    projected.transform_3d.m[15] = 2;
    list.draw_shape(projected);
    auto rejected = quad({3, 0, 1, 1}, white);
    rejected.use_3d = true;
    rejected.transform_3d.m[15] = -1;
    list.draw_shape(rejected);
    auto near_camera = quad({4, 0, 1, 1}, green);
    near_camera.use_3d = true;
    near_camera.transform_3d.m[0] = near_camera.transform_3d.m[5] = near_camera.transform_3d.m[15] = 1e-7f;
    list.draw_shape(near_camera);
    const auto pixels = read(gpu, list, 5, 1);
    expect_pixel("positive depth near camera", pixels, 5, 4, 0, green);
    expect_pixel("perspective divide", pixels, 5, 2, 0, blue);
    expect_pixel("behind camera", pixels, 5, 3, 0, clear);
}

void test_projected_rect_clip(SdlGpuRenderer& gpu) {
    format::Ap2Movie movie;
    place(movie, 1, "projected_rect", 1);
    stage::Stage stage;
    if (!load_stage(stage, movie)) return;
    gpu.bind_shape("projected_rect", rectangle({0, 0, 8, 4}, blue));
    const auto root = stage.root();
    auto* clip = stage.clip(root);
    clip->enable_3d = true;
    clip->transform.tx = 4;
    clip->camera.center = std::array{0.0f, 0.0f, -2.0f};
    clip->camera.focal_length = 1.0f;
    stage.set_rect_mask(root, 2, 6, 0, 2);

    DrawList list;
    stage.emit_draw_list(list);
    const auto pixels = read(gpu, list, 8, 2);
    for (std::size_t y = 0; y < 2; ++y) {
        for (std::size_t x = 0; x < 8; ++x) {
            expect_pixel("projected rectangle scissor", pixels, 8, x, y,
                         y == 0 && x >= 3 && x < 5 ? blue : clear);
        }
    }
}

namespace ref = pixel_ref;

template<class Evaluate>
void compare_reference(SdlGpuRenderer& gpu, std::string_view label, const DrawList& list,
                       unsigned width, unsigned height, Evaluate evaluate, RenderOptions options = {}) {
    RenderStats stats;
    const auto result = gpu.render_to_rgba8(list, width, height, options, &stats);
    const auto expect_zero = [label](std::string_view field, std::uint32_t value) {
        if (value == 0) return;
        std::cerr << label << ": " << field << " = " << value << '\n';
        ++failures;
    };
    expect_zero("dropped_missing_texture", stats.dropped_missing_texture);
    expect_zero("dropped_unsupported_blend", stats.dropped_unsupported_blend);
    expect_zero("dropped_unsupported_filter", stats.dropped_unsupported_filter);
    expect_zero("dropped_invalid_lut", stats.dropped_invalid_lut);
    expect_zero("dropped_bad_indices", stats.dropped_bad_indices);
    expect_zero("dropped_empty_mask", stats.dropped_empty_mask);
    expect_zero("dropped_invalid_quad", stats.dropped_invalid_quad);
    expect_zero("dropped_empty_scissor", stats.dropped_empty_scissor);
    expect_zero("dropped_no_triangles", stats.dropped_no_triangles);
    expect_zero("dropped_unsupported_primitive", stats.dropped_unsupported_primitive);
    expect_zero("aborted", stats.aborted);
    if (!result.ok() || result.value->size() != std::size_t{width} * height * 4) {
        std::cerr << label << ": invalid readback: " << result.error.message << '\n';
        ++failures;
        return;
    }

    const auto logical = options.logical_bounds.value_or(Rect{0, 0, static_cast<float>(width), static_cast<float>(height)});
    unsigned checked = 0;
    unsigned mismatches = 0;
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const std::optional<ref::Rgba> expected = evaluate(
                ref::center(x, y, width, height, {logical.x, logical.y, logical.width, logical.height}));
            if (!expected) continue;
            ++checked;
            const auto bytes = ref::quantize(*expected);
            const auto offset = (std::size_t{y} * width + x) * 4;
            Pixel actual{};
            std::copy_n(result.value->data() + offset, 4, actual.begin());
            const bool matches = std::equal(bytes.begin(), bytes.end(), actual.begin(),
                                            [](int a, int b) { return std::abs(a - b) <= 1; });
            if (!matches && ++mismatches <= 3) {
                std::cerr << label << " (" << x << ',' << y << "): expected";
                print(bytes);
                std::cerr << ", got";
                print(actual);
                std::cerr << '\n';
            }
        }
    }
    if (checked < width * height / 2 || checked == 0 || mismatches != 0) {
        std::cerr << label << ": " << checked << " pixels checked, " << mismatches << " mismatches\n";
        ++failures;
    }
}

void test_reference_vector_masks(SdlGpuRenderer& gpu) {
    format::Ap2Movie movie;
    place(movie, 1, "reference_fill", 1);
    auto& placement = std::get<format::Ap2PlaceObjectTag>(movie.root.tags.back().payload);

    auto& contour = placement.vector_mask.emplace_back();
    contour.vertex_flags = 0x30;
    contour.has_bezier_handles = true;
    contour.anchors = {{1, 5}, {13, 5}, {13, 8}, {6, 8}, {6, 13}, {1, 13}};
    contour.tangent_in = contour.tangent_out = contour.anchors;
    contour.tangent_out[0] = {2, -1};
    contour.tangent_in[1] = {11, -1};
    gpu.bind_shape("reference_fill", rectangle({0, 0, 16, 14}, red));

    std::vector<ref::Point> silhouette;
    constexpr std::array<ref::Point, 4> curve{{{1, 5}, {2, -1}, {11, -1}, {13, 5}}};
    for (unsigned i = 0; i <= 128; ++i) silhouette.push_back(ref::cubic(curve, i / 128.0));
    silhouette.insert(silhouette.end(), {{13, 8}, {6, 8}, {6, 13}, {1, 13}});

    stage::Stage stage;
    if (!load_stage(stage, movie)) return;
    auto* root = stage.clip(stage.root());
    DrawList list;
    const auto check = [&](std::string_view label, auto transform) {
        stage.emit_draw_list(list);
        auto outline = silhouette;
        for (auto& p : outline) p = transform(p);
        compare_reference(gpu, label, list, 22, 16, [&](ref::Point p) -> std::optional<ref::Rgba> {

            if (ref::near_edge(p, outline, 0.35)) return std::nullopt;
            return ref::normalized(ref::inside(p, outline) ? red : clear);
        });
    };
    root->transform = {1, 0, 0.25f, 1, 2, 1};
    check("Bezier/concave affine stencil", ref::Affine{1, 0.25, 0, 1, 2, 1});
    root->transform = Mat2x3::identity();
    root->enable_3d = true;
    root->z_matrix[2] = 1.0f / 16;
    root->z_matrix[3] = 1.0f / 32;
    root->camera.center = std::array{0.0f, 0.0f, -1.0f};
    root->camera.focal_length = 1.0f;
    check("Bezier/concave perspective stencil", ref::Projection{{}, 1.0 / 16, 1.0 / 32, 1});

    constexpr std::array<Vec2, 8> ring{{{1, 1}, {11, 1}, {11, 11}, {1, 11},
                                       {4, 4}, {8, 4}, {8, 8}, {4, 8}}};
    constexpr std::array<std::uint16_t, 24> faces{
        0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
    constexpr std::array<ref::Point, 4> outer{{{1, 1}, {11, 1}, {11, 11}, {1, 11}}};
    constexpr std::array<ref::Point, 4> inner{{{4, 4}, {8, 4}, {8, 8}, {4, 8}}};
    list.clear();
    list.push_mask({});
    list.draw_vector_mask({}, ring, faces);
    list.activate_mask();
    list.draw_shape(quad({0, 0, 12, 12}, blue));
    list.deactivate_mask();
    list.pop_mask();
    list.draw_shape(quad({0, 10, 12, 2}, green));
    compare_reference(gpu, "perforated stencil and replay", list, 12, 12, [&](ref::Point p) {
        return ref::normalized(p.y >= 10 ? green : ref::inside(p, outer) != ref::inside(p, inner) ? blue : clear);
    });
}

void test_reference_colored_mask(SdlGpuRenderer& gpu) {
    constexpr Pixel palette{190, 50, 130, 200};
    format::Ap2Movie movie;
    place(movie, 1, "painted_child", 1);
    auto& placement = std::get<format::Ap2PlaceObjectTag>(movie.root.tags.back().payload);
    auto& painted = placement.colored_vector_mask.emplace();
    painted.contours.emplace_back().anchors = {{1, 1}, {7, 1}, {7, 5}, {1, 5}};
    painted.palette.emplace_back(std::uint8_t{0}, color(palette));
    painted.slot_color_indices = {0};
    gpu.bind_shape("painted_child", rectangle({8, 0, 1, 1}, green));

    stage::Stage stage;
    if (!load_stage(stage, movie)) return;
    auto* root = stage.clip(stage.root());
    auto* child = root->children.at(1).get();
    child->color.mul = {1, 0.5f, 1, 0.75f};
    child->color.add = {0, 0.0625f, 0, 0};
    DrawList list;
    for (const auto alpha : {1.0f, 0.75f, 0.5f, 0.25f, 0.0f}) {
        root->color.mul = {0.75f, 1, 0.5f, alpha};
        root->color.add = {0.0625f, 0, 0.125f, 0};
        stage.emit_draw_list(list);
        const auto inherited = [&](Pixel p) {
            return ref::transform(ref::transform(ref::normalized(p), {1, 0.5, 1, 0.75}, {0, 0.0625, 0, 0}),
                                  {0.75, 1, 0.5, alpha}, {0.0625, 0, 0.125, 0});
        };
        compare_reference(gpu, "colored vector mask alpha " + std::to_string(alpha), list, 10, 6, [&](ref::Point p) {
            if (ref::Rect{1, 1, 6, 4}.contains(p)) return ref::composite(inherited(palette), {});
            if (ref::Rect{8, 0, 1, 1}.contains(p)) return ref::composite(inherited(green), {});
            return ref::Rgba{};
        });
    }
}

void test_reference_lut(SdlGpuRenderer& gpu) {
    std::array<std::uint8_t, 256> shared{}, red_curve{}, green_curve{}, blue_curve{}, alpha{};
    for (unsigned i = 0; i < 256; ++i) {
        shared[i] = static_cast<std::uint8_t>(255 - i);
        red_curve[i] = static_cast<std::uint8_t>(i / 2);
        green_curve[i] = static_cast<std::uint8_t>(100 + i / 2);
        blue_curve[i] = static_cast<std::uint8_t>((i + 96) % 256);
        alpha[i] = static_cast<std::uint8_t>(180 + i / 4);
    }
    const std::array<Pixel, 4> inputs{{{21, 111, 230, 128}, {253, 67, 14, 69},
                                       {89, 150, 49, 222}, {13, 14, 15, 16}}};
    FilterSpec filter;
    filter.kind = FilterKind::LookupTable;
    filter.raw_type = 103;
    const auto check = [&](std::string_view label, auto lookup, bool stacked = false) {
        DrawList list;
        if (stacked) {
            FilterSpec previous;
            previous.kind = FilterKind::LookupTable;
            previous.lut_mode = 1;
            previous.lut_data.assign(shared.begin(), shared.end());
            list.push_filter(previous);
        }
        list.push_filter(filter);
        for (unsigned x = 0; x < inputs.size(); ++x) list.draw_shape(quad({static_cast<float>(x), 0, 1, 1}, inputs[x]));
        list.pop_filter();
        if (stacked) list.pop_filter();
        compare_reference(gpu, label, list, static_cast<unsigned>(inputs.size()), 1, [&](ref::Point p) {
            auto in = ref::normalized(inputs[static_cast<std::size_t>(p.x)]);
            if (stacked) in = ref::shared_rgb_lookup(in, shared);
            return ref::composite(lookup(in), {});
        });
    };
    constexpr auto identity = [](ref::Rgba in) { return in; };
    check("LUT mode 0 disabled", identity);
    filter.lut_mode = 1;
    filter.lut_data.assign(shared.begin(), shared.end());
    check("LUT mode 1 shared RGB", [&](ref::Rgba in) { return ref::shared_rgb_lookup(in, shared); });
    filter.lut_mode = 2;
    filter.lut_data.clear();
    check("LUT mode 2 with no selected channels", identity);
    check("LUT mode 2 empty selection preserves earlier LUT", identity, true);
    filter.lut_channel_flags = 0x2A;
    for (const auto* table : {&shared, &green_curve, &alpha})
        filter.lut_data.insert(filter.lut_data.end(), table->begin(), table->end());
    check("LUT mode 2 shared RGB with green and alpha overrides", [&](ref::Rgba in) {
        return ref::lookup(in, {shared, green_curve, shared, alpha});
    });
    filter.lut_channel_flags = 0x3C;
    filter.lut_data.clear();
    for (const auto* table : {&red_curve, &green_curve, &blue_curve, &alpha})
        filter.lut_data.insert(filter.lut_data.end(), table->begin(), table->end());
    check("LUT mode 2 independent RGBA after shared RGB", [&](ref::Rgba in) {
        return ref::lookup(in, {red_curve, green_curve, blue_curve, alpha});
    }, true);
}

void test_reference_color_effects(SdlGpuRenderer& gpu) {
    constexpr ref::Matrix coefficients{{{0, 0.75, 0, 0.25}, {0.375, 0, 0.25, 0},
                                         {0, 0, 0.5, 0}, {0.25, 0, 0, 0.5}}};
    constexpr ref::Rgba bias{0.125, 0, -0.0625, 0.125};
    constexpr Pixel base{220, 120, 60, 160};
    FilterSpec matrix;
    matrix.kind = FilterKind::ColorMatrix;
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t col = 0; col < 4; ++col)
            matrix.color_matrix[row * 5 + col] = static_cast<float>(coefficients[row][col]);
        matrix.color_matrix[row * 5 + 4] = static_cast<float>(bias[row]);
    }

    format::Ap2Movie movie;
    place(movie, 1, "color_matrix_shape", 1);
    gpu.bind_shape("color_matrix_shape", rectangle({0, 0, 7, 3}, base));
    stage::Stage stage(Dialect::ap2_modern());
    if (!load_stage(stage, movie)) return;
    auto* root = stage.clip(stage.root());
    auto* child = root->children.at(1).get();
    root->hsv_shift.hue = 75;
    child->hsv_shift.hue = -15;
    child->hsv_shift.sat = -25;
    root->hsv_shift.val = -30;
    child->color.mul = {0.75f, 1, 0.5f, 0.875f};
    child->color.add = {0, 0.0625f, 0, 0.125f};
    for (const bool rgba : {false, true}) {
        matrix.color_matrix_mode = rgba ? ColorMatrixMode::Rgba4x5 : ColorMatrixMode::Rgb3x3;
        child->filters = {matrix};
        DrawList list;
        stage.emit_draw_list(list);
        const auto transformed = ref::transform(ref::normalized(base), {0.75, 1, 0.5, 0.875}, {0, 0.0625, 0, 0.125});
        const auto shifted = ref::hsv(transformed, 60, -25, -30);
        const auto expected = ref::composite(ref::matrix(shifted, coefficients, bias, rgba), {});
        compare_reference(gpu, rgba ? "HSL inheritance and RGBA 4x5" : "HSL inheritance and RGB 3x3",
                          list, 7, 3, [&](ref::Point) { return expected; });
    }
}

void test_reference_textured_vertex_colors(SdlGpuRenderer& gpu) {

    constexpr Pixel left{240, 30, 100, 192}, right{10, 180, 220, 110};
    constexpr std::array<Pixel, 4> texels{left, left, right, right};
    constexpr std::array corners{Pixel{255, 60, 240, 255}, Pixel{75, 220, 170, 81},
                                 Pixel{130, 23, 255, 192}, Pixel{23, 200, 93, 128}};
    std::array<std::uint8_t, 16> bytes{};
    for (std::size_t i = 0; i < texels.size(); ++i)
        std::copy(texels[i].begin(), texels[i].end(), bytes.data() + i * 4);
    const auto texture = gpu.upload_texture(4, 1, bytes, {false, true, false});
    if (!texture.ok()) {
        std::cerr << texture.error.message << '\n';
        ++failures;
        return;
    }
    DrawList list;
    auto symbols = std::make_shared<SymbolTable>();
    const auto id = symbols->intern("vertex_color_quad");
    list.set_symbols(std::move(symbols));
    auto geo = rectangle({0, 0, 8, 6}, white);
    geo.uvs = {{0.25f, 0}, {1.25f, 0}, {1.25f, 1}, {0.25f, 1}};
    for (const auto p : corners) geo.colors.push_back(color(p));
    geo.primitives[0].draw_flags = 0x07;
    gpu.bind_shape("vertex_color_quad", std::move(geo));
    auto draw = quad({0, 0, 8, 6}, {255, 204, 153, 204});
    draw.shape_ref_id = id;
    draw.texture_id = *texture.value;
    draw.transform.tx = -2;
    draw.transform.ty = 3;
    list.draw_shape(draw);

    constexpr std::array<ref::Point, 4> vertices{{{-2, 3}, {6, 3}, {6, 9}, {-2, 9}}};
    const ref::Texture sampler{texels, 4, 1, true};
    compare_reference(gpu, "GE2D interpolated RGBA, linear repeat and atlas gutters", list, 32, 24,
                      [&](ref::Point p) {
        const bool upper = p.y - 3 <= (p.x + 2) * 0.75;
        const unsigned b = upper ? 1u : 2u, c = upper ? 2u : 3u;
        const auto weights = ref::barycentric(p, {vertices[0], vertices[b], vertices[c]});
        const auto interpolated = ref::interpolate(weights, {ref::normalized(corners[0]),
                                                             ref::normalized(corners[b]),
                                                             ref::normalized(corners[c])});
        const auto texel = sampler.sample_linear({0.25 + (p.x + 2) / 8, 0.5});
        const auto tinted = ref::transform(ref::transform(texel, interpolated), {1, 0.8, 0.6, 0.8});
        return ref::composite(tinted, {});
    }, {color(clear), Rect{-2, 3, 8, 6}});
}

void test_reference_blends_and_scissors(SdlGpuRenderer& gpu) {
    constexpr Pixel destination{68, 50, 96, 160}, source{122, 231, 72, 130};
    constexpr std::array<std::pair<unsigned, ref::Blend>, 9> pairs{{
        {0, ref::Blend::Normal}, {8, ref::Blend::Add}, {9, ref::Blend::Subtract},
        {3, ref::Blend::Multiply}, {4, ref::Blend::Screen}, {5, ref::Blend::Lighten},
        {6, ref::Blend::Darken}, {13, ref::Blend::Overlay}, {75, ref::Blend::Exclusion},
    }};
    const auto backdrop = ref::normalized(destination);
    for (const auto& [mode, formula] : pairs) {
        format::Ap2Movie movie;
        place(movie, 1, "clipped_blend", 1);
        place(movie, 2, "after_child_clip", 2);
        gpu.bind_shape("clipped_blend", rectangle({0, 0, 8, 8}, source));
        gpu.bind_shape("after_child_clip", rectangle({0, 4, 8, 1}, blue));
        stage::Stage stage(Dialect::ap2_legacy());
        if (!load_stage(stage, movie)) return;
        const auto root = stage.root();
        auto* clip = stage.clip(root)->children.at(1).get();
        clip->transform.tx = 1;
        clip->raw_blend = static_cast<std::uint8_t>(mode);
        stage.set_rect_mask(root, 1.5f, 6.5f, 0.5f, 5.5f);
        stage.set_rect_mask(clip->handle, -0.5f, 4.5f, 1.5f, 3.5f);
        DrawList list;
        stage.emit_draw_list(list);

        list.draw_shape(quad({0, 6, 8, 1}, green));
        compare_reference(gpu, "nested scissor blend " + std::to_string(static_cast<unsigned>(mode)),
                          list, 8, 7, [&](ref::Point p) {
            if (p.y >= 6) return ref::normalized(green);
            if (!ref::Rect{1.5, 0.5, 5, 5}.contains(p)) return backdrop;
            if (p.y >= 4 && p.y < 5) return ref::normalized(blue);
            if (ref::Rect{0.5, 1.5, 5, 2}.contains(p))
                return ref::composite(ref::normalized(source), backdrop, formula);
            return backdrop;
        }, {color(destination), {}});
    }
}

void expect_count(std::string_view label, std::uint32_t actual, std::uint32_t expected) {
    if (actual != expected) {
        std::cerr << label << ": expected " << expected << ", got " << actual << '\n';
        ++failures;
    }
}

void test_render_stats(SdlGpuRenderer& gpu) {
    const RenderOptions options{color(clear), {}};
    const std::vector<Vec2> triangle{{0, 0}, {4, 0}, {0, 4}};
    const std::vector<std::uint16_t> indices{0, 1, 2};
    RenderStats stats;
    const auto submit = [&](const DrawList& list, unsigned width = 4, unsigned height = 4) {
        stats = RenderStats{};
        auto result = gpu.render_to_rgba8(list, width, height, options, &stats);
        if (!result.ok()) {
            std::cerr << result.error.message << '\n';
            ++failures;
        }
        return result;
    };

    DrawList list;
    list.draw_shape(quad({0, 0, 1, 1}, red));
    if (submit(list).ok()) {
        expect_count("clean commands", stats.commands, 1);
        expect_count("clean shapes", stats.draw_shapes, 1);
        expect_count("clean draw calls", stats.draw_calls, 1);
        expect_count("clean triangles", stats.triangles, 2);
        expect_count("clean dropped", stats.dropped_total(), 0);
        expect_count("clean aborted", stats.aborted, 0);
    }

    FilterSpec hue;
    hue.kind = FilterKind::Hsv;
    list.clear();
    list.push_mask(PushMaskCmd{});
    list.draw_vector_mask(DrawVectorMaskCmd{}, triangle, indices);
    list.activate_mask();
    list.push_blend_layer(PushBlendLayerCmd{BlendMode::Additive, 8});
    list.push_filter(hue);
    list.draw_shape(quad({0, 0, 1, 1}, red));
    list.pop_filter();
    list.pop_blend_layer();
    list.deactivate_mask();
    list.pop_mask();
    const auto masked = submit(list);
    if (masked.ok()) {
        expect_count("scope commands", stats.commands, 10);
        expect_count("scope vector masks", stats.vector_masks, 1);
        expect_count("scope mask scopes", stats.mask_scopes, 1);
        expect_count("scope blend layers", stats.blend_layers, 1);
        expect_count("scope filters", stats.filters, 1);
        expect_count("scope draw calls", stats.draw_calls, 3);
        expect_count("scope mask draw calls", stats.mask_draw_calls, 2);
        expect_count("scope triangles", stats.triangles, 4);
        expect_count("scope dropped", stats.dropped_total(), 0);
        expect_pixel("mask scope keeps the covered pixel", *masked.value, 4, 0, 0, red);
    }

    const auto one_drop = [&](std::string_view label, std::uint32_t RenderStats::*counter, auto&& build,
                              unsigned width = 4, unsigned height = 4) {
        DrawList faulted;
        build(faulted);
        if (!submit(faulted, width, height).ok()) return;
        expect_count(label, stats.*counter, 1);
        expect_count("sibling drops", stats.dropped_total() - stats.*counter, 0);
        expect_count("not aborted", stats.aborted, 0);
    };
    one_drop("missing texture", &RenderStats::dropped_missing_texture, [](DrawList& l) {
        auto draw = quad({0, 0, 1, 1}, red);
        draw.texture_id = 999;
        l.draw_shape(draw);
    });
    one_drop("zero quad", &RenderStats::dropped_invalid_quad, [](DrawList& l) {
        l.draw_shape(quad({0, 0, 0, 0}, red));
    });
    one_drop("unsupported blend", &RenderStats::dropped_unsupported_blend, [](DrawList& l) {
        l.draw_shape(quad({0, 0, 1, 1}, red, BlendMode::Difference));
    });
    one_drop("unsupported filter", &RenderStats::dropped_unsupported_filter, [](DrawList& l) {
        FilterSpec glow;
        glow.kind = FilterKind::Glow;
        l.push_filter(glow);
        l.pop_filter();
    });
    one_drop("invalid lut", &RenderStats::dropped_invalid_lut, [](DrawList& l) {
        FilterSpec lut;
        lut.kind = FilterKind::LookupTable;
        lut.lut_mode = 1;
        l.push_filter(lut);
        l.pop_filter();
    });
    one_drop("truncated channel LUT", &RenderStats::dropped_invalid_lut, [](DrawList& l) {
        FilterSpec lut;
        lut.kind = FilterKind::LookupTable;
        lut.lut_mode = 2;
        lut.lut_channel_flags = 0x22;
        lut.lut_data.resize(511);
        l.push_filter(lut);
        l.pop_filter();
    });
    one_drop("mask indices", &RenderStats::dropped_bad_indices, [&](DrawList& l) {
        const std::vector<Vec2> two{{0, 0}, {4, 0}};
        l.draw_vector_mask(DrawVectorMaskCmd{}, two, indices);
    });
    one_drop("partial triangle", &RenderStats::dropped_no_triangles, [&](DrawList& l) {
        const std::vector<std::uint16_t> partial{0, 1};
        l.draw_vector_mask(DrawVectorMaskCmd{}, triangle, partial);
    });
    one_drop("empty scissor", &RenderStats::dropped_empty_scissor, [](DrawList& l) {
        l.set_rect_clip(SetRectClipCmd{Rect{3, 3, 1, 1}});
        l.draw_shape(quad({0, 0, 1, 1}, red));
    }, 2, 2);
    {

        DrawList layered;
        layered.draw_shape(quad({0, 0, 1, 1}, red, BlendMode::Layer));
        if (submit(layered).ok()) expect_count("layer blend dropped", stats.dropped_total(), 0);
    }

    const auto ge2d_drop = [&](std::string_view label, std::uint32_t RenderStats::*counter,
                               format::Ge2dPrimitive primitive) {
        DrawList faulted;
        const std::string name(label);
        format::Ge2dShape geometry = rectangle({0, 0, 1, 1}, red);
        geometry.primitives.push_back(std::move(primitive));
        gpu.bind_shape(name, std::move(geometry));
        auto table = std::make_shared<SymbolTable>();
        DrawShapeCmd draw;
        draw.shape_ref_id = table->intern(name);
        faulted.set_symbols(std::move(table));
        faulted.draw_shape(draw);
        if (!submit(faulted).ok()) return;
        expect_count(label, stats.*counter, 1);
        expect_count("ge2d sibling drops", stats.dropped_total() - stats.*counter, 0);
        expect_count("ge2d healthy draw call", stats.draw_calls, 1);
    };
    {
        format::Ge2dPrimitive hidden;
        hidden.kind = 4;
        hidden.draw_flags = 0x8;
        ge2d_drop("ge2d hidden primitive", &RenderStats::dropped_unsupported_primitive, std::move(hidden));
    }
    {
        format::Ge2dPrimitive bad;
        bad.kind = 4;
        bad.draw_flags = 9;
        bad.indices = {0, 1, 9};
        ge2d_drop("ge2d bad index", &RenderStats::dropped_bad_indices, std::move(bad));
    }
    {
        format::Ge2dPrimitive untextured;
        untextured.kind = 4;
        untextured.draw_flags = 0xB;
        ge2d_drop("ge2d missing texture", &RenderStats::dropped_missing_texture, std::move(untextured));
    }

    {
        DrawList hollow;
        hollow.push_mask(PushMaskCmd{});
        hollow.activate_mask();
        hollow.draw_shape(quad({0, 0, 1, 1}, red));
        hollow.deactivate_mask();
        hollow.pop_mask();
        const auto clipped = submit(hollow);
        if (clipped.ok()) {
            expect_count("empty mask", stats.dropped_empty_mask, 1);
            expect_count("empty mask dropped", stats.dropped_total(), 1);
            expect_count("empty mask draw calls", stats.draw_calls, 1);
            expect_pixel("empty mask clips everything", *clipped.value, 4, 0, 0, clear);
        }
    }

    {
        DrawList broken;
        broken.activate_mask();
        stats.aborted = 7;
        const auto rejected = gpu.render_to_rgba8(broken, 2, 2, options, &stats);
        if (rejected.ok() || stats.aborted != 1) {
            std::cerr << "an unbalanced mask must abort the submission\n";
            ++failures;
        }
        stats.aborted = 7;
        (void)gpu.render_to_rgba8(list, 0, 0, options, &stats);
        expect_count("early failure zeroes stats", stats.aborted, 0);
    }
}

}

int main() {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << SDL_GetError() << '\n';
        return EXIT_FAILURE;
    }
    struct Quit { ~Quit() { SDL_Quit(); } } quit;
    const auto gpu = SdlGpuRenderer::create();
    if (!gpu.ok()) {
        std::cerr << gpu.error.message << '\n';
        return EXIT_FAILURE;
    }
    auto& renderer = **gpu.value;
    std::cout << "SDL GPU driver: " << SDL_GetGPUDeviceDriver(renderer.device()) << '\n';
    test_pixel_centers(renderer);
    test_blends(renderer);
    test_filters(renderer);
    test_nested_masks(renderer);
    test_transparent_masker_still_masks(renderer);
    test_preserved_blend_layer(renderer);
    test_empty_mask_and_hsv_restore(renderer);
    test_concave_vectors_and_texture_upload(renderer);
    test_ge2d_uv_and_perspective(renderer);
    test_projected_rect_clip(renderer);
    test_reference_vector_masks(renderer);
    test_reference_colored_mask(renderer);
    test_reference_lut(renderer);
    test_reference_color_effects(renderer);
    test_reference_textured_vertex_colors(renderer);
    test_reference_blends_and_scissors(renderer);
    test_render_stats(renderer);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
