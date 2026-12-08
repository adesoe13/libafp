#include "libafp/render/draw_list_validator.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afp::render {
namespace {

constexpr DrawListValidationSeverity kWarning = DrawListValidationSeverity::Warning;
constexpr DrawListValidationSeverity kError = DrawListValidationSeverity::Error;
using Code = DrawListValidationCode;

std::string format_number(double value) {
    if (std::isnan(value)) return "nan";
    if (std::isinf(value)) return value > 0.0 ? "inf" : "-inf";
    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), "%.9g", value);
    return std::string(buffer);
}

constexpr std::size_t kMaxMaskDepth = 255;

class Validator {
public:
    explicit Validator(const DrawListValidationOptions& options) : max_issues_(options.max_issues) {}

    DrawListValidationReport report;

    void issue(DrawListValidationSeverity severity, Code code, std::size_t index, std::string message) {
        if (severity == kError) {
            ++report.error_count;
            report.ok = false;
        } else if (severity == kWarning) {
            ++report.warning_count;
        }
        if (report.issues.size() < max_issues_) {
            report.issues.push_back(DrawListValidationIssue{severity, code, index, std::move(message)});
        } else {
            report.truncated = true;
        }
    }

    template <typename Name>
    void finite(std::size_t index, Code code, float value, Name&& name) {
        if (!std::isfinite(value)) {
            issue(kError, code, index, name() + " is " + format_number(value));
        }
    }

    void transform2d(std::size_t index, const char* prefix, const Mat2x3& m) {
        static constexpr const char* kNames[6]{"a", "b", "c", "d", "tx", "ty"};
        const float values[6]{m.a, m.b, m.c, m.d, m.tx, m.ty};
        for (std::size_t k = 0; k < 6u; ++k) {
            finite(index, Code::NonFiniteTransform, values[k],
                   [&] { return std::string(prefix) + kNames[k]; });
        }
    }

    void transform3d(std::size_t index, const char* prefix, const Mat4& m) {
        for (std::size_t k = 0; k < m.m.size(); ++k) {
            finite(index, Code::NonFiniteTransform3D, m.m[k],
                   [&] { return std::string(prefix) + "m[" + std::to_string(k) + "]"; });
        }
    }

    template <typename Prefix>
    void color(std::size_t index, Prefix&& prefix, const Color4& c) {
        static constexpr const char* kNames[4]{"r", "g", "b", "a"};
        const float values[4]{c.r, c.g, c.b, c.a};
        for (std::size_t k = 0; k < 4u; ++k) {
            finite(index, Code::NonFiniteColor, values[k], [&] { return prefix() + kNames[k]; });
        }
    }

    void color(std::size_t index, const char* prefix, const Color4& c) {
        color(index, [prefix] { return std::string(prefix); }, c);
    }

    void color_transform(std::size_t index, const char* prefix, const ColorTransform& c) {
        color(index, [prefix] { return std::string(prefix) + "mul."; }, c.mul);
        color(index, [prefix] { return std::string(prefix) + "add."; }, c.add);
    }

    void rect(std::size_t index, Code code, const char* prefix, const Rect& r) {
        static constexpr const char* kNames[4]{"x", "y", "width", "height"};
        const float values[4]{r.x, r.y, r.width, r.height};
        for (std::size_t k = 0; k < 4u; ++k) {
            finite(index, code, values[k], [&] { return std::string(prefix) + kNames[k]; });
        }
    }

    void filter(std::size_t index, const FilterSpec& f) {
        color(index, "filter.primary_color.", f.primary_color);
        color(index, "filter.secondary_color.", f.secondary_color);
        static constexpr const char* kScalars[5]{
            "filter.blur_x", "filter.blur_y", "filter.angle", "filter.distance", "filter.strength"};
        const float values[5]{f.blur_x, f.blur_y, f.angle, f.distance, f.strength};
        for (std::size_t k = 0; k < 5u; ++k) {
            finite(index, Code::NonFiniteFilter, values[k], [&] { return std::string(kScalars[k]); });
        }
        for (std::size_t k = 0; k < f.color_matrix.size(); ++k) {
            finite(index, Code::NonFiniteFilter, f.color_matrix[k],
                   [&] { return "filter.color_matrix[" + std::to_string(k) + "]"; });
        }
        static constexpr const char* kHsv[3]{"filter.hsv_hue", "filter.hsv_saturation", "filter.hsv_value"};
        const float hsv[3]{f.hsv_hue, f.hsv_saturation, f.hsv_value};
        for (std::size_t k = 0; k < 3u; ++k) {
            finite(index, Code::NonFiniteFilter, hsv[k], [&] { return std::string(kHsv[k]); });
        }
        for (std::size_t k = 0; k < f.gradient_stops.size(); ++k) {
            color(index, [&] { return "filter.gradient_stops[" + std::to_string(k) + "].color."; },
                  f.gradient_stops[k].color);
        }
    }

private:
    std::size_t max_issues_;
};

}

