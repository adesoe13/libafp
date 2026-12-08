#include "libafp/stage/stage.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

namespace afp::stage {

namespace {

Mat2x3 interpolate_transform(const Mat2x3& a, const Mat2x3& b, float t) {
    if (t == 0.0f) return a;
    const auto decompose = [](const Mat2x3& m) {
        const double x = m.a, y = m.b;
        const double sx = std::hypot(x, y);
        if (!(sx > 0.0) || !std::isfinite(sx)) return std::array<double, 4>{};
        return std::array{std::atan2(y, x), sx,
                          (x * m.d - y * m.c) / sx, (x * m.c + y * m.d) / sx};
    };
    const auto [ra, xa, ya, ha] = decompose(a);
    const auto [rb, xb, yb, hb] = decompose(b);
    Mat2x3 m = b;
    if (xa > 0 && xb > 0 && ya != 0 && yb != 0 && std::signbit(ya) == std::signbit(yb)) {
        const double angle = ra + t * std::remainder(rb - ra, 2 * std::numbers::pi);
        const double co = std::cos(angle), si = std::sin(angle);
        const double sx = std::lerp(xa, xb, t), sy = std::lerp(ya, yb, t), h = std::lerp(ha, hb, t);
        const std::array coefficients{co * sx, si * sx, co * h - si * sy, si * h + co * sy};
        if (std::all_of(coefficients.begin(), coefficients.end(),
                        [](double v) { return std::abs(v) <= std::numeric_limits<float>::max(); })) {
            m.a = static_cast<float>(coefficients[0]);
            m.b = static_cast<float>(coefficients[1]);
            m.c = static_cast<float>(coefficients[2]);
            m.d = static_cast<float>(coefficients[3]);
        }
    }
    m.tx = std::lerp(a.tx, b.tx, t);
    m.ty = std::lerp(a.ty, b.ty, t);
    return m;
}

Rect projected_rect_bounds(Rect rect, const Mat4& projection) {
    const Rect empty{0, 0, -1, -1};
    if (rect.width < 0 || rect.height < 0) return empty;
    const auto& m = projection.m;
    const auto project = [&](float x, float y) {
        return std::array<double, 3>{
            m[0] * double(x) + m[4] * double(y) + m[12],
            m[1] * double(x) + m[5] * double(y) + m[13],
            m[3] * double(x) + m[7] * double(y) + m[15]};
    };
    const std::array corners{
        project(rect.x, rect.y), project(rect.x + rect.width, rect.y),
        project(rect.x + rect.width, rect.y + rect.height), project(rect.x, rect.y + rect.height)};
    const double max_w = std::max({corners[0][2], corners[1][2], corners[2][2], corners[3][2]});
    if (max_w <= 0 || !std::isfinite(max_w)) return empty;

    const double near_w = max_w * 1e-6;
    double l = std::numeric_limits<double>::infinity();
    double t = l, r = -l, b = -l;
    const auto include = [&](double x, double y, double w) {
        l = std::min(l, x / w);
        t = std::min(t, y / w);
        r = std::max(r, x / w);
        b = std::max(b, y / w);
    };
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto& a = corners[i];
        const auto& z = corners[(i + 1) % corners.size()];
        if (a[2] >= near_w) include(a[0], a[1], a[2]);
        if ((a[2] >= near_w) != (z[2] >= near_w)) {
            const double k = (near_w - a[2]) / (z[2] - a[2]);
            include(std::lerp(a[0], z[0], k), std::lerp(a[1], z[1], k), near_w);
        }
    }
    const double limit = std::numeric_limits<float>::max() / 2.0;
    const auto bound = [limit](double v) { return static_cast<float>(std::clamp(v, -limit, limit)); };
    if (!std::isfinite(l) || !std::isfinite(t) || !std::isfinite(r) || !std::isfinite(b)) return empty;
    return {bound(l), bound(t), bound(r) - bound(l), bound(b) - bound(t)};
}

double cross(Vec2 a, Vec2 b, Vec2 c) {
    return (static_cast<double>(b.x) - a.x) * (static_cast<double>(c.y) - a.y) -
           (static_cast<double>(b.y) - a.y) * (static_cast<double>(c.x) - a.x);
}

Vec2 midpoint(Vec2 a, Vec2 b) {
    return {(a.x + b.x) / 2, (a.y + b.y) / 2};
}

void subdivide(Vec2 a, Vec2 b, Vec2 c, Vec2 d, unsigned depth, std::vector<Vec2>& out) {
    const auto flatness = std::abs(cross(a, d, b)) + std::abs(cross(a, d, c));
    const auto chord = std::hypot(d.x - a.x, d.y - a.y);
    const auto length = std::hypot(b.x - a.x, b.y - a.y) +
                        std::hypot(c.x - b.x, c.y - b.y) + std::hypot(d.x - c.x, d.y - c.y);
    if (depth == 8 || (flatness <= 0.25 * chord && length - chord <= 0.25f)) {
        out.push_back(d);
        return;
    }
    const auto ab = midpoint(a, b), bc = midpoint(b, c), cd = midpoint(c, d);
    const auto abc = midpoint(ab, bc), bcd = midpoint(bc, cd);
    const auto middle = midpoint(abc, bcd);
    subdivide(a, ab, abc, middle, depth + 1, out);
    subdivide(middle, bcd, cd, d, depth + 1, out);
}

bool crosses_itself(const std::vector<Vec2>& vertices) {
    const auto n = vertices.size();
    const auto end = [&](std::size_t edge) { return (edge + 1) % n; };
    const auto left = [&](std::size_t edge) { return std::min(vertices[edge].x, vertices[end(edge)].x); };
    std::vector<std::size_t> order(n);
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](auto a, auto b) { return left(a) < left(b); });
    const auto opposite = [](double p, double q) { return (p > 0 && q < 0) || (p < 0 && q > 0); };
    const auto on_segment = [](Vec2 a, Vec2 b, Vec2 p) {
        return p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) &&
               p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y);
    };
    for (std::size_t i = 0; i < n; ++i) {
        const auto edge = order[i];
        const auto a = vertices[edge], b = vertices[end(edge)];
        for (std::size_t j = i + 1; j < n && left(order[j]) <= std::max(a.x, b.x); ++j) {
            const auto other = order[j];
            if (end(edge) == other || end(other) == edge) continue;
            const auto c = vertices[other], d = vertices[end(other)];
            if (std::max(a.y, b.y) < std::min(c.y, d.y) || std::max(c.y, d.y) < std::min(a.y, b.y)) continue;
            const double abc = cross(a, b, c), abd = cross(a, b, d);
            const double cda = cross(c, d, a), cdb = cross(c, d, b);
            if ((opposite(abc, abd) && opposite(cda, cdb)) ||
                (abc == 0 && on_segment(a, b, c)) || (abd == 0 && on_segment(a, b, d)) ||
                (cda == 0 && on_segment(c, d, a)) || (cdb == 0 && on_segment(c, d, b))) return true;
        }
    }
    return false;
}

void tessellate(const format::Ap2VectorMaskContour& contour, std::vector<Vec2>& vertices,
                std::vector<std::uint16_t>& indices) {
    const auto& anchors = contour.anchors;
    if (anchors.size() < 2 || anchors.size() > std::numeric_limits<std::uint16_t>::max()) return;
    const auto flags = contour.vertex_flags;
    if ((flags & 0x10u) != 0u && contour.tangent_in.size() == anchors.size() &&
        contour.tangent_out.size() == anchors.size()) {
        vertices.push_back(anchors.front());
        for (std::size_t i = 0; i < anchors.size(); ++i) {
            const auto j = (i + 1) % anchors.size();
            subdivide(anchors[i], contour.tangent_out[i], contour.tangent_in[j], anchors[j], 0, vertices);
            if (vertices.size() > std::numeric_limits<std::uint16_t>::max()) {
                vertices.clear();
                return;
            }
        }
        vertices.pop_back();
    } else {
        vertices = anchors;
    }
    if (vertices.size() > std::numeric_limits<std::uint16_t>::max()) return;
    const auto equal = [](Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; };
    vertices.erase(std::unique(vertices.begin(), vertices.end(), equal), vertices.end());
    if (vertices.size() > 1 && equal(vertices.front(), vertices.back())) vertices.pop_back();
    const auto n = vertices.size();
    if (n < 3) return;
    double area = 0;
    for (std::size_t i = 1; i + 1 < n; ++i) area += cross(vertices[0], vertices[i], vertices[i + 1]);
    if (!std::isfinite(area) || area == 0 || crosses_itself(vertices)) return;
    if ((flags & 0x1Au) == 0 && area < 0) {
        std::reverse(vertices.begin() + 1, vertices.end());
        area = -area;
    }
    indices.reserve((n - 2) * 3);
    const double sign = area > 0 ? 1 : -1;
    const auto convex = [&] {
        for (std::size_t i = 0; i < n; ++i) {
            if (sign * cross(vertices[i], vertices[(i + 1) % n], vertices[(i + 2) % n]) < 0) return false;
        }
        return true;
    };
    if ((flags & 0x4u) != 0 && ((flags & 0x10u) == 0 || (flags & 0x20u) != 0) &&
        (flags & 0x2u) == 0 && convex()) {
        for (std::size_t i = 1; i + 1 < n; ++i) {
            indices.insert(indices.end(), {0, static_cast<std::uint16_t>(i), static_cast<std::uint16_t>(i + 1)});
        }
        return;
    }
    std::vector<std::uint16_t> remaining(n);
    std::iota(remaining.begin(), remaining.end(), std::uint16_t{0});
    while (remaining.size() > 2) {
        bool clipped = false;
        const auto size = remaining.size();
        for (std::size_t i = 0; i < size; ++i) {
            const auto a = remaining[(i + size - 1) % size], b = remaining[i], c = remaining[(i + 1) % size];
            const auto turn = sign * cross(vertices[a], vertices[b], vertices[c]);
            if (turn < 0) continue;
            if (turn == 0) {
                const auto p = vertices[b], p0 = vertices[a], p1 = vertices[c];
                if ((p.x - p0.x) * (p.x - p1.x) + (p.y - p0.y) * (p.y - p1.y) > 0) continue;
            } else {
                const auto inside = [&](std::uint16_t j) {
                    return j != a && j != b && j != c &&
                           sign * cross(vertices[a], vertices[b], vertices[j]) >= 0 &&
                           sign * cross(vertices[b], vertices[c], vertices[j]) >= 0 &&
                           sign * cross(vertices[c], vertices[a], vertices[j]) >= 0;
                };
                if (std::any_of(remaining.begin(), remaining.end(), inside)) continue;
                indices.insert(indices.end(), {a, b, c});
            }
            remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(i));
            clipped = true;
            break;
        }
        if (!clipped) {
            indices.clear();
            return;
        }
    }
}

