#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "libafp/vm/value.hpp"

namespace afp::vm {

class StageBridge {
public:
    virtual ~StageBridge() = default;

    [[nodiscard]] virtual ClipHandle root_clip() const = 0;
    [[nodiscard]] virtual bool clip_valid(ClipHandle h) const = 0;
    [[nodiscard]] virtual ClipHandle clip_parent(ClipHandle h) const = 0;
    [[nodiscard]] virtual std::string clip_name(ClipHandle h) const = 0;
    [[nodiscard]] virtual std::string clip_target_path(ClipHandle h) const = 0;
    [[nodiscard]] virtual ClipHandle resolve_child(ClipHandle base, std::string_view name) const = 0;

    [[nodiscard]] virtual ClipHandle get_instance_at_depth(ClipHandle base, std::int32_t depth) const = 0;

    [[nodiscard]] virtual const Value* find_clip_variable(ClipHandle h, std::string_view name) const = 0;
    virtual void set_clip_variable(ClipHandle h, std::string_view name, Value v) = 0;

    [[nodiscard]] virtual Value get_clip_property(ClipHandle h, std::string_view name) const = 0;
    virtual bool set_clip_property(ClipHandle h, std::string_view name, const Value& v) = 0;
    [[nodiscard]] virtual Value get_clip_property_by_id(ClipHandle h, std::uint16_t builtin_id) const = 0;
    virtual bool set_clip_property_by_id(ClipHandle h, std::uint16_t builtin_id, const Value& v) = 0;

    virtual void clip_play(ClipHandle h) = 0;
    virtual void clip_stop(ClipHandle h) = 0;
    virtual void clip_goto_frame(ClipHandle h, int frame, bool play) = 0;
    virtual void clip_goto_label(ClipHandle h, std::string_view label, bool play) = 0;
    virtual void clip_next_frame(ClipHandle h) = 0;
    virtual void clip_prev_frame(ClipHandle h) = 0;
    virtual void clip_deep_play(ClipHandle h) = 0;
    virtual void clip_deep_stop(ClipHandle h) = 0;
    virtual void clip_deep_goto_frame(ClipHandle h, int frame, bool play) = 0;
    virtual void clip_deep_goto_label(ClipHandle h, std::string_view label, bool play) = 0;

    virtual void clip_set_frame_control(ClipHandle h, int raw_depth, int frame) = 0;
    virtual void clip_set_set_frame(ClipHandle h, int frame) = 0;
    virtual void clip_set_rect_mask(ClipHandle h, float l, float r, float t, float b) = 0;
    virtual void clip_set_text(ClipHandle h, std::string_view text) = 0;
    [[nodiscard]] virtual std::string clip_text(ClipHandle h) const = 0;
};

}