const char* DrawListValidator::code_name(Code code) noexcept {
    switch (code) {
        case Code::MaskPushInvalidState: return "MaskPushInvalidState";
        case Code::MaskNestingTooDeep: return "MaskNestingTooDeep";
        case Code::MaskActivateWithoutPush: return "MaskActivateWithoutPush";
        case Code::MaskActivateNotWriting: return "MaskActivateNotWriting";
        case Code::MaskDeactivateNotActive: return "MaskDeactivateNotActive";
        case Code::MaskPopNotInactive: return "MaskPopNotInactive";
        case Code::MaskUnclosed: return "MaskUnclosed";
        case Code::BlendPopWithoutPush: return "BlendPopWithoutPush";
        case Code::BlendLayerUnclosed: return "BlendLayerUnclosed";
        case Code::FilterPopWithoutPush: return "FilterPopWithoutPush";
        case Code::FilterLayerUnclosed: return "FilterLayerUnclosed";
        case Code::RectClipLeftActive: return "RectClipLeftActive";
        case Code::VectorMaskIndexOutOfRange: return "VectorMaskIndexOutOfRange";
        case Code::VectorMaskIndexCountNotTriangle: return "VectorMaskIndexCountNotTriangle";
        case Code::VectorMaskNoGeometry: return "VectorMaskNoGeometry";
        case Code::TextSpanOutOfRange: return "TextSpanOutOfRange";
        case Code::NonFiniteTransform: return "NonFiniteTransform";
        case Code::NonFiniteTransform3D: return "NonFiniteTransform3D";
        case Code::NonFiniteColor: return "NonFiniteColor";
        case Code::NonFiniteVertex: return "NonFiniteVertex";
        case Code::NonFiniteUv: return "NonFiniteUv";
        case Code::NonFiniteRect: return "NonFiniteRect";
        case Code::NonFiniteFilter: return "NonFiniteFilter";
        default: return "Unknown";
    }
}

bool DrawListValidationReport::has(Code code) const noexcept {
    return std::any_of(issues.begin(), issues.end(),
                       [code](const DrawListValidationIssue& issue) { return issue.code == code; });
}

std::string DrawListValidationReport::to_string() const {
    std::string out = "DrawList validation: ";
    out += ok ? "ok" : "FAILED";
    out += ", commands=" + std::to_string(command_count) +
           " (shapes=" + std::to_string(draw_shapes) +
           " vector_masks=" + std::to_string(vector_masks) +
           " mask_scopes=" + std::to_string(mask_scopes) +
           " blend_layers=" + std::to_string(blend_layers) +
           " filters=" + std::to_string(filters) +
           " rect_clips=" + std::to_string(rect_clips) + ")" +
           ", errors=" + std::to_string(error_count) +
           ", warnings=" + std::to_string(warning_count);
    for (const auto& issue : issues) {
        out += "\n  [";
        out += issue.severity == kError ? "error" : issue.severity == kWarning ? "warning" : "info";
        out += "] #";
        out += std::to_string(issue.command_index);
        out += ' ';
        out += DrawListValidator::code_name(issue.code);
        out += ": ";
        out += issue.message;
    }
    if (truncated) out += "\n  ... issue list truncated (counts above are complete)";
    return out;
}