Mat4 multiply3d(const Mat4& lhs, const Mat4& rhs) {
    Mat4 out;
    for (std::size_t c = 0; c < 4; ++c) {
        for (std::size_t r = 0; r < 4; ++r) {
            out.m[c * 4 + r] = 0;
            for (std::size_t k = 0; k < 4; ++k) out.m[c * 4 + r] += lhs.m[k * 4 + r] * rhs.m[c * 4 + k];
        }
    }
    return out;
}

void merge_camera(format::Ap2PlaceCameraTag& camera, const format::Ap2PlaceCameraTag& update) {
    camera.flags |= update.flags;
    camera.camera_id = update.camera_id;
    if (update.center) camera.center = update.center;
    if (update.focal_length) camera.focal_length = update.focal_length;
}

constexpr int kMaxGotoDepth = 16;
constexpr std::size_t kMaxScriptExecutions = 10000;
constexpr float kPi = 3.14159265358979323846f;

float normalize_hue(float h) noexcept {
    float r = std::fmod(h, 360.0f);
    if (r < 0.0f) r += 360.0f;
    return r;
}

float clamp_sv(float v) noexcept {
    return std::clamp(v, -100.0f, 100.0f);
}

Mat2x3 pivot_shift(const ClipInstance* c) noexcept {
    return Mat2x3{1.0f, 0.0f, 0.0f, 1.0f, -c->pivot.x, -c->pivot.y};
}

std::string to_lower(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return out;
}

[[nodiscard]] bool owns_geometry(CharacterKind kind) noexcept {
    switch (kind) {
        case CharacterKind::Shape:
        case CharacterKind::Image:
        case CharacterKind::Text:
        case CharacterKind::EditText:
        case CharacterKind::MorphShape:
        case CharacterKind::Button:
            return true;
        default:
            return false;
    }
}

}

void ClipInstance::rebuild_render_order() {
    render_order.clear();
    render_order.reserve(children.size());
    for (const auto& [d, child] : children) {
        render_order.push_back(child.get());
    }
}

Stage::Stage() {
    vm_.bridge = this;
}

Stage::Stage(Dialect dialect, host::HostInterface* host) : Stage() {
    vm_.dialect = std::move(dialect);
    vm_.host = host;
}

Stage::~Stage() = default;

const std::map<std::uint16_t, CharacterDef>& Stage::characters() const noexcept {
    static const std::map<std::uint16_t, CharacterDef> empty;
    return movie_ ? movie_->characters() : empty;
}

void Stage::reset_telemetry() noexcept {
    telemetry_ = StageTelemetry{};

    const auto live = static_cast<std::uint32_t>(handle_map_.size());
    telemetry_.instances_created = live;
    telemetry_.active_instances = live;
    telemetry_.peak_active_instances = live;
}

void Stage::clear_diagnostics() noexcept {
    vm_.clear_diagnostics();
}

void Stage::record_guard(const ClipInstance* c, std::uint8_t opcode, const char* message) {
    vm::VmDiagnostic diagnostic;
    diagnostic.kind = vm::VmDiagnostic::Kind::Guard;
    diagnostic.opcode = opcode;
    diagnostic.message = message;
    if (c != nullptr) {
        diagnostic.target = c->handle;
        diagnostic.frame = c->playhead;
    }
    vm_.record_diagnostic(std::move(diagnostic));
}

bool Stage::load(const format::Ap2Movie& movie) {
    return load(LoadedMovie::create(movie));
}

bool Stage::load(format::ByteSpan bytes, format::ByteSpan bsi) {
    auto parsed = LoadedMovie::parse(bytes, bsi, vm_.dialect);
    return parsed.ok() && load(std::move(*parsed.value));
}

bool Stage::load(LoadedMovie::Ptr movie) {
    if (!movie || stepping_ || resetting_ || goto_depth_ || interpreter_depth_ || instantiate_depth_)
        return false;
    clear_texture_overrides();
    root_.reset();
    movie_ = std::move(movie);
    return reset();
}

bool Stage::reset() {
    if (!movie_ || stepping_ || resetting_ || goto_depth_ || interpreter_depth_ || instantiate_depth_)
        return false;
    resetting_ = true;
    struct ResetGuard {
        bool& active;
        ~ResetGuard() { active = false; }
    } guard{resetting_};
    loaded_ = false;
    handle_map_.clear();
    root_.reset();
    next_handle_ = 1;
    accumulator_ = 0.0;
    tick_count_ = 0;
    goto_depth_ = 0;
    instantiate_depth_ = 0;
    finished_ = false;
    root_wrapped_ = false;
    child_scratch_.clear();
    prev_pose_.clear();
    interpreters_.clear();
    script_budget_ = 0;
    initialized_chars_.clear();
    vm_.objects = vm::ObjectStore{};
    vm_.global_scope.variables.clear();
    vm_.tick = 0;
    vm_.clear_diagnostics();
    vm_.reset_execution_budget();
    vm_.budget_active = false;
    vm_.global_object = vm_.objects.create(vm::Object{});

    telemetry_ = StageTelemetry{};

    const auto& movie = movie_->movie();
    fps_ = (std::isfinite(movie.header.fps) && movie.header.fps > 0.0f) ? movie.header.fps : 1.0f;

    root_ = make_clip(CharacterKind::Sprite, 0, 0, nullptr);
    root_->timeline = &movie.root;
    root_->name = movie.header.exported_name;
    loaded_ = true;
    execute_frame(root_.get(), 0, true);
    return true;
}

std::unique_ptr<ClipInstance> Stage::make_clip(
    CharacterKind kind, std::uint16_t character_id, std::uint32_t depth, ClipInstance* parent) {
    auto c = std::make_unique<ClipInstance>();
    c->handle = ClipHandle{next_handle_++};
    c->character_id = character_id;
    c->kind = kind;
    c->depth = depth;
    c->parent = parent;
    const auto& characters = movie_->characters();
    const auto it = characters.find(character_id);
    if (it != characters.end()) {
        const CharacterDef& ch = it->second;
        c->kind = ch.kind;
        c->shape_ref_id = ch.shape_ref_id;
        c->texture_name_id = ch.texture_name_id;
        c->text = ch.default_text;
        c->timeline = ch.timeline;
    }
    handle_map_.emplace(c->handle.id, c.get());
    ++telemetry_.instances_created;
    if (++telemetry_.active_instances > telemetry_.peak_active_instances) {
        telemetry_.peak_active_instances = telemetry_.active_instances;
    }
    return c;
}

void Stage::unregister_handles(ClipInstance* c) {
    handle_map_.erase(c->handle.id);
    ++telemetry_.instances_removed;
    --telemetry_.active_instances;
    for (const auto& [depth, child] : c->children) {
        unregister_handles(child.get());
    }
}

void Stage::apply_place_components(
    ClipInstance* c, const format::Ap2PlaceObjectTag& po, bool is_new) {
    if (po.unhandled_flags != 0u) ++telemetry_.unhandled_flag_count;
    const bool becoming_3d = po.enable_3d || (po.flags1 & 0x4000000u) != 0u;
    const bool is_3d_update = !is_new && (c->enable_3d || becoming_3d || po.has_3x3_matrix || po.tz.has_value());
    if (is_new) {
        c->filters.clear();
        c->hsv_shift = {};
        c->has_placement_hsl = false;
        c->raw_blend = 0;
        c->vector_mask.clear();
        c->mask_palette = {};
        c->clip_depth.reset();
        c->image_placement.reset();
        c->events = {};
        c->transform = po.transform_2d;
        c->pivot = po.has_rotation_origin
                       ? Vec2{po.rotation_origin[0], po.rotation_origin[1]}
                       : Vec2{};
    } else {
        const bool has_scale = (po.flags1 & (0x100u | 0x40000u)) != 0u;
        const bool has_rotate = (po.flags1 & (0x200u | 0x80000u)) != 0u;
        const bool has_translate = (po.flags1 & 0x400u) != 0u;
        const bool apply_2d_transform = (po.flags1 & 0x4u) != 0u && !is_3d_update;
        if (apply_2d_transform) {

            c->transform = po.transform_2d;
        } else {
            if (has_scale || po.has_3x3_matrix) {
                c->transform.a = po.transform_2d.a;
                c->transform.d = po.transform_2d.d;
            }
            if (has_rotate || po.has_3x3_matrix) {
                c->transform.b = po.transform_2d.b;
                c->transform.c = po.transform_2d.c;
            }
            if (has_translate) {
                c->transform.tx = po.transform_2d.tx;
                c->transform.ty = po.transform_2d.ty;
            }
        }
        if (po.has_rotation_origin) {
            c->pivot = Vec2{po.rotation_origin[0], po.rotation_origin[1]};
        }
    }
    if (is_new || po.apply_color) {

        c->color.mul = po.has_color_mul ? po.color.mul : Color4{1.0f, 1.0f, 1.0f, 1.0f};
        c->color.add = po.has_color_add ? po.color.add : Color4{0.0f, 0.0f, 0.0f, 0.0f};
    } else {
        if (po.has_color_mul) c->color.mul = po.color.mul;
        if (po.has_color_add) c->color.add = po.color.add;
    }
    if (po.name_ref.has_value()) c->name = po.name;
    if (po.blend.has_value()) c->raw_blend = *po.blend;
    if (po.clip_depth.has_value()) c->clip_depth = po.clip_depth;
    if ((po.flags1 & 0x10000u) != 0u || !po.filters.empty()) {
        c->filters.clear();
        c->filters.reserve(po.filters.size());
        for (const auto& f : po.filters) {
            auto& filter = c->filters.emplace_back(f.spec);
            if (f.raw_type != 0u) filter.raw_type = f.raw_type;
            filter.color_matrix_mode = vm_.dialect.color_matrix_mode;
        }
    }
    if (po.hsl_shift.has_value()) {
        c->has_placement_hsl = true;
        c->hsv_shift = HsvShift{
            static_cast<float>(po.hsl_shift->hue),
            static_cast<float>(po.hsl_shift->saturation),
            static_cast<float>(po.hsl_shift->value),
            po.hsl_shift->mono};
    }
    if (!po.vector_mask.empty() || po.colored_vector_mask.has_value()) {
        build_vector_mask(c, po);
    }
    if (po.image_placement.has_value()) c->image_placement = po.image_placement;
    if (is_new || po.enable_3d || (po.flags1 & 0x4000000u) != 0) {
        c->enable_3d = po.enable_3d || (po.flags1 & 0x4000000u) != 0;
    }
    if (is_new || po.tz) c->tz = po.tz.value_or(0);
    if (is_new || po.has_rotation_origin) c->pivot_z = po.has_rotation_origin ? po.rotation_origin[2] : 0;
    if (is_new) c->z_matrix = {0, 0, 0, 0, 1};
    if (po.has_3x3_matrix) {
        const auto& m = po.matrix_3x3;
        c->z_matrix = {m[2], m[5], m[6], m[7], m[8]};
    }
    if (!po.events.empty()) c->events = po.events;
}

