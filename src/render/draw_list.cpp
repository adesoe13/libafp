#include "libafp/render/draw_list.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace afp::render {

DrawList& DrawList::operator=(const DrawList& other) {
    if (this != &other) *this = DrawList(other);
    return *this;
}

DrawList::DrawList(DrawList&& other) noexcept
    : commands_(std::move(other.commands_)),
      symbols_(std::move(other.symbols_)),
      text_arena_(std::move(other.text_arena_)),
      filters_(std::move(other.filters_)),
      vector_masks_(std::move(other.vector_masks_)),
      filter_count_(std::exchange(other.filter_count_, 0)),
      vector_mask_count_(std::exchange(other.vector_mask_count_, 0)),
      mask_scratch_(std::move(other.mask_scratch_)) {}

DrawList& DrawList::operator=(DrawList&& other) noexcept {
    if (this != &other) {
        commands_ = std::move(other.commands_);
        symbols_ = std::move(other.symbols_);
        text_arena_ = std::move(other.text_arena_);
        filters_ = std::move(other.filters_);
        vector_masks_ = std::move(other.vector_masks_);
        filter_count_ = std::exchange(other.filter_count_, 0);
        vector_mask_count_ = std::exchange(other.vector_mask_count_, 0);
        mask_scratch_ = std::move(other.mask_scratch_);
    }
    return *this;
}

void DrawList::clear() noexcept {
    if (filter_count_ || vector_mask_count_) {
        std::size_t filter = 0;
        std::size_t mask = 0;
        for (auto& command : commands_) {
            if (auto* cmd = std::get_if<PushFilterCmd>(&command); cmd && filter < filter_count_) {
                filters_[filter++] = std::move(*cmd);
            } else if (auto* vector = std::get_if<DrawVectorMaskCmd>(&command); vector && mask < vector_mask_count_) {
                vector_masks_[mask++] = std::move(*vector);
            }
        }
    }
    commands_.clear();
    filter_count_ = 0;
    vector_mask_count_ = 0;
    text_arena_.clear();
    symbols_.reset();
}

TextSpan DrawList::append_text(std::string_view text) {
    if (text.empty()) return {};
    if (text.size() > std::numeric_limits<std::uint32_t>::max() - text_arena_.size()) {
        throw std::length_error("draw-list text arena exhausted");
    }
    const TextSpan span{static_cast<std::uint32_t>(text_arena_.size()), static_cast<std::uint32_t>(text.size())};
    text_arena_.append(text);
    return span;
}

std::string_view DrawList::shape_reference(const DrawShapeCmd& cmd) const noexcept {
    return symbols_ ? symbols_->resolve(cmd.shape_ref_id) : std::string_view{};
}

std::string_view DrawList::texture_name(const DrawShapeCmd& cmd) const noexcept {
    return symbols_ ? symbols_->resolve(cmd.texture_name_id) : std::string_view{};
}

std::string_view DrawList::text(const DrawShapeCmd& cmd) const noexcept {
    const std::string_view arena = text_arena_;
    const auto [offset, length] = cmd.text_span;
    return offset <= arena.size() && length <= arena.size() - offset
        ? arena.substr(offset, length) : std::string_view{};
}

void DrawList::push_command(DrawCommand cmd) {
    if (auto* filter = std::get_if<PushFilterCmd>(&cmd)) push_filter(*filter);
    else if (auto* mask = std::get_if<DrawVectorMaskCmd>(&cmd)) draw_vector_mask(*mask);
    else commands_.push_back(std::move(cmd));
}

void DrawList::push_blend_layer(const PushBlendLayerCmd& cmd) {
    commands_.emplace_back(cmd);
}

void DrawList::pop_blend_layer() {
    commands_.emplace_back(PopBlendLayerCmd{});
}

void DrawList::push_mask(const PushMaskCmd& cmd) {
    commands_.emplace_back(cmd);
}

void DrawList::activate_mask() {
    commands_.emplace_back(ActivateMaskCmd{});
}

void DrawList::deactivate_mask() {
    commands_.emplace_back(DeactivateMaskCmd{});
}

void DrawList::pop_mask() {
    commands_.emplace_back(PopMaskCmd{});
}

void DrawList::push_filter(const PushFilterCmd& cmd) {
    push_filter(cmd.filter);
}

void DrawList::push_filter(const FilterSpec& filter) {
    if (filter_count_ == filters_.size()) filters_.emplace_back();
    auto& slot = filters_[filter_count_];
    slot.filter = filter;
    commands_.emplace_back(std::move(slot));
    ++filter_count_;
}

void DrawList::pop_filter() {
    commands_.emplace_back(PopFilterCmd{});
}

void DrawList::draw_shape(const DrawShapeCmd& cmd) {
    commands_.emplace_back(cmd);
}

void DrawList::draw_vector_mask(const DrawVectorMaskCmd& cmd) {
    draw_vector_mask(DrawVectorMaskCmd{cmd.slot_index, cmd.colored, cmd.color, {}, {},
                                     cmd.transform, cmd.use_3d, cmd.transform_3d},
                     cmd.vertices, cmd.indices);
}

void DrawList::draw_vector_mask(DrawVectorMaskCmd cmd, std::span<const Vec2> vertices,
                                std::span<const std::uint16_t> indices) {
    if (vector_mask_count_ == vector_masks_.size()) vector_masks_.emplace_back();
    auto& slot = vector_masks_[vector_mask_count_];
    slot.vertices.assign(vertices.begin(), vertices.end());
    slot.indices.assign(indices.begin(), indices.end());
    cmd.vertices.swap(slot.vertices);
    cmd.indices.swap(slot.indices);
    commands_.emplace_back(std::move(cmd));
    ++vector_mask_count_;
}

void DrawList::set_rect_clip(const SetRectClipCmd& cmd) {
    commands_.emplace_back(cmd);
}

}