DrawListValidationReport DrawListValidator::validate(
    const DrawList& list, const DrawListValidationOptions& options) {
    Validator v(options);
    auto& report = v.report;
    enum class MaskState { Writing, Active, Inactive };
    struct MaskScope {
        MaskState state = MaskState::Writing;
        std::size_t index = 0;
    };
    std::vector<MaskScope> masks;
    std::vector<std::size_t> blend_open;
    std::vector<std::size_t> filter_open;
    std::optional<std::size_t> rect_clip;

    const auto& commands = list.commands();
    report.command_count = commands.size();
    for (std::size_t i = 0; i < commands.size(); ++i) {
        const DrawCommand& command = commands[i];
        if (std::holds_alternative<PushMaskCmd>(command)) {
            ++report.mask_scopes;

            if (masks.size() >= kMaxMaskDepth) {
                v.issue(kError, Code::MaskNestingTooDeep, i,
                        "mask nesting exceeds the renderer limit of 255");
            } else if (!masks.empty() && masks.back().state != MaskState::Active) {
                v.issue(kError, Code::MaskPushInvalidState, i,
                        "mask pushed while the enclosing mask is not active");
            } else {
                masks.push_back(MaskScope{MaskState::Writing, i});
            }
        } else if (std::holds_alternative<ActivateMaskCmd>(command)) {
            if (masks.empty()) {
                v.issue(kError, Code::MaskActivateWithoutPush, i, "mask activation without push");
            } else if (masks.back().state != MaskState::Writing) {
                v.issue(kError, Code::MaskActivateNotWriting, i,
                        "mask activated while not in the writing state");
            } else {
                masks.back().state = MaskState::Active;
            }
        } else if (std::holds_alternative<DeactivateMaskCmd>(command)) {
            if (masks.empty() || masks.back().state != MaskState::Active) {
                v.issue(kError, Code::MaskDeactivateNotActive, i,
                        "mask deactivation while no mask is active");
            } else {
                masks.back().state = MaskState::Inactive;
            }
        } else if (std::holds_alternative<PopMaskCmd>(command)) {
            if (masks.empty() || masks.back().state != MaskState::Inactive) {
                v.issue(kError, Code::MaskPopNotInactive, i,
                        "mask popped before it was deactivated");
            } else {
                masks.pop_back();
            }
        } else if (const auto* layer = std::get_if<PushBlendLayerCmd>(&command)) {
            ++report.blend_layers;
            v.color_transform(i, "color.", layer->color);
            blend_open.push_back(i);
        } else if (std::holds_alternative<PopBlendLayerCmd>(command)) {
            if (blend_open.empty()) {
                v.issue(kError, Code::BlendPopWithoutPush, i, "blend layer popped without push");
            } else {
                blend_open.pop_back();
            }
        } else if (const auto* push = std::get_if<PushFilterCmd>(&command)) {
            ++report.filters;
            v.filter(i, push->filter);
            filter_open.push_back(i);
        } else if (std::holds_alternative<PopFilterCmd>(command)) {
            if (filter_open.empty()) {
                v.issue(kError, Code::FilterPopWithoutPush, i, "filter popped without push");
            } else {
                filter_open.pop_back();
            }
        } else if (const auto* clip = std::get_if<SetRectClipCmd>(&command)) {
            ++report.rect_clips;
            v.transform2d(i, "transform.", clip->transform);

            if (clip->local_rect.has_value()) {
                v.rect(i, Code::NonFiniteRect, "local_rect.", *clip->local_rect);
            }
            rect_clip = clip->local_rect.has_value() ? std::optional<std::size_t>{i} : std::nullopt;
        } else if (const auto* draw = std::get_if<DrawShapeCmd>(&command)) {
            ++report.draw_shapes;
            v.transform2d(i, "transform.", draw->transform);
            v.transform3d(i, "transform_3d.", draw->transform_3d);
            v.color_transform(i, "color.", draw->color);
            v.rect(i, Code::NonFiniteUv, "src_uv.", draw->src_uv);
            v.rect(i, Code::NonFiniteRect, "dst_local.", draw->dst_local);
            const auto [offset, length] = draw->text_span;
            if (length != 0u && list.text(*draw).size() != length) {
                v.issue(kError, Code::TextSpanOutOfRange, i,
                        "text span [" + std::to_string(offset) + ", +" + std::to_string(length) +
                            ") lies outside the text arena");
            }
        } else if (const auto* mask = std::get_if<DrawVectorMaskCmd>(&command)) {
            ++report.vector_masks;
            v.color(i, "color.", mask->color);
            v.transform2d(i, "transform.", mask->transform);
            v.transform3d(i, "transform_3d.", mask->transform_3d);
            for (std::size_t k = 0; k < mask->vertices.size(); ++k) {
                const Vec2& vertex = mask->vertices[k];
                v.finite(i, Code::NonFiniteVertex, vertex.x,
                         [&] { return "vertices[" + std::to_string(k) + "].x"; });
                v.finite(i, Code::NonFiniteVertex, vertex.y,
                         [&] { return "vertices[" + std::to_string(k) + "].y"; });
            }
            if (mask->indices.size() % 3u != 0u) {
                v.issue(kError, Code::VectorMaskIndexCountNotTriangle, i,
                        "index count " + std::to_string(mask->indices.size()) +
                            " is not a multiple of three");
            }
            const auto bad = std::find_if(mask->indices.begin(), mask->indices.end(),
                                          [&](std::uint16_t index_value) {
                                              return static_cast<std::size_t>(index_value) >=
                                                     mask->vertices.size();
                                          });
            if (bad != mask->indices.end()) {
                v.issue(kError, Code::VectorMaskIndexOutOfRange, i,
                        "indices[" + std::to_string(static_cast<std::size_t>(bad - mask->indices.begin())) +
                            "] = " + std::to_string(*bad) + " indexes past " +
                            std::to_string(mask->vertices.size()) + " vertices");
            } else if (mask->indices.empty()) {
                v.issue(kWarning, Code::VectorMaskNoGeometry, i,
                        "vector mask carries no triangles");
            }
        }
    }

    for (auto it = masks.rbegin(); it != masks.rend(); ++it) {
        v.issue(kError, Code::MaskUnclosed, it->index,
                it->state == MaskState::Writing ? "mask scope never closed (still writing)"
                                                : "mask scope never closed (still active)");
    }
    for (auto it = blend_open.rbegin(); it != blend_open.rend(); ++it) {
        v.issue(kError, Code::BlendLayerUnclosed, *it, "blend layer never popped");
    }
    for (auto it = filter_open.rbegin(); it != filter_open.rend(); ++it) {
        v.issue(kError, Code::FilterLayerUnclosed, *it, "filter layer never popped");
    }
    if (rect_clip.has_value()) {
        v.issue(kWarning, Code::RectClipLeftActive, *rect_clip,
                "a rect clip is still active at the end of the list");
    }
    return report;
}