void Stage::build_vector_mask(ClipInstance* c, const format::Ap2PlaceObjectTag& po) {
    const auto upsert = [&](VectorMaskSlot slot) {
        for (auto& existing : c->vector_mask) {
            if (existing.slot == slot.slot && existing.colored == slot.colored) {
                existing = std::move(slot);
                return;
            }
        }
        c->vector_mask.push_back(std::move(slot));
    };
    const auto count_if_empty = [&](const VectorMaskSlot& slot) {
        if (slot.indices.empty()) ++telemetry_.empty_mask_contours;
    };
    for (const auto& contour : po.vector_mask) {
        VectorMaskSlot slot;
        slot.slot = contour.slot;
        slot.colored = false;
        tessellate(contour, slot.vertices, slot.indices);
        count_if_empty(slot);
        upsert(std::move(slot));
    }
    if (po.colored_vector_mask.has_value()) {
        const auto& cvm = *po.colored_vector_mask;
        for (const auto& [index, color] : cvm.palette) {
            if (index < c->mask_palette.size()) c->mask_palette[index] = color;
        }
        for (std::size_t i = 0; i < cvm.contours.size(); ++i) {
            const auto& contour = cvm.contours[i];
            VectorMaskSlot slot;
            slot.slot = contour.slot;
            slot.colored = true;
            tessellate(contour, slot.vertices, slot.indices);
            count_if_empty(slot);
            if (i < cvm.slot_color_indices.size()) {
                slot.palette_index = cvm.slot_color_indices[i];
            } else {
                for (const auto& old : c->vector_mask) {
                    if (old.colored && old.slot == slot.slot) slot.palette_index = old.palette_index;
                }
            }
            upsert(std::move(slot));
        }
        for (auto& slot : c->vector_mask) {
            if (slot.colored && slot.palette_index < c->mask_palette.size()) slot.color = c->mask_palette[slot.palette_index];
        }
    }
}

void Stage::instantiate(
    ClipInstance* parent, const format::Ap2PlaceObjectTag& po, int frame_index, bool actions_enabled,
    std::optional<std::uint16_t> character_override) {
    constexpr int kMaxInstantiateDepth = 32;
    constexpr std::size_t kMaxTotalInstances = 4096u;
    if (instantiate_depth_ >= kMaxInstantiateDepth || handle_map_.size() >= kMaxTotalInstances) {
        record_guard(parent, 0x7Fu, "sprite instantiation depth/instance budget exhausted");
        return;
    }

    const std::uint32_t depth = static_cast<std::uint32_t>(po.depth);
    const auto old = parent->children.find(depth);
    if (old != parent->children.end()) {
        unregister_handles(old->second.get());
        parent->children.erase(old);
    }
    const std::uint16_t char_id = character_override.value_or(po.src_tag_id.value_or(0));
    auto c = make_clip(CharacterKind::Unknown, char_id, depth, parent);
    c->placement_object_id = po.object_id;
    c->birth_frame = frame_index;
    const ClipHandle child_h = c->handle;
    ClipInstance* cp = c.get();
    apply_place_components(cp, po, true);
    parent->children[depth] = std::move(c);
    parent->rebuild_render_order();

    ++instantiate_depth_;
    struct DepthGuard {
        int& d;
        ~DepthGuard() { --d; }
    } dguard{instantiate_depth_};

    if (cp->timeline != nullptr) {
        execute_frame(cp, 0, actions_enabled);
        if (actions_enabled) {
            if (const auto* self = clip(child_h)) run_events(child_h, self->timeline_epoch, 0x1u);
        }
    }
}

void Stage::swap_character(ClipInstance* c, std::uint16_t character_id) {
    for (const auto& [depth, child] : c->children) {
        unregister_handles(child.get());
    }
    c->children.clear();
    c->render_order.clear();
    c->character_id = character_id;
    ++c->timeline_epoch;
    const auto& characters = movie_->characters();
    const auto it = characters.find(character_id);
    if (it != characters.end()) {
        const CharacterDef& ch = it->second;
        c->kind = ch.kind;
        c->shape_ref_id = ch.shape_ref_id;
        c->texture_name_id = ch.texture_name_id;
        c->text = ch.default_text;
        c->timeline = ch.timeline;
    } else {
        c->kind = CharacterKind::Unknown;
        c->shape_ref_id = 0;
        c->texture_name_id = 0;
        c->text.clear();
        c->timeline = nullptr;
    }
    c->playhead = 0;
    c->loop_count = 0;
    c->playing = true;
    c->rect_mask_lrtb.reset();
    c->frame_control = -1;
    c->camera = {};

}

void Stage::apply_place_tag(
    ClipInstance* parent, const format::Ap2PlaceObjectTag& po, int frame_index, bool actions_enabled) {
    const bool update = po.is_update;
    const bool has_char = po.src_tag_id.has_value();
    const std::uint32_t depth = static_cast<std::uint32_t>(po.depth);

    if (!update && has_char) {

        const auto existing = parent->children.find(depth);
        if (existing != parent->children.end() &&
            existing->second->character_id == *po.src_tag_id) {
            existing->second->placement_object_id = po.object_id;
            apply_place_components(existing->second.get(), po, false);
            return;
        }
        instantiate(parent, po, frame_index, actions_enabled);
        return;
    }
    const auto it = parent->children.find(depth);
    if (update && !has_char) {
        if (it != parent->children.end()) {
            if (po.object_id != 0u) it->second->placement_object_id = po.object_id;
            apply_place_components(it->second.get(), po, false);
        }
        return;
    }
    if (update && has_char) {
        if (it == parent->children.end()) {
            instantiate(parent, po, frame_index, actions_enabled);
            return;
        }
        ClipInstance* c = it->second.get();
        if (c->character_id != *po.src_tag_id) {

            constexpr int kMaxInstantiateDepth = 32;
            if (instantiate_depth_ >= kMaxInstantiateDepth) {
                record_guard(parent, 0x7Fu, "sprite replace recursion depth budget exhausted");
                return;
            }
            swap_character(c, *po.src_tag_id);
            c->placement_object_id = po.object_id;
            apply_place_components(c, po, true);
            if (c->timeline != nullptr) {
                ++instantiate_depth_;
                execute_frame(c, 0, actions_enabled);
                --instantiate_depth_;
            }
        } else {
            if (po.object_id != 0u) c->placement_object_id = po.object_id;
            apply_place_components(c, po, false);
        }
    }
}

void Stage::apply_remove_tag(ClipInstance* parent, const format::Ap2RemoveObjectTag& rm) {
    ++telemetry_.remove_tag_count;
    const std::uint32_t depth = static_cast<std::uint32_t>(rm.depth);
    const auto it = parent->children.find(depth);
    if (it == parent->children.end()) {
        ++telemetry_.remove_depth_miss_count;
        return;
    }

    if (rm.object_id != 0u && it->second->placement_object_id != rm.object_id) {
        ++telemetry_.remove_id_mismatch_count;
        return;
    }
    unregister_handles(it->second.get());
    parent->children.erase(it);
    parent->rebuild_render_order();
}

void Stage::run_script(const format::BytecodeProgram& program, ClipInstance* c) {

    if (++script_budget_ > kMaxScriptExecutions) {
        record_guard(c, 0x7Au, "script execution budget exhausted");
        return;
    }
    if (interpreter_depth_ == interpreters_.size()) interpreters_.emplace_back(vm_, movie_);
    struct Guard {
        std::size_t& depth;
        ~Guard() { --depth; }
    } guard{interpreter_depth_};
    interpreters_[interpreter_depth_++].execute(program, c->handle);
}

void Stage::run_events(ClipHandle handle, std::uint64_t epoch, std::uint32_t trigger) {
    auto* c = clip(handle);
    if (!c || c->timeline_epoch != epoch) return;
    const auto events = c->events;
    for (std::size_t i = 0; i < events.size(); ++i) {
        c = clip(handle);
        if (!c || c->timeline_epoch != epoch) return;
        const auto& ev = events[i];
        if ((ev.trigger_bits & trigger) != 0u && ev.bytecode) run_script(*ev.bytecode, c);
    }
}

