#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "libafp/core/dialect.hpp"
#include "libafp/symbol_table.hpp"
#include "libafp/types.hpp"

namespace afp::stage {
class ClipInstance;
class Stage;
}

namespace afp::render {

enum class BlendMode : std::uint16_t {
    Normal = 0,
    NormalSwf1 = 1,
    Layer = 2,
    Multiply = 3,
    Screen = 4,
    Lighten = 5,
    Darken = 6,
    Difference = 7,
    Additive = 8,
    Subtractive = 9,
    Invert = 10,
    Alpha = 11,
    Erase = 12,
    Overlay = 13,
    HardLight = 14,
    SubtractiveExt70 = 70,
    ExclusionExt75 = 75,
    AdditiveExt79 = 79,

    Custom = 0xFFFF,
};

[[nodiscard]] constexpr bool is_valid_wire_blend_id(std::uint8_t raw_id) noexcept {
    return (raw_id <= 14u) || (raw_id >= 53u && raw_id <= 86u);
}

[[nodiscard]] constexpr BlendMode resolve_blend_mode(
    std::uint8_t raw_id,
    const Dialect& dialect) noexcept {
    switch (raw_id) {
        case 0: return BlendMode::Normal;
        case 1: return BlendMode::NormalSwf1;
        case 2: return BlendMode::Layer;
        case 3: return BlendMode::Multiply;
        case 4:
            return dialect.blend4_behavior == Blend4Behavior::Additive
                       ? BlendMode::Additive
                       : BlendMode::Screen;
        case 5: return BlendMode::Lighten;
        case 6: return BlendMode::Darken;
        case 7: return BlendMode::Difference;
        case 8: return BlendMode::Additive;
        case 9: return BlendMode::Subtractive;
        case 10: return BlendMode::Invert;
        case 11: return BlendMode::Alpha;
        case 12: return BlendMode::Erase;
        case 13: return BlendMode::Overlay;
        case 14: return BlendMode::HardLight;
        case 70: return BlendMode::Subtractive;
        case 75: return BlendMode::ExclusionExt75;
        case 79: return BlendMode::Additive;
        default: return BlendMode::Custom;
    }
}

[[nodiscard]] constexpr bool blend_preserves_previous(
    std::uint8_t raw_id,
    const Dialect& dialect) noexcept {
    return resolve_blend_mode(raw_id, dialect) == BlendMode::Custom;
}

enum class FilterKind : std::uint8_t {
    DropShadow = 0,
    Blur = 1,
    Glow = 2,
    Bevel = 3,
    GradientGlow = 4,
    ColorMatrix = 6,
    GradientBevel = 7,
    Hsv = 100,
    HsvMono = 101,
    Custom2Param = 102,
    LookupTable = 103,
    Unknown = 255,
};

struct GradientStop {
    Color4 color;
    std::uint8_t ratio = 0;
};

struct FilterSpec {
    FilterKind kind = FilterKind::Unknown;
    std::uint8_t raw_type = 0;
    std::uint8_t flag_a = 0;
    std::uint8_t flag_b = 0;

    Color4 primary_color{};
    Color4 secondary_color{};
    float blur_x = 0.0f;
    float blur_y = 0.0f;
    float angle = 0.0f;
    float distance = 0.0f;
    float strength = 0.0f;
    std::uint8_t quality = 0;
    std::uint8_t flags_byte = 0;

    std::array<float, 20> color_matrix{
        1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
    };

    ColorMatrixMode color_matrix_mode = ColorMatrixMode::Rgb3x3;

    float hsv_hue = 0.0f;
    float hsv_saturation = 0.0f;
    float hsv_value = 0.0f;

    std::vector<GradientStop> gradient_stops;