namespace {

enum class CanonicalType : std::uint8_t { Integer, Number, Flag, Text, Bytes };

struct CanonicalField {
    DrawListDiffKind kind = DrawListDiffKind::Field;
    CanonicalType type = CanonicalType::Integer;
    const char* name = "";
    const char* component = "";
    std::int64_t element = -1;
    std::uint64_t integer = 0;
    double number = 0.0;
    bool flag = false;
    std::string_view text;
    std::span<const std::uint8_t> bytes;
};

using Fields = std::vector<CanonicalField>;

struct CanonicalCommand {
    const char* kind = "";
    Fields fields;
};

constexpr DrawListDiffKind kField = DrawListDiffKind::Field;
constexpr DrawListDiffKind kGeometry = DrawListDiffKind::VectorMaskGeometry;
constexpr const char* kRgba[4]{"r", "g", "b", "a"};
constexpr const char* kMulRgba[4]{"mul.r", "mul.g", "mul.b", "mul.a"};
constexpr const char* kAddRgba[4]{"add.r", "add.g", "add.b", "add.a"};

double canonical(double value, const CanonicalizeOptions& options) {
    if (options.normalize_negative_zero && value == 0.0) return 0.0;
    return value;
}

void add_integer(Fields& f, DrawListDiffKind kind, const char* name, std::uint64_t value,
                 std::int64_t element = -1, const char* component = "") {
    CanonicalField field;
    field.kind = kind;
    field.type = CanonicalType::Integer;
    field.name = name;
    field.component = component;
    field.element = element;
    field.integer = value;
    f.push_back(field);
}

void add_flag(Fields& f, DrawListDiffKind kind, const char* name, bool value, const char* component = "") {
    CanonicalField field;
    field.kind = kind;
    field.type = CanonicalType::Flag;
    field.name = name;
    field.component = component;
    field.flag = value;
    f.push_back(field);
}

void add_number(Fields& f, DrawListDiffKind kind, const char* name, double value,
                const CanonicalizeOptions& options, std::int64_t element = -1,
                const char* component = "") {
    CanonicalField field;
    field.kind = kind;
    field.type = CanonicalType::Number;
    field.name = name;
    field.component = component;
    field.element = element;
    field.number = canonical(value, options);
    f.push_back(field);
}

void add_text(Fields& f, DrawListDiffKind kind, const char* name, std::string_view value) {
    CanonicalField field;
    field.kind = kind;
    field.type = CanonicalType::Text;
    field.name = name;
    field.text = value;
    f.push_back(field);
}

void add_bytes(Fields& f, const char* name, std::span<const std::uint8_t> value) {
    CanonicalField field;
    field.type = CanonicalType::Bytes;
    field.name = name;
    field.bytes = value;
    f.push_back(field);
}

void add_mat2x3(Fields& f, const char* name, const Mat2x3& m, const CanonicalizeOptions& options) {
    static constexpr const char* kNames[6]{"a", "b", "c", "d", "tx", "ty"};
    const float values[6]{m.a, m.b, m.c, m.d, m.tx, m.ty};
    for (std::size_t k = 0; k < 6u; ++k) {
        add_number(f, kField, name, values[k], options, -1, kNames[k]);
    }
}

void add_mat4(Fields& f, const char* name, const Mat4& m, const CanonicalizeOptions& options) {
    for (std::size_t k = 0; k < m.m.size(); ++k) {
        add_number(f, kField, name, m.m[k], options, static_cast<std::int64_t>(k));
    }
}

void add_color4(Fields& f, const char* name, const char* const (&components)[4], const Color4& c,
                const CanonicalizeOptions& options) {
    const float values[4]{c.r, c.g, c.b, c.a};
    for (std::size_t k = 0; k < 4u; ++k) {
        add_number(f, kField, name, values[k], options, -1, components[k]);
    }
}

void add_color_transform(Fields& f, const char* name, const ColorTransform& c,
                         const CanonicalizeOptions& options) {
    add_color4(f, name, kMulRgba, c.mul, options);
    add_color4(f, name, kAddRgba, c.add, options);
}

void add_rect(Fields& f, const char* name, const Rect& r, const CanonicalizeOptions& options) {
    static constexpr const char* kNames[4]{"x", "y", "width", "height"};
    const float values[4]{r.x, r.y, r.width, r.height};
    for (std::size_t k = 0; k < 4u; ++k) {
        add_number(f, kField, name, values[k], options, -1, kNames[k]);
    }
}

void add_filter(Fields& f, const FilterSpec& spec, const CanonicalizeOptions& options) {
    add_integer(f, kField, "kind", static_cast<std::uint8_t>(spec.kind));
    add_integer(f, kField, "raw_type", spec.raw_type);
    add_integer(f, kField, "flag_a", spec.flag_a);
    add_integer(f, kField, "flag_b", spec.flag_b);
    add_color4(f, "primary_color", kRgba, spec.primary_color, options);
    add_color4(f, "secondary_color", kRgba, spec.secondary_color, options);
    add_number(f, kField, "blur_x", spec.blur_x, options);
    add_number(f, kField, "blur_y", spec.blur_y, options);
    add_number(f, kField, "angle", spec.angle, options);
    add_number(f, kField, "distance", spec.distance, options);
    add_number(f, kField, "strength", spec.strength, options);
    add_integer(f, kField, "quality", spec.quality);
    add_integer(f, kField, "flags_byte", spec.flags_byte);
    if (spec.kind == FilterKind::ColorMatrix) {
        add_integer(f, kField, "color_matrix_mode", static_cast<std::uint8_t>(spec.color_matrix_mode));
    }
    for (std::size_t k = 0; k < spec.color_matrix.size(); ++k) {
        add_number(f, kField, "color_matrix", spec.color_matrix[k], options, static_cast<std::int64_t>(k));
    }
    add_number(f, kField, "hsv_hue", spec.hsv_hue, options);
    add_number(f, kField, "hsv_saturation", spec.hsv_saturation, options);
    add_number(f, kField, "hsv_value", spec.hsv_value, options);
    for (std::size_t k = 0; k < spec.gradient_stops.size(); ++k) {
        const Color4& stop = spec.gradient_stops[k].color;
        const float values[4]{stop.r, stop.g, stop.b, stop.a};
        for (std::size_t j = 0; j < 4u; ++j) {
            add_number(f, kField, "gradient_stops.color", values[j], options,
                       static_cast<std::int64_t>(k), kRgba[j]);
        }
        add_integer(f, kField, "gradient_stops.ratio", spec.gradient_stops[k].ratio,
                    static_cast<std::int64_t>(k));
    }
    add_integer(f, kField, "lut_mode", static_cast<std::uint8_t>(spec.lut_mode));
    add_integer(f, kField, "lut_channel_flags", spec.lut_channel_flags);
    add_bytes(f, "lut_data", spec.lut_data);
}

struct MaskInvariants {
    double min_x = 0.0;
    double min_y = 0.0;
    double max_x = 0.0;
    double max_y = 0.0;
    double area = 0.0;
    double centroid_x = 0.0;
    double centroid_y = 0.0;
    bool winding_consistent = true;
    std::uint64_t bad_indices = 0;
};

double cross(const Vec2& a, const Vec2& b, const Vec2& c) {
    return (static_cast<double>(b.x) - a.x) * (static_cast<double>(c.y) - a.y) -
           (static_cast<double>(b.y) - a.y) * (static_cast<double>(c.x) - a.x);
}

MaskInvariants mask_invariants(const DrawVectorMaskCmd& mask) {
    MaskInvariants out;
    const auto& vertices = mask.vertices;
    const auto& indices = mask.indices;
    if (!vertices.empty()) {
        out.min_x = out.max_x = static_cast<double>(vertices.front().x);
        out.min_y = out.max_y = static_cast<double>(vertices.front().y);
    }
    for (const Vec2& v : vertices) {
        out.min_x = std::min(out.min_x, static_cast<double>(v.x));
        out.min_y = std::min(out.min_y, static_cast<double>(v.y));
        out.max_x = std::max(out.max_x, static_cast<double>(v.x));
        out.max_y = std::max(out.max_y, static_cast<double>(v.y));
    }
    double twice_area_sum = 0.0;
    double centroid_x = 0.0;
    double centroid_y = 0.0;
    int winding = 0;
    for (std::size_t t = 0; t + 2u < indices.size(); t += 3u) {
        const auto a = static_cast<std::size_t>(indices[t]);
        const auto b = static_cast<std::size_t>(indices[t + 1u]);
        const auto c = static_cast<std::size_t>(indices[t + 2u]);
        if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size()) {
            ++out.bad_indices;
            continue;
        }
        const double twice_area = cross(vertices[a], vertices[b], vertices[c]);
        out.area += twice_area / 2.0;
        if (twice_area != 0.0) {
            const int sign = twice_area > 0.0 ? 1 : -1;
            if (winding == 0) winding = sign;
            else if (winding != sign) out.winding_consistent = false;
        }
        twice_area_sum += twice_area;
        centroid_x += twice_area * (static_cast<double>(vertices[a].x) + vertices[b].x + vertices[c].x) / 3.0;
        centroid_y += twice_area * (static_cast<double>(vertices[a].y) + vertices[b].y + vertices[c].y) / 3.0;
    }
    if (twice_area_sum != 0.0) {
        out.centroid_x = centroid_x / twice_area_sum;
        out.centroid_y = centroid_y / twice_area_sum;
    }
    return out;
}