void Stage::execute_frame(ClipInstance* c, int frame_index, bool actions_enabled) {
    if (c == nullptr || c->timeline == nullptr) return;
    const ClipHandle h = c->handle;
    if (actions_enabled) {
        const auto& initializers = movie_->initializers_;
        const auto ini = initializers.find(c->character_id);
        if (c->parent != nullptr && ini != initializers.end() && initialized_chars_.insert(c->character_id).second) {
            const auto epoch = c->timeline_epoch;
            for (const auto* init : ini->second) {
                c = clip(h);
                if (c == nullptr || c->timeline_epoch != epoch) return;
                if (init->bytecode.has_value()) run_script(*init->bytecode, c);
            }
            c = clip(h);
            if (c == nullptr || c->timeline_epoch != epoch) return;
        }
    }
    const format::Ap2ContainerBlock* tl = c->timeline;
    const auto& frames = tl->frames;
    if (frame_index < 0 || static_cast<std::size_t>(frame_index) >= frames.size()) return;
    const auto& tags = tl->tags;
    const auto& fr = frames[static_cast<std::size_t>(frame_index)];
    const std::uint64_t epoch = c->timeline_epoch;
    const std::size_t begin = fr.start_tag;
    const std::size_t end = std::min(begin + fr.tag_count, tags.size());

    for (std::size_t i = begin; i < end; ++i) {
        c = clip(h);
        if (c == nullptr || c->timeline_epoch != epoch) return;
        const auto& tag = tags[i];
        if (const auto* po = std::get_if<format::Ap2PlaceObjectTag>(&tag.payload)) {
            apply_place_tag(c, *po, frame_index, actions_enabled);
        } else if (const auto* rm = std::get_if<format::Ap2RemoveObjectTag>(&tag.payload)) {
            apply_remove_tag(c, *rm);
        } else if (const auto* cam = std::get_if<format::Ap2PlaceCameraTag>(&tag.payload)) {
            merge_camera(c->camera, *cam);
        } else if (const auto* da = std::get_if<format::Ap2DoActionTag>(&tag.payload)) {
            if (actions_enabled) run_script(da->bytecode, c);
        } else if (tag.tag_id == 0x81u) {
            if (actions_enabled && vm_.host != nullptr) {
                vm_.host->on_sound("");
                vm_.host->on_event("start_sound", "");
            }
        } else if (std::holds_alternative<format::Ap2UnknownTag>(tag.payload)) {

            ++telemetry_.unhandled_tag_count;
        }
    }

    if (actions_enabled) run_events(h, epoch, 0x2u);
}

void Stage::advance_clip(ClipInstance* c) {
    if (c == nullptr || c->timeline == nullptr || !c->playing) return;
    const ClipHandle h = c->handle;
    const int count = c->frame_count();
    if (count <= 0) return;
    const int next = c->playhead + 1;
    if (next >= count) {
        if (c == root_.get()) {
            if (!loop_root_ && count == 1) return;
            if (!loop_root_) {
                finished_ = true;
                c->playing = false;
                return;
            }
            root_wrapped_ = true;
            ++telemetry_.root_wrap_count;
        }

        run_goto(c, 0, true);
        c = clip(h);
        if (c != nullptr && c->loop_count < std::numeric_limits<int>::max()) {
            ++c->loop_count;
        }
    } else {
        c->playhead = next;
        execute_frame(c, next, true);
    }
}

void Stage::tick_subtree(ClipInstance* c) {
    if (c == nullptr) return;
    const ClipHandle self_h = c->handle;

    const auto base = child_scratch_.size();
    struct ScratchGuard {
        std::vector<ClipHandle>& scratch;
        std::size_t base;
        ~ScratchGuard() { scratch.resize(base); }
    } guard{child_scratch_, base};
    for (const ClipInstance* child : c->render_order) {
        child_scratch_.push_back(child->handle);
    }
    const auto end = child_scratch_.size();
    for (auto i = base; i < end; ++i) {
        const auto child_h = child_scratch_[i];
        ClipInstance* child = clip(child_h);
        if (child == nullptr) continue;
        tick_subtree(child);
    }
    if (ClipInstance* self = clip(self_h)) {
        advance_clip(self);
    }
}

void Stage::step(float dt) {
    (void)step_ex(dt);
}

StepResult Stage::step_ex(float dt, int max_catchup_steps) {
    if (!loaded_ || finished_ || stepping_ || resetting_ || goto_depth_ || instantiate_depth_ ||
        interpreter_depth_ ||
        !std::isfinite(dt) || !std::isfinite(speed_) || speed_ <= 0.0f || dt <= 0.0f)
        return {.root_finished = finished_};

    const double period = 1.0 / static_cast<double>(fps_);
    accumulator_ += static_cast<double>(dt) * static_cast<double>(speed_);
    if (accumulator_ < period) return {};
    const double whole = std::floor(accumulator_ / period);
    accumulator_ = std::fmod(accumulator_, period);
    constexpr auto max_ticks = std::numeric_limits<std::uint64_t>::max();
    const auto pending = whole >= static_cast<double>(max_ticks) ? max_ticks : static_cast<std::uint64_t>(whole);
    const auto ticks = max_catchup_steps > 0
        ? std::min(pending, static_cast<std::uint64_t>(max_catchup_steps)) : pending;
    auto result = advance_ticks(ticks);
    result.ticks_dropped = pending - ticks;
    telemetry_.ticks_dropped += result.ticks_dropped;
    return result;
}

StepResult Stage::step_ticks(int ticks) {
    return advance_ticks(ticks > 0 ? static_cast<std::uint64_t>(ticks) : 0);
}

float Stage::frame_alpha() const noexcept {
    return std::min(static_cast<float>(accumulator_ * static_cast<double>(fps_)),
                    std::nextafter(1.0f, 0.0f));
}

void Stage::set_loop_root(bool loop) noexcept {
    loop_root_ = loop;
    if (loop && finished_) {
        finished_ = false;
        if (root_) root_->playing = true;
    }
}

StepResult Stage::advance_ticks(std::uint64_t ticks) {
    if (!loaded_ || stepping_ || resetting_ || goto_depth_ || instantiate_depth_ ||
        interpreter_depth_ || finished_ || ticks == 0)
        return {.root_finished = finished_};
    vm_.budget_active = true;
    stepping_ = true;
    struct StepGuard {
        Stage& st;
        ~StepGuard() {
            st.stepping_ = false;
            st.vm_.budget_active = false;
        }
    } guard{*this};
    root_wrapped_ = false;
    std::uint64_t steps = 0;
    while (steps < ticks && !finished_) {
        if (!loop_root_ && root_ != nullptr && root_->playing && root_->timeline != nullptr) {
            const int count = root_->frame_count();
            if (count > 1 && root_->playhead + 1 >= count) {

                finished_ = true;
                root_->playing = false;
                ++steps;
                break;
            }
        }
        script_budget_ = 0;
        vm_.reset_execution_budget();
        if (interpolation_enabled_) capture_pose();
        ++tick_count_;
        ++telemetry_.step_count;
        vm_.tick = tick_count_;
        tick_subtree(root_.get());
        ++steps;
    }
    return {steps, 0, root_wrapped_, finished_};
}

void Stage::run_goto(ClipInstance* c, int target, bool play_after, bool run_actions) {
    if (c->timeline == nullptr) {
        c->playing = play_after;
        return;
    }
    const int count = c->frame_count();
    if (count <= 0) {
        c->playing = play_after;
        return;
    }
    target = std::clamp(target, 0, count - 1);
    const ClipHandle h = c->handle;
    const bool own_budget = (!stepping_ && goto_depth_ == 0 && !vm_.budget_active);
    if (own_budget) {
        script_budget_ = 0;
        vm_.reset_execution_budget();
        vm_.budget_active = true;
    }
    struct GotoBudgetGuard {
        Stage& st;
        bool active;
        ~GotoBudgetGuard() {
            if (active) st.vm_.budget_active = false;
        }
    } bguard{*this, own_budget};
    if (goto_depth_ >= kMaxGotoDepth) {
        record_guard(c, 0x47u, "goto re-entrancy budget exhausted");
        return;
    }
    ++goto_depth_;
    ++telemetry_.goto_count;
    ++c->timeline_epoch;
    if (c == root_.get()) finished_ = false;

    if (target > c->playhead) {

        for (int f = c->playhead + 1; f < target; ++f) {
            c = clip(h);
            if (c == nullptr) { --goto_depth_; return; }
            execute_frame(c, f, false);
        }
        c = clip(h);
        if (c == nullptr) { --goto_depth_; return; }
        c->playhead = target;
        execute_frame(c, target, run_actions);
    } else if (target < c->playhead) {

        rewind_replay(c, target);
        c = clip(h);
        if (c == nullptr) { --goto_depth_; return; }
        c->playhead = target;
    } else {
        c->playhead = target;
        execute_frame(c, target, run_actions);
    }

    if (ClipInstance* self = clip(h)) {
        self->playing = play_after;
    }
    --goto_depth_;
}

void Stage::rewind_replay(ClipInstance* c, int target) {
    ++telemetry_.rewind_count;

    std::map<std::uint32_t, AggEntry> agg;
    c->camera = {};
    const auto& tags = c->timeline->tags;
    const auto& frames = c->timeline->frames;
    for (int f = 0; f <= target && static_cast<std::size_t>(f) < frames.size(); ++f) {
        const auto& fr = frames[static_cast<std::size_t>(f)];
        const std::size_t begin = fr.start_tag;
        const std::size_t end = std::min(begin + fr.tag_count, tags.size());
        for (std::size_t i = begin; i < end; ++i) {
            if (const auto* po = std::get_if<format::Ap2PlaceObjectTag>(&tags[i].payload)) {
                const std::uint32_t depth = static_cast<std::uint32_t>(po->depth);
                const bool has_char = po->src_tag_id.has_value();
                auto it = agg.find(depth);
                if (it == agg.end()) {
                    if (has_char) {
                        agg.emplace(depth, AggEntry{po, {}, *po->src_tag_id, po->object_id, f, po->name});
                    }
                    continue;
                }
                auto& a = it->second;
                if (has_char && *po->src_tag_id != a.character_id) {

                    const auto name = po->name_ref ? po->name : po->is_update ? a.name : std::string_view{};
                    a = AggEntry{po, {}, *po->src_tag_id, po->object_id, po->is_update ? a.birth_frame : f, name};
                } else if (po->is_update || has_char) {
                    if (!po->is_update || po->object_id != 0u) a.object_id = po->object_id;
                    if (po->name_ref) a.name = po->name;
                    a.mods.push_back(po);
                }
            } else if (const auto* cam = std::get_if<format::Ap2PlaceCameraTag>(&tags[i].payload)) {
                merge_camera(c->camera, *cam);
            } else if (const auto* rm = std::get_if<format::Ap2RemoveObjectTag>(&tags[i].payload)) {
                const std::uint32_t depth = static_cast<std::uint32_t>(rm->depth);
                auto it = agg.find(depth);
                if (it != agg.end() &&
                    (rm->object_id == 0u || it->second.object_id == rm->object_id)) {
                    agg.erase(it);
                }
            }
        }
    }

    std::map<std::uint32_t, std::unique_ptr<ClipInstance>> old;
    old.swap(c->children);
    c->render_order.clear();

    for (const auto& [depth, a] : agg) {
        auto it = old.find(depth);
        ClipInstance* child = nullptr;
        bool swapped = false;
        if (it != old.end()) {
            child = it->second.get();
            swapped = child->character_id != a.character_id;
            if (swapped) swap_character(child, a.character_id);
            apply_place_components(child, *a.place, true);
            c->children.insert(old.extract(it));
        } else {
            instantiate(c, *a.place, a.birth_frame, false, a.character_id);
            const auto fresh = c->children.find(depth);
            if (fresh == c->children.end()) continue;
            child = fresh->second.get();
        }
        for (const auto* mod : a.mods) apply_place_components(child, *mod, false);
        child->placement_object_id = a.object_id;
        child->name = a.name;
        if (swapped && child->timeline != nullptr) execute_frame(child, 0, false);
    }

    for (const auto& [depth, oc] : old) {
        unregister_handles(oc.get());
    }
    c->rebuild_render_order();
}

