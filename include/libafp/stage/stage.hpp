#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "libafp/core/dialect.hpp"
#include "libafp/host/host_interface.hpp"
#include "libafp/render/draw_list.hpp"
#include "libafp/stage/loaded_movie.hpp"
#include "libafp/types.hpp"
#include "libafp/vm/interpreter.hpp"
#include "libafp/vm/stage_bridge.hpp"
#include "libafp/vm/value.hpp"

namespace afp::stage {

using vm::ClipHandle;

inline constexpr std::uint32_t kDepthBias = 0x4000;

struct VectorMaskSlot {
    std::uint8_t slot = 0;
    bool colored = false;
    Color4 color{};
    std::vector<Vec2> vertices;
    std::vector<std::uint16_t> indices;
    std::uint8_t palette_index = 0;
};

struct HsvShift {
    float hue = 0.0f;
    float sat = 0.0f;
    float val = 0.0f;
    bool mono = false;
};

class ClipInstance {
public:
    ClipHandle handle;
    std::uint16_t character_id = 0;
    std::uint16_t placement_object_id = 0;
    CharacterKind kind = CharacterKind::Unknown;
    std::uint32_t depth = 0;
    std::string name;
    ClipInstance* parent = nullptr;

    Mat2x3 transform = Mat2x3::identity();
    Vec2 pivot{};
    ColorTransform color = ColorTransform::identity();
    HsvShift hsv_shift;
    bool has_placement_hsl = false;
    std::uint8_t raw_blend = 0;
    std::optional<std::uint16_t> clip_depth;
    std::vector<render::FilterSpec> filters;
    std::vector<VectorMaskSlot> vector_mask;
    std::array<Color4, 32> mask_palette{};
    std::optional<std::array<float, 4>> rect_mask_lrtb;
    bool visible = true;
    bool enable_3d = false;
    float tz = 0.0f;
    float pivot_z = 0.0f;
    std::array<float, 5> z_matrix{0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    format::Ap2PlaceCameraTag camera;
    SymbolId shape_ref_id = 0;
    SymbolId texture_name_id = 0;
    std::string text;
    std::optional<format::Ap2ImagePlacement> image_placement;

    const format::Ap2ContainerBlock* timeline = nullptr;
    int playhead = 0;
    int birth_frame = 0;
    bool playing = true;
    int loop_count = 0;
    int frame_control = -1;
    std::uint64_t timeline_epoch = 0;

    std::map<std::string, vm::Value, std::less<>> variables;
    std::span<const format::Ap2ClipEvent> events;

    std::map<std::uint32_t, std::unique_ptr<ClipInstance>> children;
    std::vector<ClipInstance*> render_order;

    [[nodiscard]] int frame_count() const noexcept {
        return timeline ? static_cast<int>(timeline->frames.size()) : 0;
    }
    [[nodiscard]] std::uint16_t wire_depth() const noexcept {
        return static_cast<std::uint16_t>(depth);
    }
    void rebuild_render_order();
};

enum class Traversal : std::uint8_t {
    Timeline = 0,
    FirstChild = 1,
    TreeHead = 2,
    DfsNext = 3,
    DfsPrev = 4,
    TreeTail = 5,
    NextSameNameSibling = 6,
    PrevSameNameSibling = 7,
};

struct StepResult {
    std::uint64_t ticks_advanced = 0;

    std::uint64_t ticks_dropped = 0;
    bool root_wrapped = false;
    bool root_finished = false;
};

struct StageTelemetry {

    std::uint64_t step_count = 0;
    std::uint64_t ticks_dropped = 0;
    std::uint64_t root_wrap_count = 0;
    std::uint64_t goto_count = 0;
    std::uint64_t rewind_count = 0;
    std::uint64_t deep_goto_count = 0;

    std::uint64_t instances_created = 0;
    std::uint64_t instances_removed = 0;
    std::uint32_t active_instances = 0;
    std::uint32_t peak_active_instances = 0;

    std::uint64_t remove_tag_count = 0;
    std::uint64_t remove_depth_miss_count = 0;
    std::uint64_t remove_id_mismatch_count = 0;