void add_vector_mask(Fields& f, const DrawVectorMaskCmd& mask, const CanonicalizeOptions& options) {
    add_integer(f, kField, "slot_index", mask.slot_index);
    add_flag(f, kField, "colored", mask.colored);
    add_color4(f, "color", kRgba, mask.color, options);
    add_mat2x3(f, "transform", mask.transform, options);
    add_flag(f, kField, "use_3d", mask.use_3d);
    add_mat4(f, "transform_3d", mask.transform_3d, options);
    if (options.vector_masks == VectorMaskComparison::Exact) {

        for (std::size_t k = 0; k < mask.vertices.size(); ++k) {
            add_number(f, kGeometry, "vertices", mask.vertices[k].x, options,
                       static_cast<std::int64_t>(k), "x");
            add_number(f, kGeometry, "vertices", mask.vertices[k].y, options,
                       static_cast<std::int64_t>(k), "y");
        }
        for (std::size_t k = 0; k < mask.indices.size(); ++k) {
            add_integer(f, kGeometry, "indices", mask.indices[k], static_cast<std::int64_t>(k));
        }
        add_integer(f, kGeometry, "vertex_count", static_cast<std::uint64_t>(mask.vertices.size()));
        add_integer(f, kGeometry, "index_count", static_cast<std::uint64_t>(mask.indices.size()));
        return;
    }
    const MaskInvariants invariants = mask_invariants(mask);
    add_number(f, kGeometry, "invariants", invariants.min_x, options, -1, "min_x");
    add_number(f, kGeometry, "invariants", invariants.min_y, options, -1, "min_y");
    add_number(f, kGeometry, "invariants", invariants.max_x, options, -1, "max_x");
    add_number(f, kGeometry, "invariants", invariants.max_y, options, -1, "max_y");
    add_number(f, kGeometry, "invariants", invariants.area, options, -1, "area");
    add_number(f, kGeometry, "invariants", invariants.centroid_x, options, -1, "centroid_x");
    add_number(f, kGeometry, "invariants", invariants.centroid_y, options, -1, "centroid_y");
    add_flag(f, kGeometry, "invariants", invariants.winding_consistent, "winding_consistent");
    add_integer(f, kGeometry, "invariants", invariants.bad_indices, -1, "bad_indices");
}