int Stage::resolve_label(const ClipInstance* c, std::string_view label) const {
    if (c->timeline == nullptr) return -1;
    for (const auto& lbl : c->timeline->labels) {
        if (lbl.name == label) return static_cast<int>(lbl.frame);
    }
    const std::string lower = to_lower(label);
    for (const auto& lbl : c->timeline->labels) {
        if (to_lower(lbl.name) == lower) return static_cast<int>(lbl.frame);
    }
    return -1;
}

void Stage::deep_apply(ClipInstance* c, const std::function<void(ClipInstance*)>& fn) {
    fn(c);
    const auto order = c->render_order;
    for (ClipInstance* child : order) {
        if (handle_map_.find(child->handle.id) == handle_map_.end()) continue;
        deep_apply(child, fn);
    }
}

ClipHandle Stage::root() const noexcept {
    return root_ ? root_->handle : ClipHandle{};
}

ClipInstance* Stage::clip(ClipHandle h) const noexcept {
    if (h.id == 0u) return nullptr;
    const auto it = handle_map_.find(h.id);
    return it != handle_map_.end() ? it->second : nullptr;
}

ClipHandle Stage::find_path_impl(ClipHandle base, std::string_view path) const {
    if (path.empty()) return base;
    ClipHandle cur = base;
    if (path.starts_with("aep:")) {
        path.remove_prefix(4u);
        cur = root();
    } else if (path.front() == '/') {
        cur = root();
    }
    const auto parent_of = [&](ClipHandle h) -> ClipHandle {
        const ClipInstance* c = clip(h);
        return c != nullptr && c->parent != nullptr ? c->parent->handle : ClipHandle{};
    };
    std::size_t i = 0;
    while (i < path.size()) {

        if (path.compare(i, 2u, "..") == 0 &&
            (i + 2u >= path.size() || path[i + 2u] == '/' || path[i + 2u] == '.')) {
            cur = parent_of(cur);
            if (!cur.valid()) return ClipHandle{};
            i += 2u;
            continue;
        }
        if (path[i] == '/' || path[i] == '.') {
            ++i;
            continue;
        }
        const std::size_t sep = path.find_first_of("/.", i);
        const std::string_view seg = path.substr(i, sep == std::string_view::npos ? std::string_view::npos : sep - i);
        i = sep == std::string_view::npos ? path.size() : sep;
        if (seg == "_root") {
            cur = root();
        } else if (seg == "_parent") {
            cur = parent_of(cur);
        } else if (seg != "this") {
            cur = resolve_child(cur, seg);
        }
        if (!cur.valid()) return ClipHandle{};
    }
    return cur;
}

ClipHandle Stage::find_path(std::string_view path) const {
    return find_path_impl(root(), path);
}

ClipHandle Stage::find_path_from(ClipHandle base, std::string_view path) const {
    return find_path_impl(base, path);
}

void Stage::collect_dfs(const ClipInstance* c, std::vector<ClipHandle>& out) const {
    out.push_back(c->handle);
    for (const ClipInstance* child : c->render_order) {
        collect_dfs(child, out);
    }
}

ClipHandle Stage::traverse(ClipHandle from, Traversal mode) const {
    const ClipInstance* c = clip(from);
    if (c == nullptr) return ClipHandle{};
    switch (mode) {
        case Traversal::Timeline:
            return from;
        case Traversal::FirstChild:
            return c->render_order.empty() ? ClipHandle{} : c->render_order.front()->handle;
        case Traversal::TreeHead:
            return root();
        case Traversal::TreeTail: {
            if (!root_) return ClipHandle{};
            std::vector<ClipHandle> dfs;
            collect_dfs(root_.get(), dfs);
            return dfs.empty() ? ClipHandle{} : dfs.back();
        }
        case Traversal::DfsNext:
        case Traversal::DfsPrev: {
            if (!root_) return ClipHandle{};
            std::vector<ClipHandle> dfs;
            collect_dfs(root_.get(), dfs);
            for (std::size_t i = 0; i < dfs.size(); ++i) {
                if (dfs[i] == from) {
                    if (mode == Traversal::DfsNext) {
                        return i + 1u < dfs.size() ? dfs[i + 1u] : ClipHandle{};
                    }
                    return i > 0u ? dfs[i - 1u] : ClipHandle{};
                }
            }
            return ClipHandle{};
        }
        case Traversal::NextSameNameSibling:
        case Traversal::PrevSameNameSibling: {
            if (c->parent == nullptr) return ClipHandle{};
            std::vector<const ClipInstance*> same;
            for (const auto& [depth, child] : c->parent->children) {
                if (child->name == c->name) same.push_back(child.get());
            }
            for (std::size_t i = 0; i < same.size(); ++i) {
                if (same[i] == c) {
                    if (mode == Traversal::NextSameNameSibling) {
                        return i + 1u < same.size() ? same[i + 1u]->handle : ClipHandle{};
                    }
                    return i > 0u ? same[i - 1u]->handle : ClipHandle{};
                }
            }
            return ClipHandle{};
        }
    }
    return ClipHandle{};
}

bool Stage::get_visible(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr && c->visible;
}

void Stage::set_visible(ClipHandle h, bool visible) {
    if (ClipInstance* c = clip(h)) c->visible = visible;
}

Mat2x3 Stage::get_transform(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr ? c->transform : Mat2x3::identity();
}

void Stage::set_transform(ClipHandle h, const Mat2x3& m) {
    if (ClipInstance* c = clip(h)) c->transform = m;
}

ColorTransform Stage::get_color_transform(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr ? c->color : ColorTransform::identity();
}

void Stage::set_color_transform(ClipHandle h, const ColorTransform& ct) {
    if (ClipInstance* c = clip(h)) c->color = ct;
}

std::string Stage::get_text(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr ? c->text : std::string{};
}

void Stage::set_text(ClipHandle h, std::string_view text) {
    if (ClipInstance* c = clip(h)) c->text = std::string(text);
}

int Stage::current_frame(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr ? c->playhead : 0;
}

int Stage::frame_count(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr ? c->frame_count() : 0;
}

int Stage::loop_count(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr ? c->loop_count : 0;
}

void Stage::play(ClipHandle h) {
    if (ClipInstance* c = clip(h)) c->playing = true;
}

void Stage::stop(ClipHandle h) {
    if (ClipInstance* c = clip(h)) c->playing = false;
}

void Stage::goto_frame(ClipHandle h, int frame, bool play_after) {
    if (ClipInstance* c = clip(h)) run_goto(c, frame, play_after);
}

void Stage::seek_frame_silent(ClipHandle h, int frame) {
    if (ClipInstance* c = clip(h)) run_goto(c, frame, c->playing, false);
}

void Stage::goto_label(ClipHandle h, std::string_view label, bool play_after) {
    ClipInstance* c = clip(h);
    if (c == nullptr) return;
    const int frame = resolve_label(c, label);
    if (frame >= 0) run_goto(c, frame, play_after);
}

void Stage::next_frame(ClipHandle h) {
    ClipInstance* c = clip(h);
    if (c == nullptr || c->timeline == nullptr) return;
    const int count = c->frame_count();
    if (count <= 0) return;
    const int next = c->playhead + 1;
    if (next >= count) {
        if (c == root_.get() && !loop_root_) {
            c->playing = false;
            finished_ = true;
            return;
        }
        run_goto(c, 0, c->playing);
        if (auto* self = clip(h); self && self->loop_count < std::numeric_limits<int>::max())
            ++self->loop_count;
    } else {
        ++c->timeline_epoch;
        c->playhead = next;
        execute_frame(c, next, true);
    }
}

void Stage::prev_frame(ClipHandle h) {
    ClipInstance* c = clip(h);
    if (c == nullptr || c->timeline == nullptr) return;
    const int count = c->frame_count();
    if (count <= 0) return;
    const int next = c->playhead - 1;
    if (next < 0) {

        run_goto(c, count - 1, c->playing);
    } else {
        run_goto(c, next, c->playing);
    }
}

void Stage::deep_play(ClipHandle h) {
    if (ClipInstance* c = clip(h)) {
        deep_apply(c, [](ClipInstance* n) { n->playing = true; });
    }
}

void Stage::deep_stop(ClipHandle h) {
    if (ClipInstance* c = clip(h)) {
        deep_apply(c, [](ClipInstance* n) { n->playing = false; });
    }
}

