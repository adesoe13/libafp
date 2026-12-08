#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "libafp/core/dialect.hpp"
#include "libafp/format/binary_reader.hpp"
#include "libafp/format/bytecode.hpp"
#include "libafp/render/draw_list.hpp"
#include "libafp/types.hpp"

namespace afp::format {

struct Ap2Header {
    std::uint8_t container_version = 0;
    std::uint32_t total_length = 0;
    std::uint16_t data_version = 0;
    std::uint16_t name_ref = 0;
    std::string exported_name;
    std::uint32_t flags = 0;
    std::array<std::uint16_t, 4> rect_lrtb{0, 0, 0, 0};
    float fps = 60.0f;
    bool has_bg_color = false;
    Color4 bg_color{};
    std::uint16_t export_count = 0;
    std::int16_t import_group_count = 0;
    std::uint32_t root_container_offset = 0;
    std::uint32_t exports_offset = 0;
    std::uint32_t imports_offset = 0;
    std::uint32_t string_table_offset = 0;
    std::uint32_t string_table_size = 0;
    std::optional<std::uint32_t> init_table_offset;
};

struct Ap2Export {
    std::uint16_t tag_id = 0;
    std::uint16_t name_ref = 0;
    std::string name;
};

struct Ap2Import {
    std::string source_swf;
    std::uint16_t local_tag_id = 0;
    std::uint16_t name_ref = 0;
    std::string name;
};

struct Ap2Initializer {
    std::uint16_t tag_id = 0;
    std::uint16_t frame = 0;
    std::uint32_t bytecode_offset = 0;
    std::uint32_t bytecode_length = 0;
    std::optional<BytecodeProgram> bytecode;
};

struct Ap2Frame {
    std::uint32_t start_tag = 0;
    std::uint32_t tag_count = 0;
};

struct Ap2Label {
    std::uint16_t frame = 0;
    std::uint16_t name_ref = 0;
    std::string name;
};

struct Ap2FilterRecord {
    std::uint8_t raw_type = 0;
    std::uint8_t effective_type = 0;
    bool is_hybrid_color_matrix_hsv = false;
    render::FilterSpec spec;
    std::vector<std::byte> raw_bytes;
};

struct Ap2VectorMaskContour {
    std::uint8_t slot = 0;
    std::uint16_t vertex_flags = 0;
    std::int16_t vertex_count = 0;
    bool coords_32bit = false;
    bool has_bezier_handles = false;
    std::vector<Vec2> anchors;
    std::vector<Vec2> tangent_in;
    std::vector<Vec2> tangent_out;
};

struct Ap2ColoredVectorMask {
    std::uint32_t sub_flags = 0;
    std::uint32_t geometry_bitmask = 0;
    std::vector<Ap2VectorMaskContour> contours;
    std::uint32_t palette_bitmask = 0;
    std::vector<std::pair<std::uint8_t, Color4>> palette;
    std::vector<std::uint8_t> slot_color_indices;
};

struct Ap2ClipEvent {
    std::uint32_t trigger_bits = 0;
    std::uint8_t keycode = 0;
    std::optional<BytecodeProgram> bytecode;
};

struct Ap2HslShift {
    std::int16_t hue = 0;
    std::int8_t saturation = 0;
    std::int8_t value = 0;
    bool mono = false;
};

struct Ap2ImagePlacement {
    bool is_u32_src = false;
    std::uint32_t src_id = 0;
    std::int16_t uv_x = 0;
    std::int16_t uv_y = 0;
};

struct Ap2PlaceObjectTag {
    std::uint32_t flags1 = 0;
    std::uint32_t flags2 = 0;
    std::uint64_t combined_flags = 0;
    std::uint16_t depth = 0;
    std::uint16_t object_id = 0;

    bool is_update = false;
    bool apply_transform = false;
    bool apply_color = false;
    bool enable_3d = false;
    bool pes_flag_0x200000 = false;

    std::optional<std::uint16_t> src_tag_id;
    std::optional<std::uint16_t> label_or_ratio;
    std::optional<std::uint16_t> name_ref;
    std::string name;
    std::optional<std::uint16_t> clip_depth;
    std::optional<std::uint8_t> blend;

    Mat2x3 transform_2d = Mat2x3::identity();
    bool has_3x3_matrix = false;
    std::array<float, 9> matrix_3x3{
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 1.0f,
    };
    std::optional<float> tz;

    ColorTransform color = ColorTransform::identity();
    bool has_color_mul = false;
    bool has_color_add = false;

    std::vector<Ap2ClipEvent> events;
    std::vector<Ap2FilterRecord> filters;

    bool has_rotation_origin = false;
    std::array<float, 3> rotation_origin{0.0f, 0.0f, 0.0f};
    std::optional<std::uint32_t> dummy_class_id;
    std::optional<std::uint16_t> class_name_or_unk;
    std::optional<Ap2HslShift> hsl_shift;

    std::optional<std::uint32_t> discarded_flags2_0x4_mask;
    std::optional<std::uint32_t> vector_mask_bitmask;
    std::vector<Ap2VectorMaskContour> vector_mask;
    std::optional<Ap2ColoredVectorMask> colored_vector_mask;
    std::optional<Ap2ImagePlacement> image_placement;