void build_command(const DrawCommand& command, const DrawList& list, const CanonicalizeOptions& options,
                   CanonicalCommand& out) {
    Fields& f = out.fields;
    if (const auto* layer = std::get_if<PushBlendLayerCmd>(&command)) {
        out.kind = "PushBlendLayer";
        add_integer(f, kField, "blend", static_cast<std::uint16_t>(layer->blend));
        add_integer(f, kField, "raw_blend_id", layer->raw_blend_id);
        add_color_transform(f, "color", layer->color, options);
        add_flag(f, kField, "isolated", layer->isolated);
    } else if (std::holds_alternative<PopBlendLayerCmd>(command)) {
        out.kind = "PopBlendLayer";
    } else if (const auto* push = std::get_if<PushMaskCmd>(&command)) {
        out.kind = "PushMask";
        add_integer(f, kField, "clip_depth", push->clip_depth);
        add_flag(f, kField, "alpha_mask", push->alpha_mask);
    } else if (std::holds_alternative<ActivateMaskCmd>(command)) {
        out.kind = "ActivateMask";
    } else if (std::holds_alternative<DeactivateMaskCmd>(command)) {
        out.kind = "DeactivateMask";
    } else if (std::holds_alternative<PopMaskCmd>(command)) {
        out.kind = "PopMask";
    } else if (const auto* filter = std::get_if<PushFilterCmd>(&command)) {
        out.kind = "PushFilter";
        add_filter(f, filter->filter, options);
    } else if (std::holds_alternative<PopFilterCmd>(command)) {
        out.kind = "PopFilter";
    } else if (const auto* draw = std::get_if<DrawShapeCmd>(&command)) {
        out.kind = "DrawShape";
        add_integer(f, kField, "shape_id", draw->shape_id);
        if (options.compare_texture_ids) add_integer(f, kField, "texture_id", draw->texture_id);
        add_rect(f, "src_uv", draw->src_uv, options);
        add_rect(f, "dst_local", draw->dst_local, options);
        add_mat2x3(f, "transform", draw->transform, options);
        add_color_transform(f, "color", draw->color, options);
        add_integer(f, kField, "blend", static_cast<std::uint16_t>(draw->blend));
        add_integer(f, kField, "raw_blend_id", draw->raw_blend_id);
        add_flag(f, kField, "use_3d", draw->use_3d);
        add_mat4(f, "transform_3d", draw->transform_3d, options);
        if (options.compare_symbol_ids) {
            add_integer(f, kField, "shape_ref_id", draw->shape_ref_id);
            add_integer(f, kField, "texture_name_id", draw->texture_name_id);
        } else {
            add_text(f, DrawListDiffKind::SymbolName, "shape_reference", list.shape_reference(*draw));
            add_text(f, DrawListDiffKind::SymbolName, "texture_name", list.texture_name(*draw));
        }
        add_text(f, DrawListDiffKind::Text, "text", list.text(*draw));
        add_integer(f, kField, "ge2d_uv_remap", static_cast<std::uint8_t>(draw->ge2d_uv_remap));
    } else if (const auto* mask = std::get_if<DrawVectorMaskCmd>(&command)) {
        out.kind = "DrawVectorMask";
        add_vector_mask(f, *mask, options);
    } else if (const auto* clip = std::get_if<SetRectClipCmd>(&command)) {
        out.kind = "SetRectClip";
        add_flag(f, kField, "local_rect", clip->local_rect.has_value());
        if (clip->local_rect.has_value()) add_rect(f, "local_rect", *clip->local_rect, options);
        add_mat2x3(f, "transform", clip->transform, options);
    } else {
        out.kind = "Corrupt";
    }
}