void Stage::run_deep_goto(ClipHandle h, int target, bool play_after, bool is_requested_clip) {
    ClipInstance* c = clip(h);
    if (c == nullptr || c->frame_count() == 0) return;
    ++telemetry_.deep_goto_count;
    if (is_requested_clip || target != c->playhead) {
        run_goto(c, target, play_after);
    } else {
        c->playing = play_after;
    }
    c = clip(h);
    if (c == nullptr) return;

    const auto base = child_scratch_.size();
    struct ScratchGuard {
        std::vector<ClipHandle>& scratch;
        std::size_t base;
        ~ScratchGuard() { scratch.resize(base); }
    } guard{child_scratch_, base};
    for (const ClipInstance* child : c->render_order) child_scratch_.push_back(child->handle);

    const auto end = child_scratch_.size();
    for (auto i = base; i < end; ++i) {
        const auto child_handle = child_scratch_[i];
        const ClipInstance* parent = clip(h);
        const ClipInstance* child = clip(child_handle);
        if (parent == nullptr || child == nullptr) continue;
        const int count = child->frame_count();
        if (count <= 0) continue;
        int child_target = (parent->playhead - child->birth_frame) % count;
        if (child_target < 0) child_target += count;
        run_deep_goto(child_handle, child_target, play_after, false);
    }
}

void Stage::deep_goto_frame(ClipHandle h, int frame, bool play_after) {
    run_deep_goto(h, frame, play_after);
}

void Stage::deep_goto_label(ClipHandle h, std::string_view label, bool play_after) {
    if (const ClipInstance* c = clip(h)) {
        const int frame = resolve_label(c, label);
        if (frame >= 0) run_deep_goto(h, frame, play_after);
    }
}

void Stage::set_rect_mask(ClipHandle h, float l, float r, float t, float b) {
    ClipInstance* c = clip(h);
    if (c == nullptr) return;

    for (const auto& [depth, child] : c->children) {
        if (child->name == "aep_dummy") {
            c = child.get();
            break;
        }
    }
    c->rect_mask_lrtb = std::array<float, 4>{l, r, t, b};
}

void Stage::set_frame_control(ClipHandle h, int raw_depth, int frame) {
    if (ClipInstance* c = clip(h)) {
        if (const auto child = c->children.find(static_cast<std::uint32_t>(raw_depth));
            child != c->children.end()) {
            child->second->frame_control = frame;
            return;
        }
    }
    if (vm_.host) {
        vm_.host->on_log(1, "aep_set_frame_control: missing child at wire depth " + std::to_string(raw_depth));
    }
}

Mat2x3 Stage::compute_world(const ClipInstance* c) const {
    std::vector<const ClipInstance*> chain;
    for (const ClipInstance* p = c; p != nullptr; p = p->parent) chain.push_back(p);
    Mat2x3 world = Mat2x3::identity();
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const ClipInstance* p = *it;
        world = Mat2x3::multiply(world, Mat2x3::multiply(p->transform, pivot_shift(p)));
    }
    return world;
}

bool Stage::hit_test(ClipHandle h, float x, float y) const {
    const ClipInstance* c = clip(h);
    if (c == nullptr || !c->visible || !c->rect_mask_lrtb.has_value()) return false;
    const Mat2x3 w = compute_world(c);
    const float det = w.a * w.d - w.b * w.c;
    if (std::fabs(det) < 1e-12f) return false;
    const float dx = x - w.tx;
    const float dy = y - w.ty;
    const float lx = (w.d * dx - w.c * dy) / det;
    const float ly = (-w.b * dx + w.a * dy) / det;
    const auto& [l, r, t, b] = *c->rect_mask_lrtb;
    return lx >= l && lx <= r && ly >= t && ly <= b;
}

ClipHandle Stage::root_clip() const { return root(); }

bool Stage::clip_valid(ClipHandle h) const { return clip(h) != nullptr; }

ClipHandle Stage::clip_parent(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr && c->parent != nullptr ? c->parent->handle : ClipHandle{};
}

std::string Stage::clip_name(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    return c != nullptr ? c->name : std::string{};
}

std::string Stage::clip_target_path(ClipHandle h) const {
    const ClipInstance* c = clip(h);
    if (c == nullptr) return {};
    std::vector<std::string_view> parts;
    for (const ClipInstance* p = c; p != nullptr && p->parent != nullptr; p = p->parent) {
        parts.push_back(p->name);
    }
    std::string out = "/";
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        out += std::string(*it);
        out += "/";
    }
    if (out.size() > 1u) out.pop_back();
    return out;
}

ClipHandle Stage::resolve_child(ClipHandle base, std::string_view name) const {
    const ClipInstance* c = clip(base);
    if (c == nullptr || name.empty()) return ClipHandle{};
    for (const auto& [depth, child] : c->children) {
        if (child->name == name) return child->handle;
    }
    return ClipHandle{};
}

ClipHandle Stage::get_instance_at_depth(ClipHandle base, std::int32_t depth) const {
    const ClipInstance* c = clip(base);
    if (c == nullptr) return ClipHandle{};

    const std::int64_t key = static_cast<std::int64_t>(depth) + static_cast<std::int64_t>(kDepthBias);
    if (key < 0) return ClipHandle{};
    const auto it = c->children.find(static_cast<std::uint32_t>(key));
    return it != c->children.end() ? it->second->handle : ClipHandle{};
}

const vm::Value* Stage::find_clip_variable(ClipHandle h, std::string_view name) const {
    const ClipInstance* c = clip(h);
    if (c == nullptr) return nullptr;
    const auto it = c->variables.find(name);
    return it != c->variables.end() ? &it->second : nullptr;
}

void Stage::set_clip_variable(ClipHandle h, std::string_view name, vm::Value v) {
    if (ClipInstance* c = clip(h)) c->variables[std::string(name)] = std::move(v);
}

vm::Value Stage::get_clip_property(ClipHandle h, std::string_view name) const {
    const ClipInstance* c = clip(h);
    if (c == nullptr) return vm::Value{};
    if (name == "_x" || name == "x") return vm::Value{static_cast<double>(c->transform.tx)};
    if (name == "_y" || name == "y") return vm::Value{static_cast<double>(c->transform.ty)};
    if (name == "_xscale") return vm::Value{static_cast<double>(c->transform.a) * 100.0};
    if (name == "_yscale") return vm::Value{static_cast<double>(c->transform.d) * 100.0};
    if (name == "_rotation") {
        return vm::Value{static_cast<double>(std::atan2(c->transform.b, c->transform.a) * 180.0f / kPi)};
    }
    if (name == "_alpha") return vm::Value{static_cast<double>(c->color.mul.a) * 100.0};
    if (name == "_visible" || name == "visible") return vm::Value{c->visible};
    if (name == "_name" || name == "name") return vm::Value{c->name};
    if (name == "_target" || name == "target") return vm::Value{clip_target_path(h)};
    if (name == "_parent") {
        return c->parent != nullptr ? vm::Value{c->parent->handle} : vm::Value{};
    }
    if (name == "_root") return vm::Value{root()};
    if (name == "_currentframe" || name == "current_frame") return vm::Value{std::int32_t{c->playhead}};
    if (name == "_totalframes" || name == "frame_count" || name == "total_frames") {
        return vm::Value{std::int32_t{c->frame_count()}};
    }
    if (name == "loop_count") return vm::Value{std::int32_t{c->loop_count}};
    if (name == "text") return vm::Value{c->text};

    const ClipHandle child = resolve_child(h, name);
    if (child.valid()) return vm::Value{child};
    const auto it = c->variables.find(name);
    if (it != c->variables.end()) return it->second;
    return vm::Value{};
}

bool Stage::set_clip_property(ClipHandle h, std::string_view name, const vm::Value& v) {
    ClipInstance* c = clip(h);
    if (c == nullptr) return false;
    const double num = v.to_number();
    if (name == "_x" || name == "x") { c->transform.tx = static_cast<float>(num); return true; }
    if (name == "_y" || name == "y") { c->transform.ty = static_cast<float>(num); return true; }
    if (name == "_xscale") { c->transform.a = static_cast<float>(num / 100.0); return true; }
    if (name == "_yscale") { c->transform.d = static_cast<float>(num / 100.0); return true; }
    if (name == "_rotation") {
        const auto m = c->transform;
        const float previous = std::atan2(m.b, m.a);
        const float delta = static_cast<float>(num * kPi / 180.0) - previous;
        const float cosine = std::cos(delta);
        const float sine = std::sin(delta);
        c->transform.a = cosine * m.a - sine * m.b;
        c->transform.b = sine * m.a + cosine * m.b;
        c->transform.c = cosine * m.c - sine * m.d;
        c->transform.d = sine * m.c + cosine * m.d;
        return true;
    }
    if (name == "_alpha") { c->color.mul.a = static_cast<float>(num / 100.0); return true; }
    if (name == "_visible" || name == "visible") { c->visible = v.to_bool(); return true; }
    if (name == "_name" || name == "name") { c->name = v.to_string(); return true; }
    if (name == "text") { c->text = v.to_string(); return true; }
    if (name == "_currentframe" || name == "current_frame") {
        run_goto(c, vm::Value::to_int32(num), c->playing);
        return true;
    }
    if (name == "loop_count") { c->loop_count = vm::Value::to_int32(num); return true; }
    return false;
}

vm::Value Stage::get_clip_property_by_id(ClipHandle h, std::uint16_t builtin_id) const {
    const ClipInstance* c = clip(h);
    if (c == nullptr) return vm::Value{};
    switch (builtin_id) {
        case 0x1003u: {
            vm::Object obj;
            obj.members["x"] = vm::Value{static_cast<double>(c->transform.a) * 100.0};
            obj.members["y"] = vm::Value{static_cast<double>(c->transform.d) * 100.0};
            return vm::Value{vm_.objects.create(std::move(obj))};
        }
        case 0x1007u:
            return vm::Value{c->visible};
        case 0x1010u:
            return vm::Value{std::int32_t{c->playhead}};
        case 0x1011u:
            return vm::Value{std::int32_t{c->frame_count()}};
        case 0x1013u:
            return vm::Value{std::int32_t{c->loop_count}};
        case 0x101Eu:
            return vm::Value{false};
        default:
            return vm::Value{};
    }
}

