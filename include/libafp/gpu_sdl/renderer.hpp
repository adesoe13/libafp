#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include <SDL3/SDL_gpu.h>

#include "libafp/format/ge2d.hpp"
#include "libafp/render/draw_list.hpp"

namespace afp::gpu_sdl {

struct SamplerSettings {
    bool nearest = false;
    bool repeat_u = false;
    bool repeat_v = false;
};

struct TextureRegion {
    std::uint64_t texture_id = 0;
    Rect uv{0, 0, 1, 1};
    Vec2 size;
};

struct RenderOptions {
    Color4 clear{0, 0, 0, 0};

    std::optional<Rect> logical_bounds;
};

struct RenderStats {

    std::uint32_t commands = 0;
    std::uint32_t draw_shapes = 0;
    std::uint32_t vector_masks = 0;
    std::uint32_t mask_scopes = 0;
    std::uint32_t blend_layers = 0;
    std::uint32_t filters = 0;
    std::uint32_t rect_clips = 0;

    std::uint32_t draw_calls = 0;
    std::uint32_t mask_draw_calls = 0;
    std::uint32_t triangles = 0;

    std::uint32_t dropped_missing_texture = 0;
    std::uint32_t dropped_unsupported_blend = 0;
    std::uint32_t dropped_unsupported_filter = 0;
    std::uint32_t dropped_invalid_lut = 0;
    std::uint32_t dropped_bad_indices = 0;
    std::uint32_t dropped_empty_mask = 0;
    std::uint32_t dropped_invalid_quad = 0;
    std::uint32_t dropped_empty_scissor = 0;
    std::uint32_t dropped_no_triangles = 0;
    std::uint32_t dropped_unsupported_primitive = 0;

    std::uint32_t aborted = 0;

    [[nodiscard]] constexpr std::uint32_t dropped_total() const noexcept {
        return dropped_missing_texture + dropped_unsupported_blend + dropped_unsupported_filter +
               dropped_invalid_lut + dropped_bad_indices + dropped_empty_mask + dropped_invalid_quad +
               dropped_empty_scissor + dropped_no_triangles + dropped_unsupported_primitive;
    }
};

class SdlGpuRenderer {
public:

    [[nodiscard]] static Result<std::unique_ptr<SdlGpuRenderer>> create(bool debug = false,
                                                                       const char* driver = nullptr);
    ~SdlGpuRenderer();

    SdlGpuRenderer(const SdlGpuRenderer&) = delete;
    SdlGpuRenderer& operator=(const SdlGpuRenderer&) = delete;

    [[nodiscard]] SDL_GPUDevice* device() const noexcept;
    [[nodiscard]] Result<std::uint64_t> upload_texture(
        std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba,
        SamplerSettings sampler = {});
    void release_texture(std::uint64_t id);

    void bind_region(std::string name, TextureRegion region);
    void bind_shape(std::string name, format::Ge2dShape shape, std::optional<Dialect> dialect = {});
    void clear_bindings();

    [[nodiscard]] Result<std::vector<std::uint8_t>> render_to_rgba8(
        const render::DrawList& list, std::uint32_t width, std::uint32_t height,
        const RenderOptions& options = {}, RenderStats* stats = nullptr);

    [[nodiscard]] Error render_to_window(const render::DrawList& list, SDL_Window* window,
                                         const RenderOptions& options = {}, RenderStats* stats = nullptr);

private:
    struct Impl;
    explicit SdlGpuRenderer(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}