    std::uint64_t unhandled_tag_count = 0;
    std::uint64_t unhandled_flag_count = 0;
    std::uint64_t empty_mask_contours = 0;

    std::uint64_t draw_items_emitted = 0;
    std::uint64_t vector_masks_emitted = 0;
    std::uint64_t dropped_draw_items = 0;
    std::uint64_t culled_zero_alpha_items = 0;
};
static_assert(std::is_trivially_copyable_v<StageTelemetry> && std::is_standard_layout_v<StageTelemetry>);

class Stage final : public vm::StageBridge {
public:
    Stage();
    explicit Stage(Dialect dialect, host::HostInterface* host = nullptr);
    ~Stage() override;

    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    bool load(const format::Ap2Movie& movie);
    bool load(format::ByteSpan bytes, format::ByteSpan bsi = {});
    bool load(LoadedMovie::Ptr movie);
    [[nodiscard]] const LoadedMovie::Ptr& loaded_movie() const noexcept { return movie_; }
    bool reset();

    void step(float dt);
    [[nodiscard]] StepResult step_ex(float dt, int max_catchup_steps = 64);

    StepResult step_ticks(int ticks);
    [[nodiscard]] float frame_alpha() const noexcept;
    void set_loop_root(bool loop) noexcept;
    [[nodiscard]] bool is_finished() const noexcept { return finished_; }

    void emit_draw_list(render::DrawList& out) const;
    void set_interpolation_enabled(bool enabled) noexcept;
    void emit_interpolated_draw_list(render::DrawList& out, float alpha) const;

    void set_texture_override(ClipHandle clip, host::TextureOverride texture);
    void set_texture_override(SymbolId name, host::TextureOverride texture);
    void set_texture_override(std::string_view name, host::TextureOverride texture);
    void clear_texture_override(ClipHandle clip);
    void clear_texture_override(SymbolId name);
    void clear_texture_override(std::string_view name);
    void clear_texture_overrides() noexcept;

    [[nodiscard]] ClipHandle root() const noexcept;

    [[nodiscard]] ClipHandle find_path(std::string_view path) const;
    [[nodiscard]] ClipHandle find_path_from(ClipHandle base, std::string_view path) const;
    [[nodiscard]] ClipHandle traverse(ClipHandle from, Traversal mode) const;
    [[nodiscard]] ClipInstance* clip(ClipHandle h) const noexcept;

    [[nodiscard]] bool get_visible(ClipHandle h) const;
    void set_visible(ClipHandle h, bool visible);
    [[nodiscard]] Mat2x3 get_transform(ClipHandle h) const;
    void set_transform(ClipHandle h, const Mat2x3& m);
    [[nodiscard]] ColorTransform get_color_transform(ClipHandle h) const;
    void set_color_transform(ClipHandle h, const ColorTransform& c);
    [[nodiscard]] std::string get_text(ClipHandle h) const;
    void set_text(ClipHandle h, std::string_view text);
    [[nodiscard]] int current_frame(ClipHandle h) const;
    [[nodiscard]] int frame_count(ClipHandle h) const;
    [[nodiscard]] int loop_count(ClipHandle h) const;

    void play(ClipHandle h);
    void stop(ClipHandle h);
    void goto_frame(ClipHandle h, int frame, bool play);

    void seek_frame_silent(ClipHandle h, int frame);
    void goto_label(ClipHandle h, std::string_view label, bool play);
    void next_frame(ClipHandle h);
    void prev_frame(ClipHandle h);
    void deep_play(ClipHandle h);
    void deep_stop(ClipHandle h);
    void deep_goto_frame(ClipHandle h, int frame, bool play);
    void deep_goto_label(ClipHandle h, std::string_view label, bool play);

    [[nodiscard]] bool hit_test(ClipHandle h, float x, float y) const;

    void set_rect_mask(ClipHandle h, float l, float r, float t, float b);
    void set_frame_control(ClipHandle h, int raw_depth, int frame);