bool Stage::set_clip_property_by_id(ClipHandle h, std::uint16_t builtin_id, const vm::Value& v) {
    ClipInstance* c = clip(h);
    if (c == nullptr) return false;
    switch (builtin_id) {
        case 0x1003u: {
            if (v.is_object()) {
                if (const vm::Object* o = vm_.objects.get(v.as_object())) {
                    const auto fx = o->members.find("x");
                    const auto fy = o->members.find("y");
                    if (fx != o->members.end()) c->transform.a = static_cast<float>(fx->second.to_number() / 100.0);
                    if (fy != o->members.end()) c->transform.d = static_cast<float>(fy->second.to_number() / 100.0);
                    return true;
                }
            }
            return false;
        }
        case 0x1007u:
            c->visible = v.to_bool();
            return true;
        case 0x1010u:
            run_goto(c, vm::Value::to_int32(v.to_number()), c->playing);
            return true;
        case 0x1013u:
            c->loop_count = vm::Value::to_int32(v.to_number());
            return true;
        case 0x101Eu:
            return true;
        default:
            return false;
    }
}

void Stage::clip_play(ClipHandle h) { play(h); }
void Stage::clip_stop(ClipHandle h) { stop(h); }
void Stage::clip_goto_frame(ClipHandle h, int frame, bool play_after) { goto_frame(h, frame, play_after); }
void Stage::clip_goto_label(ClipHandle h, std::string_view label, bool play_after) { goto_label(h, label, play_after); }
void Stage::clip_next_frame(ClipHandle h) { next_frame(h); }
void Stage::clip_prev_frame(ClipHandle h) { prev_frame(h); }
void Stage::clip_deep_play(ClipHandle h) { deep_play(h); }
void Stage::clip_deep_stop(ClipHandle h) { deep_stop(h); }
void Stage::clip_deep_goto_frame(ClipHandle h, int frame, bool play_after) { deep_goto_frame(h, frame, play_after); }
void Stage::clip_deep_goto_label(ClipHandle h, std::string_view label, bool play_after) { deep_goto_label(h, label, play_after); }
void Stage::clip_set_frame_control(ClipHandle h, int raw_depth, int frame) {
    set_frame_control(h, raw_depth, frame);
}

void Stage::clip_set_set_frame(ClipHandle h, int frame) {
    if (vm_.host && clip(h)) vm_.host->on_event("set_set_frame", std::to_string(frame));
}

void Stage::clip_set_rect_mask(ClipHandle h, float l, float r, float t, float b) {
    set_rect_mask(h, l, r, t, b);
}

void Stage::clip_set_text(ClipHandle h, std::string_view text) { set_text(h, text); }

std::string Stage::clip_text(ClipHandle h) const { return get_text(h); }

void Stage::emit_draw_list(render::DrawList& out) const {
    emit_interpolated_draw_list(out, 1.0f);
}

void Stage::set_interpolation_enabled(bool enabled) noexcept {
    if (enabled == interpolation_enabled_) return;
    interpolation_enabled_ = enabled;
    prev_pose_.clear();
}

void Stage::capture_pose() {
    prev_pose_.clear();
    prev_pose_.reserve(handle_map_.size());
    for (const auto& [id, clip] : handle_map_) {
        const bool visible = clip->visible &&
            (clip->frame_control < 0 || clip->playhead >= clip->frame_control - 1);
        prev_pose_.push_back({ClipHandle{id}, clip->timeline_epoch, clip->character_id, visible,
                             clip->enable_3d, clip->pivot, clip->transform, clip->color});
    }
    std::sort(prev_pose_.begin(), prev_pose_.end(),
              [](const Pose& a, const Pose& b) { return a.handle.id < b.handle.id; });
}

void Stage::emit_interpolated_draw_list(render::DrawList& out, float alpha) const {
    out.clear();
    if (!loaded_ || !root_) return;
    out.set_symbols(std::shared_ptr<const SymbolTable>(movie_, &movie_->symbols()));
    EmitState identity;
    if (!prev_pose_.empty() && !std::isnan(alpha)) identity.history_alpha = std::clamp(alpha, 0.0f, 1.0f);
    render::BlendMode stream_blend = render::BlendMode::Normal;
    if (identity.history_alpha < 1.0f) emit_clip<true>(root_.get(), identity, out, false, stream_blend);
    else emit_clip<false>(root_.get(), identity, out, false, stream_blend);
}

void Stage::set_texture_override(ClipHandle h, host::TextureOverride texture) {
    if (clip(h)) clip_textures_.insert_or_assign(h.id, texture);
}

void Stage::set_texture_override(SymbolId name, host::TextureOverride texture) {
    if (movie_ && !movie_->symbols().resolve(name).empty()) symbol_textures_.insert_or_assign(name, texture);
}

void Stage::set_texture_override(std::string_view name, host::TextureOverride texture) {
    if (movie_) set_texture_override(movie_->symbols().find(name), texture);
}

void Stage::clear_texture_override(ClipHandle h) { clip_textures_.erase(h.id); }
void Stage::clear_texture_override(SymbolId name) { symbol_textures_.erase(name); }
void Stage::clear_texture_override(std::string_view name) {
    if (movie_) clear_texture_override(movie_->symbols().find(name));
}

void Stage::clear_texture_overrides() noexcept {
    clip_textures_.clear();
    symbol_textures_.clear();
}

void Stage::draw_own_geometry(const ClipInstance* c, const EmitState& state, render::DrawList& out,
                              render::BlendMode& stream_blend) const {
    switch (c->kind) {
        case CharacterKind::Shape:
        case CharacterKind::Image:
        case CharacterKind::Text:
        case CharacterKind::EditText:
        case CharacterKind::MorphShape:
        case CharacterKind::Button: {
            render::DrawShapeCmd cmd;
            cmd.shape_id = c->character_id;
            cmd.ge2d_uv_remap = vm_.dialect.ge2d_uv_remap;
            cmd.shape_ref_id = c->shape_ref_id;
            cmd.texture_name_id = c->texture_name_id;
            cmd.transform = state.world;
            cmd.color = state.color;
            cmd.blend = state.blend;
            cmd.raw_blend_id = c->raw_blend;
            cmd.use_3d = state.use_3d && state.camera.focal_length.has_value();
            cmd.transform_3d = state.projection;
            const auto& projection = cmd.transform_3d.m;

            if (cmd.use_3d && projection[3] == 0 && projection[7] == 0 && projection[15] <= 0) {
                ++telemetry_.dropped_draw_items;
                break;
            }
            std::optional<host::TextureOverride> ov;
            if (const auto it = clip_textures_.find(c->handle.id); it != clip_textures_.end()) ov = it->second;
            else if (const auto by_name = symbol_textures_.find(c->texture_name_id);
                     by_name != symbol_textures_.end()) ov = by_name->second;
            else if (vm_.host != nullptr) {
                const auto name = out.texture_name(cmd);
                ov = vm_.host->clip_texture_override(c->handle.id);
                if (!ov && !name.empty()) ov = vm_.host->texture_override(name);
                if (!ov && !name.empty()) {
                    if (const auto resolved = vm_.host->resolve_texture(name)) cmd.texture_id = *resolved;
                }
            }
            if (ov) {
                cmd.texture_id = ov->texture_id;
                cmd.src_uv = Rect{ov->u0, ov->v0, ov->u1 - ov->u0, ov->v1 - ov->v0};
            }
            if (c->image_placement.has_value()) {

                cmd.dst_local = Rect{
                    static_cast<float>(c->image_placement->uv_x) / 20.0f,
                    static_cast<float>(c->image_placement->uv_y) / 20.0f,
                    0.0f, 0.0f};
            }
            cmd.text_span = out.append_text(c->text);
            out.draw_shape(cmd);
            stream_blend = cmd.blend;
            ++telemetry_.draw_items_emitted;
            break;
        }
        default:
            break;
    }
}