std::vector<CanonicalCommand> canonical_stream(const DrawList& list, const CanonicalizeOptions& options) {
    std::vector<CanonicalCommand> stream;
    stream.reserve(list.commands().size());
    for (const auto& command : list.commands()) {
        CanonicalCommand built;
        build_command(command, list, options, built);
        stream.push_back(std::move(built));
    }
    return stream;
}

bool same_key(const CanonicalField& x, const CanonicalField& y) {
    return std::string_view(x.name) == y.name && std::string_view(x.component) == y.component &&
           x.element == y.element;
}

bool number_equal(double a, double b, const CanonicalizeOptions& options) {
    if (std::isnan(a) || std::isnan(b)) return std::isnan(a) && std::isnan(b);
    if (a != b) return options.epsilon > 0.0f && std::fabs(a - b) <= options.epsilon;

    return options.normalize_negative_zero || options.epsilon > 0.0f || std::signbit(a) == std::signbit(b);
}

bool field_equal(const CanonicalField& x, const CanonicalField& y, const CanonicalizeOptions& options) {
    switch (x.type) {
        case CanonicalType::Integer: return x.integer == y.integer;
        case CanonicalType::Number: return number_equal(x.number, y.number, options);
        case CanonicalType::Flag: return x.flag == y.flag;
        case CanonicalType::Text: return x.text == y.text;

        case CanonicalType::Bytes:
            return std::equal(x.bytes.begin(), x.bytes.end(), y.bytes.begin(), y.bytes.end());
    }
    return false;
}

std::string field_location(const CanonicalField& f) {
    std::string out(f.name);
    if (f.element >= 0) {
        out += '[';
        out += std::to_string(f.element);
        out += ']';
    }
    if (f.component[0] != '\0') {
        out += '.';
        out += f.component;
    }
    return out;
}

std::string describe(const CanonicalField& f) {
    switch (f.type) {
        case CanonicalType::Integer: return std::to_string(f.integer);
        case CanonicalType::Number: return format_number(f.number);
        case CanonicalType::Flag: return f.flag ? "true" : "false";
        case CanonicalType::Text: return "\"" + std::string(f.text) + "\"";
        case CanonicalType::Bytes: return std::to_string(f.bytes.size()) + " bytes";
    }
    return {};
}

const char* diff_kind_name(DrawListDiffKind kind) {
    switch (kind) {
        case DrawListDiffKind::CommandCount: return "command-count";
        case DrawListDiffKind::CommandKind: return "command-kind";
        case DrawListDiffKind::Field: return "field";
        case DrawListDiffKind::VectorMaskGeometry: return "vector-mask-geometry";
        case DrawListDiffKind::SymbolName: return "symbol-name";
        case DrawListDiffKind::Text: return "text";
    }
    return "?";
}

class Hasher {
public:
    void byte(std::uint8_t value) {
        value_ ^= value;
        value_ *= kPrime;
    }
    void u64(std::uint64_t value) {
        for (int shift = 0; shift < 64; shift += 8) {
            byte(static_cast<std::uint8_t>(value >> shift));
        }
    }
    void i64(std::int64_t value) { u64(static_cast<std::uint64_t>(value)); }
    void text(std::string_view value) {
        u64(static_cast<std::uint64_t>(value.size()));
        for (char c : value) byte(static_cast<std::uint8_t>(c));
    }
    void bytes(std::span<const std::uint8_t> value) {
        u64(static_cast<std::uint64_t>(value.size()));
        for (std::uint8_t b : value) byte(b);
    }
    [[nodiscard]] std::uint64_t value() const noexcept { return value_; }

private:
    static constexpr std::uint64_t kPrime = 0x100000001b3ull;
    std::uint64_t value_ = 0xcbf29ce484222325ull;
};