    [[nodiscard]] float speed() const noexcept { return speed_; }
    void set_speed(float s) noexcept { speed_ = s; }
    [[nodiscard]] float fps() const noexcept { return fps_; }
    [[nodiscard]] std::uint64_t tick_count() const noexcept { return tick_count_; }
    [[nodiscard]] bool loaded() const noexcept { return loaded_; }
    [[nodiscard]] const Dialect& dialect() const noexcept { return vm_.dialect; }
    [[nodiscard]] const vm::VmSharedState& vm_state() const noexcept { return vm_; }
    [[nodiscard]] const std::map<std::uint16_t, CharacterDef>& characters() const noexcept;

    [[nodiscard]] const StageTelemetry& telemetry() const noexcept { return telemetry_; }

    void reset_telemetry() noexcept;

    void clear_diagnostics() noexcept;

    [[nodiscard]] ClipHandle root_clip() const override;
    [[nodiscard]] bool clip_valid(ClipHandle h) const override;
    [[nodiscard]] ClipHandle clip_parent(ClipHandle h) const override;
    [[nodiscard]] std::string clip_name(ClipHandle h) const override;
    [[nodiscard]] std::string clip_target_path(ClipHandle h) const override;
    [[nodiscard]] ClipHandle resolve_child(ClipHandle base, std::string_view name) const override;
    [[nodiscard]] ClipHandle get_instance_at_depth(ClipHandle base, std::int32_t depth) const override;
    [[nodiscard]] const vm::Value* find_clip_variable(ClipHandle h, std::string_view name) const override;
    void set_clip_variable(ClipHandle h, std::string_view name, vm::Value v) override;
    [[nodiscard]] vm::Value get_clip_property(ClipHandle h, std::string_view name) const override;
    bool set_clip_property(ClipHandle h, std::string_view name, const vm::Value& v) override;
    [[nodiscard]] vm::Value get_clip_property_by_id(ClipHandle h, std::uint16_t builtin_id) const override;
    bool set_clip_property_by_id(ClipHandle h, std::uint16_t builtin_id, const vm::Value& v) override;
    void clip_play(ClipHandle h) override;
    void clip_stop(ClipHandle h) override;
    void clip_goto_frame(ClipHandle h, int frame, bool play) override;
    void clip_goto_label(ClipHandle h, std::string_view label, bool play) override;
    void clip_next_frame(ClipHandle h) override;
    void clip_prev_frame(ClipHandle h) override;
    void clip_deep_play(ClipHandle h) override;
    void clip_deep_stop(ClipHandle h) override;
    void clip_deep_goto_frame(ClipHandle h, int frame, bool play) override;
    void clip_deep_goto_label(ClipHandle h, std::string_view label, bool play) override;
    void clip_set_frame_control(ClipHandle h, int raw_depth, int frame) override;
    void clip_set_set_frame(ClipHandle h, int frame) override;
    void clip_set_rect_mask(ClipHandle h, float l, float r, float t, float b) override;
    void clip_set_text(ClipHandle h, std::string_view text) override;
    [[nodiscard]] std::string clip_text(ClipHandle h) const override;

private:
    struct EmitState {
        Mat2x3 world = Mat2x3::identity();
        Mat4 world_3d = Mat4::identity();
        Mat4 projection = Mat4::identity();
        bool use_3d = false;
        format::Ap2PlaceCameraTag camera;
        ColorTransform color = ColorTransform::identity();
        HsvShift hsv;
        bool hsv_active = false;
        render::BlendMode blend = render::BlendMode::Normal;

        std::uint8_t inherited_blend = 0;

        bool blend_scope = false;
        std::optional<std::pair<Rect, Mat2x3>> active_rect_clip;
        float history_alpha = 1.0f;
    };

    struct Pose {
        ClipHandle handle;
        std::uint64_t epoch;
        std::uint16_t character_id;
        bool visible;
        bool use_3d;
        Vec2 pivot;
        Mat2x3 transform;
        ColorTransform color;
    };

    struct AggEntry {
        const format::Ap2PlaceObjectTag* place = nullptr;
        std::vector<const format::Ap2PlaceObjectTag*> mods;
        std::uint16_t character_id = 0;
        std::uint16_t object_id = 0;
        int birth_frame = 0;
        std::string_view name;
    };