template<bool Interpolate>
void Stage::emit_clip(const ClipInstance* c, const EmitState& parent, render::DrawList& out, bool masker_mode,
                      render::BlendMode& stream_blend) const {
    if (!c->visible) return;

    if (c->frame_control >= 0 && c->playhead < c->frame_control - 1) return;

    EmitState s;
    s.use_3d = c->enable_3d || parent.use_3d;
    auto m = c->transform;
    auto pivot = c->pivot;
    auto color = c->color;
    if constexpr (Interpolate) {
        if (parent.history_alpha < 1.0f && !s.use_3d) {
            const auto prev = std::lower_bound(prev_pose_.begin(), prev_pose_.end(), c->handle.id,
                [](const Pose& pose, std::uint64_t id) { return pose.handle.id < id; });
            if (prev != prev_pose_.end() && prev->handle.id == c->handle.id && prev->epoch == c->timeline_epoch &&
                prev->character_id == c->character_id && prev->visible && !prev->use_3d) {
                const float alpha = parent.history_alpha;
                s.history_alpha = alpha;
                m = interpolate_transform(prev->transform, m, alpha);
                pivot = {std::lerp(prev->pivot.x, pivot.x, alpha), std::lerp(prev->pivot.y, pivot.y, alpha)};
                const auto blend = [alpha](Color4 a, Color4 b) {
                    return Color4{std::lerp(a.r, b.r, alpha), std::lerp(a.g, b.g, alpha),
                                  std::lerp(a.b, b.b, alpha), std::lerp(a.a, b.a, alpha)};
                };
                color = {blend(prev->color.mul, color.mul), blend(prev->color.add, color.add)};
            }
        }
    }
    Mat2x3 shift = Mat2x3::identity();
    shift.tx = -pivot.x;
    shift.ty = -pivot.y;
    s.world = Mat2x3::multiply(parent.world, Mat2x3::multiply(m, shift));
    const auto& [xz, yz, zx, zy, zz] = c->z_matrix;
    const float px = pivot.x, py = pivot.y, pz = c->pivot_z;
    Mat4 local;
    local.m = {m.a, m.b, zx, 0, m.c, m.d, zy, 0, xz, yz, zz, 0,
               m.tx - m.a * px - m.c * py - xz * pz,
               m.ty - m.b * px - m.d * py - yz * pz,
               c->tz - zx * px - zy * py - zz * pz, 1};
    s.world_3d = multiply3d(parent.world_3d, local);
    s.camera = parent.camera;
    merge_camera(s.camera, c->camera);
    if (s.use_3d && s.camera.focal_length) {
        const auto [cx, cy, cz] = s.camera.center.value_or(std::array<float, 3>{});
        const float f = *s.camera.focal_length;
        Mat4 camera;
        camera.m = {f, 0, 0, 0, 0, f, 0, 0, cx, cy, 0, 1,
                    -cx * (f + cz), -cy * (f + cz), 0, -cz};
        s.projection = multiply3d(camera, s.world_3d);
    }
    s.color = ColorTransform::compose(parent.color, color);
    s.active_rect_clip = parent.active_rect_clip;

    const bool prefer_placement_hsl = vm_.dialect.enable_hsv_filters && c->has_placement_hsl;
    s.hsv = parent.hsv;
    s.hsv_active = parent.hsv_active;
    const auto apply_hsv = [&](HsvShift effect, bool wire) {
        if (!s.hsv_active) {
            s.hsv = effect;

            if (wire) s.hsv.mono = false;
        } else if (effect.mono != s.hsv.mono) {
            s.hsv = effect;
        } else {
            s.hsv.hue += effect.hue;
            s.hsv.sat += effect.sat;
            s.hsv.val += effect.val;
        }
        s.hsv.hue = normalize_hue(s.hsv.hue);
        s.hsv.sat = clamp_sv(s.hsv.sat);
        s.hsv.val = clamp_sv(s.hsv.val);
        s.hsv_active = true;
    };
    const auto& local_hsv = c->hsv_shift;
    if (c->has_placement_hsl || local_hsv.mono || local_hsv.hue != 0 || local_hsv.sat != 0 || local_hsv.val != 0) {
        apply_hsv(local_hsv, c->has_placement_hsl);
    }
    for (const auto& f : c->filters) {
        if (prefer_placement_hsl && f.raw_type == 6u) continue;
        if (f.kind == render::FilterKind::Hsv || f.kind == render::FilterKind::HsvMono) {
            apply_hsv({f.hsv_hue, f.hsv_saturation, f.hsv_value, f.kind == render::FilterKind::HsvMono}, true);
        }
    }

    const auto plain = std::find_if(c->vector_mask.begin(), c->vector_mask.end(),
                                    [](const auto& slot) { return !slot.colored; });
    const bool has_plain_vector = plain != c->vector_mask.end();

    const std::uint8_t requested_blend = c->raw_blend != 0u ? c->raw_blend : parent.inherited_blend;
    s.inherited_blend = requested_blend;
    const bool preserved = render::blend_preserves_previous(requested_blend, vm_.dialect);
    const render::BlendMode eff = preserved ? stream_blend
                                            : render::resolve_blend_mode(requested_blend, vm_.dialect);
    s.blend = eff;

    const bool invisible = !masker_mode && owns_geometry(c->kind) &&
                           s.color.mul.a == 0.0f && s.color.add.a == 0.0f;

    const bool writes_geometry = owns_geometry(c->kind) && (!masker_mode || !has_plain_vector);
    const bool blend_layer = !invisible && (preserved
        ? writes_geometry && (eff != render::BlendMode::Normal || parent.blend_scope)
        : eff != render::BlendMode::Normal);
    if (blend_layer) {
        out.push_blend_layer(render::PushBlendLayerCmd{eff, c->raw_blend, s.color, false});
    }
    s.blend_scope = parent.blend_scope || blend_layer;
    const bool hsv_push =
        vm_.dialect.enable_hsv_filters &&
        (s.hsv.mono || s.hsv.hue != 0.0f || s.hsv.sat != 0.0f || s.hsv.val != 0.0f ||
         parent.hsv.hue != 0.0f || parent.hsv.sat != 0.0f || parent.hsv.val != 0.0f);
    if (hsv_push) {
        render::FilterSpec fs;
        fs.kind = s.hsv.mono ? render::FilterKind::HsvMono : render::FilterKind::Hsv;
        fs.raw_type = s.hsv.mono ? 101u : 100u;
        fs.hsv_hue = s.hsv.hue;
        fs.hsv_saturation = s.hsv.sat;
        fs.hsv_value = s.hsv.val;
        out.push_filter(render::PushFilterCmd{std::move(fs)});
    }
    const bool rect_push = c->rect_mask_lrtb.has_value();
    if (rect_push) {
        const auto& [l, r, t, b] = *c->rect_mask_lrtb;
        Rect rect{l, t, r - l, b - t};
        Mat2x3 rect_transform = s.world;
        if (s.use_3d && s.camera.focal_length) {
            rect = projected_rect_bounds(rect, s.projection);
            rect_transform = Mat2x3::identity();
        }
        s.active_rect_clip = std::make_pair(rect, rect_transform);
        if (parent.active_rect_clip) {
            const auto world_bounds = [](Rect q, const Mat2x3& matrix) {
                if (q.width < 0 || q.height < 0) return std::array<float, 4>{0, 0, -1, -1};
                const auto a = matrix.transform_point({q.x, q.y});
                const auto b = matrix.transform_point({q.x + q.width, q.y});
                const auto c0 = matrix.transform_point({q.x, q.y + q.height});
                const auto d = matrix.transform_point({q.x + q.width, q.y + q.height});
                return std::array<float, 4>{std::min({a.x, b.x, c0.x, d.x}), std::min({a.y, b.y, c0.y, d.y}),
                                            std::max({a.x, b.x, c0.x, d.x}), std::max({a.y, b.y, c0.y, d.y})};
            };
            const auto a = world_bounds(rect, rect_transform);
            const auto b0 = world_bounds(parent.active_rect_clip->first, parent.active_rect_clip->second);
            const auto x = std::max(a[0], b0[0]), y = std::max(a[1], b0[1]);
            const auto w = std::min(a[2], b0[2]) - x;
            const auto h = std::min(a[3], b0[3]) - y;
            s.active_rect_clip = std::make_pair(Rect{x, y, w, h}, Mat2x3::identity());
        }
        out.set_rect_clip(render::SetRectClipCmd{s.active_rect_clip->first, s.active_rect_clip->second});
    }

    std::size_t filter_count = 0;
    for (const auto& f : c->filters) {
        if (prefer_placement_hsl && f.raw_type == 6u) continue;
        if (f.kind == render::FilterKind::Hsv || f.kind == render::FilterKind::HsvMono) continue;
        out.push_filter(f);
        ++filter_count;
    }

    const auto emit_vector = [&](const VectorMaskSlot& slot) {
        const auto& rgba = slot.color;
        const auto& mul = s.color.mul;
        const auto& add_color = s.color.add;
        const Color4 tinted{rgba.r * mul.r + add_color.r, rgba.g * mul.g + add_color.g,
                            rgba.b * mul.b + add_color.b, rgba.a * mul.a + add_color.a};
        const bool has_triangles = !slot.indices.empty();
        const auto vertices = has_triangles ? std::span<const Vec2>(slot.vertices) : std::span<const Vec2>{};
        out.draw_vector_mask(render::DrawVectorMaskCmd{
            slot.slot, slot.colored, slot.colored ? tinted : rgba, {}, {}, s.world,
            s.use_3d && s.camera.focal_length.has_value(), s.projection}, vertices, slot.indices);
        if (has_triangles) ++telemetry_.vector_masks_emitted;
    };
    const bool vector_scope = has_plain_vector && !masker_mode;
    if (vector_scope) out.push_mask(render::PushMaskCmd{});
    bool wrote_plain = false;
    for (const auto& slot : c->vector_mask) {
        if (!slot.colored && !slot.indices.empty()) {
            emit_vector(slot);
            wrote_plain = true;
        }
    }

    if (has_plain_vector && !wrote_plain) emit_vector(*plain);
    if (vector_scope) out.activate_mask();
    for (const auto& slot : c->vector_mask) {
        if (slot.colored && !slot.indices.empty()) emit_vector(slot);
    }
    if (!masker_mode || !has_plain_vector) {
        if (invisible) ++telemetry_.culled_zero_alpha_items;
        else draw_own_geometry(c, s, out, stream_blend);
    }
    emit_children<Interpolate>(c, s, out, masker_mode, stream_blend);
    if (vector_scope) {
        out.deactivate_mask();
        out.pop_mask();
    }

    for (std::size_t i = 0; i < filter_count; ++i) out.pop_filter();
    if (rect_push) {
        if (parent.active_rect_clip.has_value()) {
            out.set_rect_clip(render::SetRectClipCmd{
                parent.active_rect_clip->first, parent.active_rect_clip->second});
        } else {
            out.set_rect_clip(render::SetRectClipCmd{std::nullopt, Mat2x3::identity()});
        }
    }
    if (hsv_push) out.pop_filter();
    if (blend_layer) out.pop_blend_layer();
}

template<bool Interpolate>
void Stage::emit_children(
    const ClipInstance* c, const EmitState& state, render::DrawList& out, bool masker_mode,
    render::BlendMode& stream_blend) const {
    if (masker_mode) {
        for (const ClipInstance* child : c->render_order) {
            emit_clip<Interpolate>(child, state, out, true, stream_blend);
        }
        return;
    }

    auto& masks = out.mask_scratch_;
    const auto base = masks.size();
    struct MaskGuard {
        std::vector<const ClipInstance*>& masks;
        std::size_t base;
        ~MaskGuard() { masks.resize(base); }
    } guard{masks, base};
    for (const ClipInstance* child : c->render_order) {
        const std::uint16_t d = child->wire_depth();

        const auto end = masks.size();
        auto first_expired = base;
        while (first_expired < end && d <= *masks[first_expired]->clip_depth) ++first_expired;
        if (first_expired < end) {
            auto next = base;
            for (auto i = base; i < end; ++i) {
                out.deactivate_mask();
                out.pop_mask();
                if (d <= *masks[i]->clip_depth) masks[next++] = masks[i];
            }
            masks.resize(next);
            for (auto i = base; i < next; ++i) {
                const auto* masker = masks[i];
                out.push_mask(render::PushMaskCmd{*masker->clip_depth, false});
                emit_clip<Interpolate>(masker, state, out, true, stream_blend);
                out.activate_mask();
            }
        }
        if (child->clip_depth.has_value()) {

            out.push_mask(render::PushMaskCmd{*child->clip_depth, false});
            emit_clip<Interpolate>(child, state, out, true, stream_blend);
            out.activate_mask();
            masks.push_back(child);
        } else {
            emit_clip<Interpolate>(child, state, out, false, stream_blend);
        }
    }
    while (masks.size() > base) {
        out.deactivate_mask();
        out.pop_mask();
        masks.pop_back();
    }
}

}