    std::int8_t lut_mode = 0;
    std::uint8_t lut_channel_flags = 0;
    std::vector<std::uint8_t> lut_data;
};

struct PushBlendLayerCmd {
    BlendMode blend = BlendMode::Normal;
    std::uint8_t raw_blend_id = 0;
    ColorTransform color = ColorTransform::identity();
    bool isolated = false;
};

struct PopBlendLayerCmd {};

struct PushMaskCmd {
    std::uint16_t clip_depth = 0;
    bool alpha_mask = false;
};

struct ActivateMaskCmd {};
struct DeactivateMaskCmd {};
struct PopMaskCmd {};

struct PushFilterCmd {
    FilterSpec filter;
};

struct PopFilterCmd {};

struct TextSpan {
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
};

struct DrawShapeCmd {
    std::uint64_t shape_id = 0;
    std::uint64_t texture_id = 0;
    Rect src_uv{0.0f, 0.0f, 1.0f, 1.0f};
    Rect dst_local{0.0f, 0.0f, 0.0f, 0.0f};
    Mat2x3 transform = Mat2x3::identity();
    ColorTransform color = ColorTransform::identity();
    BlendMode blend = BlendMode::Normal;
    std::uint8_t raw_blend_id = 0;

    bool use_3d = false;
    Mat4 transform_3d = Mat4::identity();

    SymbolId shape_ref_id = 0;
    SymbolId texture_name_id = 0;
    TextSpan text_span{};
    Ge2dUvRemapBehavior ge2d_uv_remap = Ge2dUvRemapBehavior::Noop;
};

struct DrawVectorMaskCmd {
    std::uint32_t slot_index = 0;
    bool colored = false;
    Color4 color{};
    std::vector<Vec2> vertices;
    std::vector<std::uint16_t> indices;
    Mat2x3 transform = Mat2x3::identity();
    bool use_3d = false;
    Mat4 transform_3d = Mat4::identity();
};

struct SetRectClipCmd {

    std::optional<Rect> local_rect;
    Mat2x3 transform = Mat2x3::identity();
};

using DrawCommand = std::variant<
    PushBlendLayerCmd,
    PopBlendLayerCmd,
    PushMaskCmd,
    ActivateMaskCmd,
    DeactivateMaskCmd,
    PopMaskCmd,
    PushFilterCmd,
    PopFilterCmd,
    DrawShapeCmd,
    DrawVectorMaskCmd,
    SetRectClipCmd>;

class DrawList {
public:
    DrawList() = default;
    DrawList(const DrawList&) = default;
    DrawList& operator=(const DrawList& other);
    DrawList(DrawList&& other) noexcept;
    DrawList& operator=(DrawList&& other) noexcept;

    void clear() noexcept;

    void set_symbols(std::shared_ptr<const SymbolTable> symbols) noexcept { symbols_ = std::move(symbols); }
    [[nodiscard]] TextSpan append_text(std::string_view text);
    [[nodiscard]] std::string_view shape_reference(const DrawShapeCmd& cmd) const noexcept;
    [[nodiscard]] std::string_view texture_name(const DrawShapeCmd& cmd) const noexcept;
    [[nodiscard]] std::string_view text(const DrawShapeCmd& cmd) const noexcept;

    void push_command(DrawCommand cmd);
    void push_blend_layer(const PushBlendLayerCmd& cmd);
    void pop_blend_layer();
    void push_mask(const PushMaskCmd& cmd);
    void activate_mask();
    void deactivate_mask();
    void pop_mask();
    void push_filter(const PushFilterCmd& cmd);
    void push_filter(const FilterSpec& filter);
    void pop_filter();
    void draw_shape(const DrawShapeCmd& cmd);
    void draw_vector_mask(const DrawVectorMaskCmd& cmd);
    void draw_vector_mask(DrawVectorMaskCmd cmd, std::span<const Vec2> vertices,
                          std::span<const std::uint16_t> indices);
    void set_rect_clip(const SetRectClipCmd& cmd);

    [[nodiscard]] const std::vector<DrawCommand>& commands() const noexcept { return commands_; }
    [[nodiscard]] std::size_t size() const noexcept { return commands_.size(); }
    [[nodiscard]] bool empty() const noexcept { return commands_.empty(); }

private:
    friend class stage::Stage;
    std::vector<DrawCommand> commands_;
    std::shared_ptr<const SymbolTable> symbols_;
    std::string text_arena_;

    std::vector<PushFilterCmd> filters_;
    std::vector<DrawVectorMaskCmd> vector_masks_;
    std::size_t filter_count_ = 0;
    std::size_t vector_mask_count_ = 0;
    std::vector<const stage::ClipInstance*> mask_scratch_;
};

}