    std::unique_ptr<ClipInstance> make_clip(CharacterKind kind, std::uint16_t character_id, std::uint32_t depth, ClipInstance* parent);
    void unregister_handles(ClipInstance* c);
    void apply_place_components(ClipInstance* c, const format::Ap2PlaceObjectTag& po, bool is_new);
    void build_vector_mask(ClipInstance* c, const format::Ap2PlaceObjectTag& po);
    void instantiate(ClipInstance* parent, const format::Ap2PlaceObjectTag& po,
                     int frame_index, bool actions_enabled,
                     std::optional<std::uint16_t> character_override = {});
    void swap_character(ClipInstance* c, std::uint16_t character_id);
    void apply_place_tag(ClipInstance* parent, const format::Ap2PlaceObjectTag& po,
                     int frame_index, bool actions_enabled);
    void apply_remove_tag(ClipInstance* parent, const format::Ap2RemoveObjectTag& rm);
    void execute_frame(ClipInstance* c, int frame_index, bool actions_enabled);
    void run_script(const format::BytecodeProgram& program, ClipInstance* c);
    void run_events(ClipHandle handle, std::uint64_t epoch, std::uint32_t trigger);
    void advance_clip(ClipInstance* c);
    void tick_subtree(ClipInstance* c);
    [[nodiscard]] StepResult advance_ticks(std::uint64_t ticks);
    void capture_pose();
    void run_goto(ClipInstance* c, int target, bool play_after, bool run_actions = true);
    void rewind_replay(ClipInstance* c, int target);
    void run_deep_goto(ClipHandle h, int target, bool play_after, bool is_requested_clip = true);
    int resolve_label(const ClipInstance* c, std::string_view label) const;
    void deep_apply(ClipInstance* c, const std::function<void(ClipInstance*)>& fn);

    template<bool Interpolate>
    void emit_clip(const ClipInstance* c, const EmitState& parent, render::DrawList& out, bool masker_mode,
                   render::BlendMode& stream_blend) const;
    template<bool Interpolate>
    void emit_children(const ClipInstance* c, const EmitState& state, render::DrawList& out, bool masker_mode,
                       render::BlendMode& stream_blend) const;
    void draw_own_geometry(const ClipInstance* c, const EmitState& state, render::DrawList& out,
                           render::BlendMode& stream_blend) const;
    [[nodiscard]] Mat2x3 compute_world(const ClipInstance* c) const;
    [[nodiscard]] ClipHandle find_path_impl(ClipHandle base, std::string_view path) const;
    void collect_dfs(const ClipInstance* c, std::vector<ClipHandle>& out) const;

    void record_guard(const ClipInstance* c, std::uint8_t opcode, const char* message);

    mutable vm::VmSharedState vm_;
    mutable StageTelemetry telemetry_;
    LoadedMovie::Ptr movie_;
    bool loaded_ = false;
    std::unique_ptr<ClipInstance> root_;
    std::unordered_map<std::uint64_t, ClipInstance*> handle_map_;
    std::uint64_t next_handle_ = 1;
    float fps_ = 60.0f;
    float speed_ = 1.0f;
    double accumulator_ = 0.0;
    std::uint64_t tick_count_ = 0;
    int goto_depth_ = 0;
    int instantiate_depth_ = 0;
    bool stepping_ = false;
    bool resetting_ = false;
    bool loop_root_ = true;
    bool finished_ = false;
    bool root_wrapped_ = false;
    bool interpolation_enabled_ = false;
    std::size_t script_budget_ = 0;
    std::unordered_set<std::uint16_t> initialized_chars_;
    std::vector<ClipHandle> child_scratch_;
    std::deque<vm::Interpreter> interpreters_;
    std::size_t interpreter_depth_ = 0;
    std::vector<Pose> prev_pose_;
    std::unordered_map<std::uint64_t, host::TextureOverride> clip_textures_;
    std::unordered_map<SymbolId, host::TextureOverride> symbol_textures_;
};

}