    std::uint64_t unhandled_flags = 0;
};

struct Ap2RemoveObjectTag {
    std::uint16_t object_id = 0;
    std::uint16_t depth = 0;
};

struct Ap2ShapeTag {
    std::uint16_t unknown = 0;
    std::uint16_t shape_id = 0;
    std::string shape_reference;
};

struct Ap2ImageTag {
    std::uint32_t flags = 0;
    std::uint16_t image_id = 0;
    std::uint16_t name_ref = 0;
    std::string name;
};

struct Ap2DefineFontTag {
    std::uint16_t unknown = 0;
    std::uint16_t font_id = 0;
    std::uint16_t font_name_ref = 0;
    std::uint16_t xml_prefix_ref = 0;
    std::string font_name;
    std::string xml_prefix;
    std::vector<std::uint16_t> text_indexes;
    std::vector<std::uint16_t> heights;
};

struct Ap2TextGlyph {
    std::uint16_t glyph_index = 0;
    float advance_px = 0.0f;
};

struct Ap2TextLine {
    std::uint32_t chunk_flags = 0;
    std::optional<std::uint16_t> font_tag;
    std::uint16_t font_height = 0;
    float x = 0.0f;
    float y = 0.0f;
    Color4 color{};
    std::vector<Ap2TextGlyph> glyphs;
};

struct Ap2DefineTextTag {
    std::uint16_t flags = 0;
    std::uint16_t text_id = 0;
    std::vector<Ap2TextLine> lines;
};

struct Ap2DefineEditTextTag {
    std::uint32_t flags = 0;
    std::uint16_t edit_text_id = 0;
    std::uint16_t font_tag_id = 0;
    std::uint16_t font_height = 0;
    std::string aux_string;
    std::array<std::uint16_t, 4> unk_fields{};
    Color4 color{};
    std::array<float, 4> rect_lrtb{0.0f, 0.0f, 0.0f, 0.0f};
    std::string variable_name;
    std::optional<std::string> default_text;
};

struct Ap2ButtonStateRecord {
    std::uint32_t status_bitmask = 0;
    std::uint16_t depth = 0;
    std::uint16_t src_tag_id = 0;
    std::optional<std::uint8_t> blend;
    Mat2x3 transform = Mat2x3::identity();
    ColorTransform color = ColorTransform::identity();
};

struct Ap2DefineButtonTag {
    std::uint16_t flags = 0;
    std::uint16_t button_id = 0;
    std::uint16_t source_tags_count = 0;
    std::uint16_t bytecode_count = 0;
    std::vector<Ap2ButtonStateRecord> states;
};

struct Ap2DefineMorphShapeTag {
    std::uint16_t shape_id = 0;
    std::uint16_t count1 = 0;
    std::uint16_t count2 = 0;
    std::uint16_t contour_count = 0;
};

struct Ap2PlaceCameraTag {
    std::uint16_t flags = 0;
    std::uint16_t camera_id = 0;
    std::optional<std::array<float, 3>> center;
    std::optional<float> focal_length;
};

struct Ap2DoActionTag {
    BytecodeProgram bytecode;
};

struct Ap2ContainerBlock;

struct Ap2DefineSpriteTag {
    std::uint16_t flags = 0;
    std::uint16_t sprite_id = 0;
    std::shared_ptr<const Ap2ContainerBlock> block;
};

struct Ap2UnknownTag {
    std::uint16_t tag_id = 0;
    std::uint32_t payload_size = 0;
    std::vector<std::byte> raw_payload;
};

using Ap2TagPayload = std::variant<
    Ap2DefineFontTag,
    Ap2DefineSpriteTag,
    Ap2DoActionTag,
    Ap2DefineButtonTag,
    Ap2DefineTextTag,
    Ap2DefineEditTextTag,
    Ap2PlaceObjectTag,
    Ap2RemoveObjectTag,
    Ap2DefineMorphShapeTag,
    Ap2ImageTag,
    Ap2ShapeTag,
    Ap2PlaceCameraTag,
    Ap2UnknownTag>;

struct Ap2Tag {
    std::uint16_t tag_id = 0;
    std::uint32_t payload_size = 0;
    std::size_t file_offset = 0;
    Ap2TagPayload payload = Ap2UnknownTag{};
};

struct Ap2ContainerBlock {
    std::uint16_t flags = 0;
    std::vector<Ap2Frame> frames;
    std::vector<Ap2Label> labels;
    std::vector<Ap2Tag> tags;
};

struct Ap2Movie {
    Ap2Header header;
    bool string_table_was_obfuscated = false;
    std::vector<Ap2Export> exports;
    std::vector<Ap2Import> imports;
    std::vector<Ap2Initializer> initializers;
    Ap2ContainerBlock root;
    std::vector<std::string> warnings;
};

[[nodiscard]] std::string_view ap2_tag_name(std::uint16_t tag_id) noexcept;

[[nodiscard]] Result<Ap2Movie> parse_ap2(
    ByteSpan ap2_data,
    ByteSpan bsi_data = {},
    const Dialect& dialect = {});

}