constexpr double kBucketLimit = 9.0e18;

void hash_number(Hasher& h, double value, const CanonicalizeOptions& options) {
    if (std::isnan(value)) {
        h.u64(0x7ff8000000000000ull);
        return;
    }
    if (!(options.quantization_step > 0.0f)) {
        h.u64(std::bit_cast<std::uint64_t>(value));
        return;
    }
    double bucket = std::isinf(value)
                        ? (value > 0.0 ? kBucketLimit : -kBucketLimit)
                        : std::round(value / static_cast<double>(options.quantization_step));
    if (bucket > kBucketLimit) bucket = kBucketLimit;
    if (bucket < -kBucketLimit) bucket = -kBucketLimit;
    h.i64(static_cast<std::int64_t>(bucket));
}

}

float DrawListCanonicalizer::canonicalize(float value) noexcept {
    return value == 0.0f ? 0.0f : value;
}

DrawListDiff DrawListCanonicalizer::diff(
    const DrawList& a, const DrawList& b, const CanonicalizeOptions& options) {
    const auto stream_a = canonical_stream(a, options);
    const auto stream_b = canonical_stream(b, options);
    DrawListDiff result;
    result.command_count_a = stream_a.size();
    result.command_count_b = stream_b.size();
    const auto add = [&](DrawListDiffKind kind, std::size_t index_a, std::size_t index_b, const char* field,
                        std::string detail) {
        result.equal = false;
        ++result.difference_count;
        if (result.entries.size() < options.max_diff_entries) {
            result.entries.push_back(DrawListDiffEntry{kind, index_a, index_b, field, std::move(detail)});
        } else {
            result.truncated = true;
        }
    };
    if (stream_a.size() != stream_b.size()) {
        add(DrawListDiffKind::CommandCount, stream_a.size(), stream_b.size(), "commands",
            std::to_string(stream_a.size()) + " vs " + std::to_string(stream_b.size()) + " commands");
    }
    const auto count = std::min(stream_a.size(), stream_b.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto& x = stream_a[i];
        const auto& y = stream_b[i];
        if (std::string_view(x.kind) != y.kind) {
            add(DrawListDiffKind::CommandKind, i, i, "kind", std::string(x.kind) + " vs " + y.kind);
            continue;
        }
        const auto shared = std::min(x.fields.size(), y.fields.size());
        std::size_t k = 0;
        for (; k < shared; ++k) {
            const CanonicalField& fx = x.fields[k];
            const CanonicalField& fy = y.fields[k];
            if (!same_key(fx, fy)) {
                add(fx.kind, i, i, fx.name,
                    "layout differs: " + field_location(fx) + " vs " + field_location(fy));
                break;
            }
            if (!field_equal(fx, fy, options)) {
                add(fx.kind, i, i, fx.name,
                    field_location(fx) + ": " + describe(fx) + " vs " + describe(fy));
            }
        }
        if (k == shared && x.fields.size() != y.fields.size()) {
            add(DrawListDiffKind::Field, i, i, "fields",
                std::to_string(x.fields.size()) + " vs " + std::to_string(y.fields.size()) + " fields");
        }
    }
    return result;
}

std::uint64_t DrawListCanonicalizer::hash(const DrawList& list, const CanonicalizeOptions& options) {
    const auto stream = canonical_stream(list, options);
    Hasher h;

    for (const auto& command : stream) {
        h.text(command.kind);
        h.u64(static_cast<std::uint64_t>(command.fields.size()));
        for (const auto& f : command.fields) {
            h.byte(static_cast<std::uint8_t>(f.type));
            switch (f.type) {
                case CanonicalType::Integer: h.u64(f.integer); break;
                case CanonicalType::Number: hash_number(h, f.number, options); break;
                case CanonicalType::Flag: h.byte(f.flag ? 1u : 0u); break;
                case CanonicalType::Text: h.text(f.text); break;
                case CanonicalType::Bytes: h.bytes(f.bytes); break;
            }
        }
    }
    return h.value();
}

std::string DrawListDiff::to_string() const {
    std::string out = equal ? "DrawLists are equal" : "DrawLists differ";
    out += ": commands " + std::to_string(command_count_a) + " vs " + std::to_string(command_count_b) +
           ", differences=" + std::to_string(difference_count);
    for (const auto& entry : entries) {
        out += "\n  [";
        out += diff_kind_name(entry.kind);
        out += "] #";
        out += std::to_string(entry.index_a);
        out += '/';
        out += std::to_string(entry.index_b);
        out += ' ';
        out += entry.field;
        out += ": ";
        out += entry.detail;
    }
    if (truncated) out += "\n  ... entry list truncated (difference_count is complete)";
    return out;
}

}
