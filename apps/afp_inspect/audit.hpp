#pragma once

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <ostream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "libafp/libafp.hpp"
#include "libafp/format/texture_decode.hpp"
#include "libafp/render/draw_list_validator.hpp"

namespace afp_inspect {

enum class AuditSeverity : std::uint8_t { P0 = 0, P1 = 1, P2 = 2 };

inline const char* severity_name(AuditSeverity s) noexcept {
    switch (s) {
        case AuditSeverity::P0: return "P0";
        case AuditSeverity::P1: return "P1";
        case AuditSeverity::P2: return "P2";
    }
    return "?";
}

struct AuditViolation {
    std::string rule;
    AuditSeverity severity = AuditSeverity::P0;
    std::string signature;
    std::string file;
    std::string clip;
    std::string mode;
    std::uint64_t tick = 0;
    std::string detail;
};

struct AuditOptions {
    bool strict = false;
    std::size_t max_files = 0;
    std::size_t top_n = 40;
    unsigned jobs = 1;
    int short_max = 180;
    int half_window = 30;
    std::uint64_t tick_cap = 20000;
    double remove_threshold = 0.05;
    std::uint64_t remove_min_samples = 4;
    double degenerate_threshold = 0.02;
    std::uint64_t degenerate_min_samples = 8;
    double leak_ratio = 1.5;
    std::size_t cluster_samples = 8;
    std::size_t movie_rule_samples = 8;
    std::size_t p0_sample_cap = 400;
};

struct AuditRuleCounts {
    std::uint64_t p0 = 0, p1 = 0, p2 = 0;
    [[nodiscard]] std::uint64_t total() const noexcept { return p0 + p1 + p2; }
};

struct AuditCluster {
    std::string rule;
    AuditSeverity severity = AuditSeverity::P0;
    std::string signature;
    std::uint64_t count = 0;
    std::set<std::string> files;
    std::vector<AuditViolation> samples;
};

struct AuditReport {

    std::uint64_t clips_audited = 0;
    std::uint64_t clips_load_failed = 0;
    std::uint64_t short_clips = 0;
    std::uint64_t long_clips = 0;
    std::uint64_t empty_timelines = 0;
    std::uint64_t script_free_movies = 0;
    std::uint64_t ticks_executed = 0;
    std::uint64_t ticks_validated = 0;
    std::uint64_t movies_truncated = 0;

    std::uint64_t tex_decoded_ok = 0;
    std::uint64_t tex_decode_failed = 0;
    std::uint64_t tex_bytes_decoded = 0;
    std::uint64_t tex_canvases_audited = 0;

    std::uint64_t w2_reset_checks = 0;
    std::uint64_t w2_reset_mismatches = 0;
    std::uint64_t w2_one_hop_checks = 0;
    std::uint64_t w2_one_hop_mismatches = 0;

    std::uint64_t w3_checks = 0;
    std::uint64_t w3_mismatches = 0;

    std::uint64_t remove_total = 0;
    std::uint64_t remove_id_mismatch = 0;
    std::uint64_t remove_depth_miss = 0;
    std::uint64_t w4_flagged_runs = 0;

    std::uint64_t contours_total = 0;
    std::uint64_t contours_ge3 = 0;
    std::uint64_t contours_curve = 0;
    std::uint64_t contours_significant_curve = 0;
    std::uint64_t contours_predicted_degenerate = 0;
    std::uint64_t empty_mask_contours_runtime = 0;
    std::uint64_t empty_mask_scopes = 0;
    std::uint64_t w5_unexpected_empty_runs = 0;
    std::uint64_t w5_not_subdivided = 0;

    std::uint64_t vm_diag_total = 0;
    std::uint64_t vm_diag_dropped = 0;
    std::uint64_t unhandled_tag_count = 0;
    std::uint64_t unhandled_flag_count = 0;
    std::map<std::string, std::uint64_t> vm_diag_by_kind;
    std::uint64_t leak_checks = 0;
    std::uint64_t leak_suspects = 0;
    std::uint64_t w6_bounded_oscillations = 0;
    std::uint64_t instance_walks = 0;

    std::map<std::string, AuditRuleCounts> rules;
    std::uint64_t total_p0 = 0, total_p1 = 0, total_p2 = 0;
    std::map<std::string, AuditCluster> clusters;
    std::vector<AuditViolation> p0_samples;
    const AuditOptions* options = nullptr;

    void add(AuditViolation v) {
        auto& rc = rules[v.rule];
        switch (v.severity) {
            case AuditSeverity::P0: ++rc.p0; ++total_p0; break;
            case AuditSeverity::P1: ++rc.p1; ++total_p1; break;
            case AuditSeverity::P2: ++rc.p2; ++total_p2; break;
        }
        std::string key = v.rule + "|" + severity_name(v.severity) + "|" + v.signature;
        auto& cluster = clusters[key];
        if (cluster.count == 0u) {
            cluster.rule = v.rule;
            cluster.severity = v.severity;
            cluster.signature = v.signature;
        }
        ++cluster.count;
        cluster.files.insert(v.file);
        const std::size_t sample_cap = options ? options->cluster_samples : 8u;
        if (cluster.samples.size() < sample_cap) cluster.samples.push_back(v);
        if (v.severity == AuditSeverity::P0) {
            const std::size_t p0_cap = options ? options->p0_sample_cap : 400u;
            if (p0_samples.size() < p0_cap) p0_samples.push_back(std::move(v));
        }
    }

    void merge(const AuditReport& other) {
        clips_audited += other.clips_audited;
        clips_load_failed += other.clips_load_failed;
        short_clips += other.short_clips;
        long_clips += other.long_clips;
        empty_timelines += other.empty_timelines;
        script_free_movies += other.script_free_movies;
        ticks_executed += other.ticks_executed;
        ticks_validated += other.ticks_validated;
        movies_truncated += other.movies_truncated;
        tex_decoded_ok += other.tex_decoded_ok;
        tex_decode_failed += other.tex_decode_failed;
        tex_bytes_decoded += other.tex_bytes_decoded;
        tex_canvases_audited += other.tex_canvases_audited;
        w2_reset_checks += other.w2_reset_checks;
        w2_reset_mismatches += other.w2_reset_mismatches;
        w2_one_hop_checks += other.w2_one_hop_checks;
        w2_one_hop_mismatches += other.w2_one_hop_mismatches;
        w3_checks += other.w3_checks;
        w3_mismatches += other.w3_mismatches;
        remove_total += other.remove_total;
        remove_id_mismatch += other.remove_id_mismatch;
        remove_depth_miss += other.remove_depth_miss;
        w4_flagged_runs += other.w4_flagged_runs;
        contours_total += other.contours_total;
        contours_ge3 += other.contours_ge3;
        contours_curve += other.contours_curve;
        contours_significant_curve += other.contours_significant_curve;
        contours_predicted_degenerate += other.contours_predicted_degenerate;
        empty_mask_contours_runtime += other.empty_mask_contours_runtime;
        empty_mask_scopes += other.empty_mask_scopes;
        w5_unexpected_empty_runs += other.w5_unexpected_empty_runs;
        w5_not_subdivided += other.w5_not_subdivided;
        vm_diag_total += other.vm_diag_total;
        vm_diag_dropped += other.vm_diag_dropped;
        unhandled_tag_count += other.unhandled_tag_count;
        unhandled_flag_count += other.unhandled_flag_count;
        for (const auto& [k, v] : other.vm_diag_by_kind) vm_diag_by_kind[k] += v;
        leak_checks += other.leak_checks;
        leak_suspects += other.leak_suspects;
        w6_bounded_oscillations += other.w6_bounded_oscillations;
        instance_walks += other.instance_walks;
        for (const auto& [k, v] : other.rules) {
            auto& dst = rules[k];
            dst.p0 += v.p0;
            dst.p1 += v.p1;
            dst.p2 += v.p2;
        }
        total_p0 += other.total_p0;
        total_p1 += other.total_p1;
        total_p2 += other.total_p2;
        for (const auto& [key, src] : other.clusters) {
            auto& dst = clusters[key];
            if (dst.count == 0u) {
                dst.rule = src.rule;
                dst.severity = src.severity;
                dst.signature = src.signature;
            }
            dst.count += src.count;
            dst.files.insert(src.files.begin(), src.files.end());
            const std::size_t sample_cap = options ? options->cluster_samples : 8u;
            for (const auto& s : src.samples) {
                if (dst.samples.size() >= sample_cap) break;
                dst.samples.push_back(s);
            }
        }
        const std::size_t p0_cap = options ? options->p0_sample_cap : 400u;
        for (const auto& s : other.p0_samples) {
            if (p0_samples.size() >= p0_cap) break;
            p0_samples.push_back(s);
        }
    }
};

inline std::string audit_json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8u);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

inline std::string audit_hex_u64(std::uint64_t v) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(v));
    return buf;
}

inline std::string audit_hex_u8(std::uint8_t v) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "0x%02X", static_cast<unsigned>(v));
    return buf;
}

struct AuditContour {
    std::uint8_t slot = 0;
    bool colored = false;
    std::size_t anchor_count = 0;
    bool curve = false;
    bool significant_curve = false;
    bool predicted_empty = false;
    std::string degenerate_kind;
    std::vector<afp::Vec2> anchors_dedup;
};

struct AuditCensus {
    std::deque<AuditContour> contours;
    std::map<std::uint32_t, std::vector<const AuditContour*>> by_slot;
    std::uint64_t total = 0;
    std::uint64_t ge3 = 0;
    std::uint64_t curve = 0;
    std::uint64_t significant_curve = 0;
    std::uint64_t predicted_degenerate_ge3 = 0;
    bool script_free = true;

    static std::uint32_t slot_key(std::uint8_t slot, bool colored) noexcept {
        return static_cast<std::uint32_t>(slot) | (colored ? 0x10000u : 0u);
    }
};

namespace audit_detail {

inline double cross2(afp::Vec2 a, afp::Vec2 b, afp::Vec2 c) noexcept {
    return (static_cast<double>(b.x) - a.x) * (static_cast<double>(c.y) - a.y) -
           (static_cast<double>(b.y) - a.y) * (static_cast<double>(c.x) - a.x);
}

inline bool vec_equal(afp::Vec2 a, afp::Vec2 b) noexcept { return a.x == b.x && a.y == b.y; }

inline std::vector<afp::Vec2> dedup_polygon(std::vector<afp::Vec2> poly) {
    poly.erase(std::unique(poly.begin(), poly.end(), vec_equal), poly.end());
    if (poly.size() > 1u && vec_equal(poly.front(), poly.back())) poly.pop_back();
    return poly;
}

inline afp::Vec2 bezier(afp::Vec2 a, afp::Vec2 b, afp::Vec2 c, afp::Vec2 d, double t) noexcept {
    const double u = 1.0 - t;
    const double w0 = u * u * u, w1 = 3.0 * u * u * t, w2 = 3.0 * u * t * t, w3 = t * t * t;
    return {static_cast<float>(w0 * a.x + w1 * b.x + w2 * c.x + w3 * d.x),
            static_cast<float>(w0 * a.y + w1 * b.y + w2 * c.y + w3 * d.y)};
}

inline bool segments_cross(afp::Vec2 a, afp::Vec2 b, afp::Vec2 c, afp::Vec2 d) noexcept {
    const double d1 = cross2(a, b, c), d2 = cross2(a, b, d);
    const double d3 = cross2(c, d, a), d4 = cross2(c, d, b);
    if (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
        ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) {
        return true;
    }
    return false;
}

inline bool polygon_self_intersects(const std::vector<afp::Vec2>& p) noexcept {
    const std::size_t n = p.size();
    if (n > 256u) return false;
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t i2 = (i + 1u) % n;
        for (std::size_t j = i + 2u; j < n; ++j) {
            const std::size_t j2 = (j + 1u) % n;
            if (j2 == i) continue;
            if (segments_cross(p[i], p[i2], p[j], p[j2])) return true;
        }
    }
    return false;
}

inline void census_contour(const afp::format::Ap2VectorMaskContour& src, bool colored,
                           AuditCensus& census) {
    AuditContour c;
    c.slot = src.slot;
    c.colored = colored;
    c.anchor_count = src.anchors.size();
    const bool handles_match = src.tangent_in.size() == src.anchors.size() &&
                               src.tangent_out.size() == src.anchors.size();
    c.curve = (src.vertex_flags & 0x10u) != 0u && handles_match && !src.anchors.empty();
    ++census.total;
    if (c.anchor_count >= 3u) ++census.ge3;
    if (c.curve) {
        ++census.curve;

        for (std::size_t i = 0; i < src.anchors.size(); ++i) {
            const std::size_t j = (i + 1u) % src.anchors.size();
            const auto dev_out = std::hypot(static_cast<double>(src.tangent_out[i].x) - src.anchors[i].x,
                                            static_cast<double>(src.tangent_out[i].y) - src.anchors[i].y);
            const auto dev_in = std::hypot(static_cast<double>(src.tangent_in[j].x) - src.anchors[j].x,
                                           static_cast<double>(src.tangent_in[j].y) - src.anchors[j].y);
            if (dev_out > 1.0 || dev_in > 1.0) {
                c.significant_curve = true;
                break;
            }
        }
        if (c.significant_curve) {
            ++census.significant_curve;
            c.anchors_dedup = dedup_polygon(src.anchors);
        }
    }
    if (c.anchor_count >= 3u) {
        if (c.anchor_count > 65535u) {
            c.predicted_empty = true;
            c.degenerate_kind = "oversize";
        } else {
            std::vector<afp::Vec2> poly;
            if (c.curve) {
                poly.push_back(src.anchors.front());
                for (std::size_t i = 0; i < src.anchors.size(); ++i) {
                    const std::size_t j = (i + 1u) % src.anchors.size();
                    for (int k = 1; k <= 8; ++k) {
                        poly.push_back(bezier(src.anchors[i], src.tangent_out[i], src.tangent_in[j],
                                              src.anchors[j], static_cast<double>(k) / 8.0));
                    }
                }
            } else {
                poly = src.anchors;
            }
            poly = dedup_polygon(std::move(poly));
            if (poly.size() < 3u) {
                c.predicted_empty = true;
                c.degenerate_kind = "collapsed";
            } else {
                double area = 0.0;
                for (std::size_t i = 1; i + 1u < poly.size(); ++i) {
                    area += cross2(poly[0], poly[i], poly[i + 1u]);
                }
                if (!std::isfinite(area) || area == 0.0) {
                    c.predicted_empty = true;
                    c.degenerate_kind = "collinear";
                } else if (polygon_self_intersects(poly)) {
                    c.predicted_empty = true;
                    c.degenerate_kind = "self_intersect";
                }
            }
        }
        if (c.predicted_empty) ++census.predicted_degenerate_ge3;
    }
    const std::uint32_t key = AuditCensus::slot_key(c.slot, c.colored);
    census.contours.push_back(std::move(c));
    census.by_slot[key].push_back(&census.contours.back());
}

inline void census_block(const afp::format::Ap2ContainerBlock& block, AuditCensus& census,
                         std::set<const afp::format::Ap2ContainerBlock*>& seen) {
    if (!seen.insert(&block).second) return;
    for (const auto& tag : block.tags) {
        if (const auto* po = std::get_if<afp::format::Ap2PlaceObjectTag>(&tag.payload)) {
            for (const auto& contour : po->vector_mask) census_contour(contour, false, census);
            if (po->colored_vector_mask.has_value()) {
                for (const auto& contour : po->colored_vector_mask->contours) {
                    census_contour(contour, true, census);
                }
            }
            for (const auto& ev : po->events) {
                if (ev.bytecode.has_value()) census.script_free = false;
            }
        } else if (std::holds_alternative<afp::format::Ap2DoActionTag>(tag.payload)) {
            census.script_free = false;
        } else if (const auto* sp = std::get_if<afp::format::Ap2DefineSpriteTag>(&tag.payload)) {
            if (sp->block) census_block(*sp->block, census, seen);
        }
    }
}

inline void put_f(std::string& out, float v) {
    const auto bits = std::bit_cast<std::uint32_t>(v);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08x", static_cast<unsigned>(bits));
    out += buf;
}

inline void put_mat(std::string& out, const afp::Mat2x3& m) {
    put_f(out, m.a); put_f(out, m.b); put_f(out, m.c);
    put_f(out, m.d); put_f(out, m.tx); put_f(out, m.ty);
}

inline void put_color4(std::string& out, const afp::Color4& c) {
    put_f(out, c.r); put_f(out, c.g); put_f(out, c.b); put_f(out, c.a);
}

inline void put_filter(std::string& out, const afp::render::FilterSpec& f) {
    out += std::to_string(static_cast<unsigned>(f.kind));
    out += ':';
    out += std::to_string(f.raw_type);
    out += ':';
    put_color4(out, f.primary_color);
    put_color4(out, f.secondary_color);
    put_f(out, f.blur_x); put_f(out, f.blur_y); put_f(out, f.angle);
    put_f(out, f.distance); put_f(out, f.strength);
    for (float v : f.color_matrix) put_f(out, v);
    put_f(out, f.hsv_hue); put_f(out, f.hsv_saturation); put_f(out, f.hsv_value);
    out += std::to_string(f.gradient_stops.size());
    for (const auto& stop : f.gradient_stops) {
        put_color4(out, stop.color);
        out += std::to_string(stop.ratio);
    }
    out += std::to_string(f.lut_data.size());
    for (std::uint8_t b : f.lut_data) out += std::to_string(b);
    out += ';';
}

inline std::string hop_snapshot(const afp::stage::Stage& stage) {
    std::string out;
    const auto* root = stage.clip(stage.root());
    if (root == nullptr) return out;

    out += "cam:";
    out += std::to_string(root->camera.flags);
    out += ':';
    out += std::to_string(root->camera.camera_id);
    if (root->camera.center.has_value()) {
        for (float v : *root->camera.center) put_f(out, v);
    }
    if (root->camera.focal_length.has_value()) put_f(out, *root->camera.focal_length);
    out += '|';
    for (const auto& [depth, child] : root->children) {
        out += "d" + std::to_string(depth) + "=";
        out += std::to_string(child->character_id);
        out += ':';
        out += std::to_string(child->placement_object_id);
        out += ':';
        out += child->name;
        out += ':';
        out += child->visible ? "v1" : "v0";
        out += ':';
        out += child->enable_3d ? "3d1" : "3d0";
        out += ':';
        out += std::to_string(child->frame_control);
        out += ':';
        out += child->clip_depth.has_value() ? std::to_string(*child->clip_depth) : std::string("-");
        out += ':';
        out += std::to_string(child->raw_blend);
        out += ':';
        put_mat(out, child->transform);
        put_f(out, child->pivot.x); put_f(out, child->pivot.y);
        put_color4(out, child->color.mul);
        put_color4(out, child->color.add);
        put_f(out, child->hsv_shift.hue); put_f(out, child->hsv_shift.sat);
        put_f(out, child->hsv_shift.val);
        out += child->hsv_shift.mono ? "m1" : "m0";
        put_f(out, child->tz);
        put_f(out, child->pivot_z);
        for (float v : child->z_matrix) put_f(out, v);
        if (child->rect_mask_lrtb.has_value()) {
            for (float v : *child->rect_mask_lrtb) put_f(out, v);
        } else {
            out += "norect";
        }
        out += ":f" + std::to_string(child->filters.size());
        for (const auto& f : child->filters) put_filter(out, f);
        out += ":m" + std::to_string(child->vector_mask.size());
        for (const auto& slot : child->vector_mask) {
            out += std::to_string(slot.slot);
            out += slot.colored ? "c1" : "c0";
            put_color4(out, slot.color);
            out += ":" + std::to_string(slot.vertices.size());
            for (const auto& v : slot.vertices) { put_f(out, v.x); put_f(out, v.y); }
            out += ":" + std::to_string(slot.indices.size());
            for (std::uint16_t idx : slot.indices) out += std::to_string(idx);
            out += ';';
        }
        out += "|";
    }
    return out;
}

inline std::size_t count_empty_mask_scopes(const afp::render::DrawList& list) {
    std::size_t empty = 0;
    std::vector<std::size_t> writing;
    for (const auto& cmd : list.commands()) {
        if (std::holds_alternative<afp::render::PushMaskCmd>(cmd)) {
            writing.push_back(0u);
        } else if (std::holds_alternative<afp::render::ActivateMaskCmd>(cmd)) {
            if (!writing.empty()) {
                if (writing.back() == 0u) ++empty;
                writing.pop_back();
            }
        } else if (!writing.empty() &&
                   (std::holds_alternative<afp::render::DrawShapeCmd>(cmd) ||
                    std::holds_alternative<afp::render::DrawVectorMaskCmd>(cmd))) {
            ++writing.back();
        }
    }
    return empty;
}

}

struct AuditMovieInput {
    const afp::format::Ap2Movie* movie = nullptr;
    const afp::Dialect* dialect = nullptr;
    std::string file;
    std::string clip;
};

inline void audit_movie(const AuditMovieInput& in, const AuditOptions& opts, AuditReport& report) {
    using namespace afp;
    using afp::render::DrawList;
    using afp::render::DrawListValidator;
    using afp::render::DrawListCanonicalizer;
    using afp::render::CanonicalizeOptions;
    using afp::stage::Stage;

    const auto add_v = [&](const char* rule, AuditSeverity sev, const char* signature,
                           const char* mode, std::uint64_t tick, std::string detail) {
        AuditViolation v;
        v.rule = rule;
        v.severity = sev;
        v.signature = signature;
        v.file = in.file;
        v.clip = in.clip;
        v.mode = mode;
        v.tick = tick;
        v.detail = std::move(detail);
        report.add(std::move(v));
    };

    AuditCensus census;
    {
        std::set<const format::Ap2ContainerBlock*> seen;
        audit_detail::census_block(in.movie->root, census, seen);
        for (const auto& init : in.movie->initializers) {
            if (init.bytecode.has_value()) census.script_free = false;
        }
    }
    report.contours_total += census.total;
    report.contours_ge3 += census.ge3;
    report.contours_curve += census.curve;
    report.contours_significant_curve += census.significant_curve;
    report.contours_predicted_degenerate += census.predicted_degenerate_ge3;
    if (census.script_free) ++report.script_free_movies;

    if (census.ge3 >= opts.degenerate_min_samples) {
        const double rate = static_cast<double>(census.predicted_degenerate_ge3) /
                            static_cast<double>(census.ge3);
        if (rate > opts.degenerate_threshold) {
            std::map<std::string, std::uint64_t> kinds;
            for (const auto& c : census.contours) {
                if (c.predicted_empty) ++kinds[c.degenerate_kind];
            }
            std::string detail = "degenerate " + std::to_string(census.predicted_degenerate_ge3) +
                                 "/" + std::to_string(census.ge3) + " contours (" +
                                 std::to_string(rate * 100.0) + "%)";
            for (const auto& [k, n] : kinds) detail += " " + k + "=" + std::to_string(n);
            add_v("W5", AuditSeverity::P1, "degenerate_contour_rate", "-", 0, std::move(detail));
        }
    }

    Stage stage(*in.dialect, nullptr);
    if (!stage.load(*in.movie)) {
        ++report.clips_load_failed;
        add_v("LOAD", AuditSeverity::P0, "stage_load_failed", "-", 0, "Stage::load returned false");
        return;
    }
    ++report.clips_audited;

    const bool external_deps = stage.loaded_movie()->analyze_script_purity().has_external_dependencies();
    const int n = stage.frame_count(stage.root());
    if (n <= 0) ++report.empty_timelines;
    const bool short_clip = n <= opts.short_max;
    if (short_clip) ++report.short_clips;
    else ++report.long_clips;

    const int hw = opts.half_window;
    const std::uint64_t reset_f = n > 1 ? static_cast<std::uint64_t>(short_clip ? n - 1 : std::min(n - 1, 2 * hw - 1)) : 0u;

    const std::uint64_t hop_f = short_clip ? 1u : static_cast<std::uint64_t>(2 * hw - 1);

    const CanonicalizeOptions golden = CanonicalizeOptions::golden();
    DrawList list;
    afp::render::DrawListValidationOptions vopts;
    vopts.max_issues = 8u;

    const auto validate_tick = [&](std::uint64_t tick, const char* mode) {
        stage.emit_draw_list(list);
        ++report.ticks_validated;
        const auto vr = DrawListValidator::validate(list, vopts);
        for (const auto& issue : vr.issues) {
            if (issue.code == afp::render::DrawListValidationCode::VectorMaskNoGeometry) {
                add_v("W5", AuditSeverity::P2, "mask_no_geometry", mode, tick,
                      "cmd#" + std::to_string(issue.command_index) + ": " + issue.message);
                continue;
            }
            const auto sev = issue.severity == afp::render::DrawListValidationSeverity::Error
                                 ? AuditSeverity::P0
                                 : AuditSeverity::P2;
            add_v("W1", sev, DrawListValidator::code_name(issue.code), mode, tick,
                  "cmd#" + std::to_string(issue.command_index) + ": " + issue.message);
        }

        const std::size_t empty_scopes = audit_detail::count_empty_mask_scopes(list);
        if (empty_scopes > 0u) {
            report.empty_mask_scopes += empty_scopes;
            add_v("W5", AuditSeverity::P0, "empty_mask_scope", mode, tick,
                  std::to_string(empty_scopes) + " PushMask->ActivateMask scope(s) wrote 0 primitives");
        }

        ++report.instance_walks;
        std::vector<const stage::ClipInstance*> stack{stage.clip(stage.root())};
        while (!stack.empty()) {
            const stage::ClipInstance* c = stack.back();
            stack.pop_back();
            if (c == nullptr) continue;
            const float scalars[] = {c->transform.a, c->transform.b, c->transform.c,
                                     c->transform.d, c->transform.tx, c->transform.ty,
                                     c->color.mul.r, c->color.mul.g, c->color.mul.b, c->color.mul.a,
                                     c->color.add.r, c->color.add.g, c->color.add.b, c->color.add.a,
                                     c->hsv_shift.hue, c->hsv_shift.sat, c->hsv_shift.val,
                                     c->tz, c->pivot.x, c->pivot.y};
            bool finite = true;
            for (float v : scalars) finite = finite && std::isfinite(v);
            if (finite && c->rect_mask_lrtb.has_value()) {
                for (float v : *c->rect_mask_lrtb) finite = finite && std::isfinite(v);
            }
            if (!finite) {
                add_v("W6", AuditSeverity::P0, "nonfinite_instance_state", mode, tick,
                      "clip '" + c->name + "' (char " + std::to_string(c->character_id) +
                          ") holds non-finite transform/color/rect state");
            }
            for (const auto& slot : c->vector_mask) {
                const auto it = census.by_slot.find(AuditCensus::slot_key(
                    static_cast<std::uint8_t>(slot.slot), slot.colored));
                if (it == census.by_slot.end() || it->second.size() != 1u) continue;
                const AuditContour* cand = it->second.front();
                if (!cand->significant_curve || cand->anchors_dedup.empty()) continue;
                if (slot.vertices.size() != cand->anchors_dedup.size()) continue;

                std::vector<std::uint64_t> a, b;
                const auto pack = [](afp::Vec2 v) {
                    return (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(v.x)) << 32u) |
                           std::bit_cast<std::uint32_t>(v.y);
                };
                for (const auto& v : slot.vertices) a.push_back(pack(v));
                for (const auto& v : cand->anchors_dedup) b.push_back(pack(v));
                std::sort(a.begin(), a.end());
                std::sort(b.begin(), b.end());
                if (a == b) {
                    ++report.w5_not_subdivided;
                    add_v("W5", AuditSeverity::P1, "curve_not_subdivided", mode, tick,
                          "clip '" + c->name + "' slot " + std::to_string(slot.slot) +
                              ": " + std::to_string(slot.vertices.size()) +
                              " verts == anchors despite significant bezier handles");
                }
            }
            for (const auto& entry : c->children) stack.push_back(entry.second.get());
        }
    };

    for (const bool loop_mode : {true, false}) {
        const char* mode = loop_mode ? "loop" : "noloop";
        stage.set_loop_root(loop_mode);
        if (!stage.reset()) {
            add_v("LOAD", AuditSeverity::P0, "stage_reset_failed", mode, 0, "Stage::reset returned false");
            continue;
        }

        validate_tick(0, mode);
        stage.emit_draw_list(list);
        const std::uint64_t hash0 = DrawListCanonicalizer::hash(list, golden);

        std::uint64_t total = 0;
        if (n <= 1) {
            total = 6u;
        } else if (short_clip) {
            total = loop_mode ? static_cast<std::uint64_t>(3 * n + 2)
                              : static_cast<std::uint64_t>(n + 5);
        } else {

            total = loop_mode ? static_cast<std::uint64_t>(3 * n + 2)
                              : static_cast<std::uint64_t>(n + 5);
        }
        if (total > opts.tick_cap) {
            total = opts.tick_cap;
            ++report.movies_truncated;
        }

        const auto in_window = [&](std::uint64_t t) {
            if (short_clip || n <= 1) return true;
            const auto ti = static_cast<int>(t);
            if (ti < 2 * hw) return true;
            if (ti >= n / 2 - hw && ti < n / 2 + hw) return true;
            if (ti >= n - 2 * hw && ti <= n + 3) return true;
            return false;
        };

        std::uint64_t hash_reset_fwd = hash0;
        std::uint64_t hash_w3_terminal = 0;
        bool have_w3_terminal = false;
        std::string hop_fwd;
        bool have_hop_fwd = false;
        std::vector<std::uint32_t> wrap_gauges;

        for (std::uint64_t t = 1; t <= total; ++t) {
            const auto sr = stage.step_ticks(1);
            ++report.ticks_executed;
            if (sr.root_wrapped) {
                wrap_gauges.push_back(stage.telemetry().active_instances);
            }
            if (in_window(t)) validate_tick(t, mode);
            if (t == reset_f) {
                stage.emit_draw_list(list);
                hash_reset_fwd = DrawListCanonicalizer::hash(list, golden);
            }
            if (census.script_free && n > 2 && t == hop_f) {
                hop_fwd = audit_detail::hop_snapshot(stage);
                have_hop_fwd = true;
            }
            if (!loop_mode && n > 1 && census.script_free) {

                if (t == static_cast<std::uint64_t>(n - 1)) {
                    stage.emit_draw_list(list);
                    hash_w3_terminal = DrawListCanonicalizer::hash(list, golden);
                    have_w3_terminal = true;
                }
                if (t == static_cast<std::uint64_t>(n + 2)) {
                    stage.emit_draw_list(list);
                    const std::uint64_t hash_late = DrawListCanonicalizer::hash(list, golden);
                    ++report.w3_checks;
                    if (!stage.is_finished()) {
                        ++report.w3_mismatches;
                        add_v("W3", AuditSeverity::P0, "root_not_finished", mode, t,
                              "non-looping root with " + std::to_string(n) +
                                  " frames is not finished at tick N+2");
                    } else if (have_w3_terminal && hash_late != hash_w3_terminal) {
                        ++report.w3_mismatches;
                        add_v("W3", AuditSeverity::P0, "terminal_frame_not_frozen", mode, t,
                              "DrawList at tick N+2 differs from terminal tick N-1 (hash " +
                                  audit_hex_u64(hash_w3_terminal) + " vs " + audit_hex_u64(hash_late) + ")");
                    }
                    break;
                }
            }
        }

        const auto& tel = stage.telemetry();
        report.remove_total += tel.remove_tag_count;
        report.remove_id_mismatch += tel.remove_id_mismatch_count;
        report.remove_depth_miss += tel.remove_depth_miss_count;
        report.empty_mask_contours_runtime += tel.empty_mask_contours;
        report.unhandled_tag_count += tel.unhandled_tag_count;
        report.unhandled_flag_count += tel.unhandled_flag_count;

        if (tel.remove_tag_count >= opts.remove_min_samples) {
            const double rate = static_cast<double>(tel.remove_id_mismatch_count) /
                                static_cast<double>(tel.remove_tag_count);
            if (rate > opts.remove_threshold) {
                ++report.w4_flagged_runs;
                add_v("W4", AuditSeverity::P1, "remove_id_mismatch_rate", mode, stage.tick_count(),
                      std::to_string(tel.remove_id_mismatch_count) + "/" +
                          std::to_string(tel.remove_tag_count) + " removes mismatched (" +
                          std::to_string(rate * 100.0) + "%)");
            }
        }

        if (tel.empty_mask_contours > 0u) {
            if (census.predicted_degenerate_ge3 == 0u && census.ge3 > 0u) {
                ++report.w5_unexpected_empty_runs;
                add_v("W5", AuditSeverity::P1, "unexpected_empty_tessellation", mode, stage.tick_count(),
                      std::to_string(tel.empty_mask_contours) +
                          " runtime empty contours but static probe predicts none degenerate");
            } else {
                add_v("W5", AuditSeverity::P2, "empty_mask_contours", mode, stage.tick_count(),
                      std::to_string(tel.empty_mask_contours) +
                          " empty contour applications; static census: " +
                          std::to_string(census.predicted_degenerate_ge3) + "/" +
                          std::to_string(census.ge3) + " anchors>=3 predicted degenerate");
            }
        }

        if (tel.unhandled_tag_count > 0u) {
            add_v("W6", AuditSeverity::P2, "unhandled_tags", mode, stage.tick_count(),
                  std::to_string(tel.unhandled_tag_count) + " frame tags without a runtime handler");
        }
        if (tel.unhandled_flag_count > 0u) {
            add_v("W6", AuditSeverity::P2, "unhandled_place_flags", mode, stage.tick_count(),
                  std::to_string(tel.unhandled_flag_count) + " place applications carry ignored flag bits");
        }

        const auto& vm = stage.vm_state();
        report.vm_diag_total += vm.diagnostics.size();
        report.vm_diag_dropped += vm.diagnostics_dropped;
        if (vm.diagnostics_dropped > 0u) {
            add_v("W6", AuditSeverity::P2, "diagnostics_dropped", mode, stage.tick_count(),
                  std::to_string(vm.diagnostics_dropped) + " diagnostic records refused (cap reached)");
        }
        for (const auto& d : vm.diagnostics) {
            const char* kind_name = "Unknown";
            AuditSeverity sev = AuditSeverity::P2;
            switch (d.kind) {
                case vm::VmDiagnostic::Kind::StackUnderflow:
                    kind_name = "StackUnderflow"; sev = AuditSeverity::P0; break;
                case vm::VmDiagnostic::Kind::TypeError:
                    kind_name = "TypeError"; sev = AuditSeverity::P0; break;
                case vm::VmDiagnostic::Kind::UnknownBuiltin:
                    kind_name = "UnknownBuiltin"; sev = AuditSeverity::P1; break;
                case vm::VmDiagnostic::Kind::Guard:
                    kind_name = "Guard"; sev = AuditSeverity::P1; break;
                case vm::VmDiagnostic::Kind::ResolveFailed:
                    kind_name = "ResolveFailed";
                    sev = external_deps ? AuditSeverity::P2 : AuditSeverity::P1;
                    break;
                case vm::VmDiagnostic::Kind::UnknownOpcode:
                    kind_name = "UnknownOpcode"; sev = AuditSeverity::P2; break;
                case vm::VmDiagnostic::Kind::UnimplementedOpcode:
                    kind_name = "UnimplementedOpcode"; sev = AuditSeverity::P2; break;
            }
            report.vm_diag_by_kind[kind_name] += 1u;
            std::string sig = std::string(kind_name) + ":" + audit_hex_u8(d.opcode);
            if (!d.function.empty()) sig += ":" + d.function;
            std::string where;
            const auto* target = stage.clip(d.target);
            if (target != nullptr) where = " clip='" + target->name + "'";
            add_v("W6", sev, sig.c_str(), mode, d.tick,
                  d.message + where + " frame=" + std::to_string(d.frame));
        }

        if (loop_mode && wrap_gauges.size() >= 3u) {
            ++report.leak_checks;
            const std::uint32_t prev = wrap_gauges[wrap_gauges.size() - 2u];
            const std::uint32_t last = wrap_gauges.back();
            const std::uint32_t prior_max = *std::max_element(
                wrap_gauges.begin(), wrap_gauges.end() - 1);
            if (last > prev && last > prior_max && last - prev >= 4u &&
                static_cast<double>(last) > static_cast<double>(prev) * opts.leak_ratio) {
                if (census.script_free) {
                    ++report.leak_suspects;
                    add_v("W6", AuditSeverity::P0, "periodic_instance_leak",
                          mode, stage.tick_count(),
                          "active instances at consecutive wraps " + std::to_string(prev) + " -> " +
                              std::to_string(last) + " (new high over " + std::to_string(prior_max) + ", " +
                              std::to_string(wrap_gauges.size()) + " cycles, script-free)");
                } else {

                    std::vector<std::uint32_t> extra;
                    for (int k = 0; k < 4; ++k) {
                        const auto probe = stage.step_ticks(n);
                        report.ticks_executed += probe.ticks_advanced;
                        if (probe.root_wrapped) {
                            extra.push_back(stage.telemetry().active_instances);
                        }
                    }
                    const bool revisited = !extra.empty() &&
                        *std::min_element(extra.begin(), extra.end()) <= prior_max;
                    if (revisited) {
                        ++report.w6_bounded_oscillations;
                        std::string gauges;
                        for (std::uint32_t g : wrap_gauges) gauges += std::to_string(g) + ",";
                        for (std::uint32_t g : extra) gauges += std::to_string(g) + ",";
                        add_v("W6", AuditSeverity::P2, "bounded_instance_oscillation",
                              mode, stage.tick_count(),
                              "wrap gauges [" + gauges + "] revisited <= " +
                                  std::to_string(prior_max) + " within 4 extra cycles (bounded, scripted)");
                    } else {
                        ++report.leak_suspects;
                        add_v("W6", AuditSeverity::P1, "periodic_instance_leak",
                              mode, stage.tick_count(),
                              "active instances at consecutive wraps " + std::to_string(prev) + " -> " +
                                  std::to_string(last) + " (new high over " + std::to_string(prior_max) +
                                  ", sustained through " + std::to_string(wrap_gauges.size() + extra.size()) +
                                  " cycles, scripted)");
                    }
                }
            }
        }

        {
            if (!stage.reset()) {
                add_v("LOAD", AuditSeverity::P0, "stage_reset_failed", mode, reset_f,
                      "reset before replay returned false");
            } else {
                if (reset_f > 0u) (void)stage.step_ticks(static_cast<int>(reset_f));
                stage.emit_draw_list(list);
                const std::uint64_t hash_replay = DrawListCanonicalizer::hash(list, golden);
                ++report.w2_reset_checks;
                if (hash_replay != hash_reset_fwd) {
                    ++report.w2_reset_mismatches;
                    add_v("W2", AuditSeverity::P0, "reset_replay_divergence", mode, reset_f,
                          "reset()+step(" + std::to_string(reset_f) + ") hash " +
                              audit_hex_u64(hash_replay) + " != forward hash " +
                              audit_hex_u64(hash_reset_fwd));
                }
            }
        }

        if (loop_mode && census.script_free && n > 2 && have_hop_fwd && !hop_fwd.empty()) {

            const auto* root = stage.clip(stage.root());
            if (root != nullptr) {
                const int current = root->playhead;
                const int target = static_cast<int>(hop_f);
                int delta = (target + 1 - current) % n;
                if (delta < 0) delta += n;
                if (delta > 0) (void)stage.step_ticks(delta);
                const auto* root_now = stage.clip(stage.root());
                if (root_now != nullptr && root_now->playhead > target) {
                    stage.goto_frame(stage.root(), target, true);
                    const std::string hop_rewind = audit_detail::hop_snapshot(stage);
                    ++report.w2_one_hop_checks;
                    if (hop_rewind != hop_fwd) {
                        ++report.w2_one_hop_mismatches;

                        const std::size_t common = std::min(hop_rewind.size(), hop_fwd.size());
                        std::size_t pos = 0;
                        while (pos < common && hop_rewind[pos] == hop_fwd[pos]) ++pos;
                        const std::string first_diff = hop_fwd.substr(pos, 96u);
                        add_v("W2", AuditSeverity::P0, "one_hop_rewind_divergence", mode, hop_f,
                              "1-hop placement state after rewind differs near: " + first_diff);
                    }
                }
            }
        }
    }
}

inline void audit_tdxt_decode(afp::format::ByteSpan data, const afp::format::TdxtHeader& header,
                              const afp::Dialect& dialect, const std::string& file,
                              const std::string& clip, const AuditOptions& opts, AuditReport& report) {
    auto decoded = afp::format::decode_tdxt_rgba8(data, header, dialect.texture_format_dialect);
    if (!decoded.ok()) {
        ++report.tex_decode_failed;
        AuditViolation v;
        v.rule = "TEX";
        v.severity = AuditSeverity::P1;
        v.signature = "tdxt_decode_failed";
        v.file = file;
        v.clip = clip;
        v.mode = "-";
        v.detail = decoded.error.message + " (format " + audit_hex_u8(header.format_id) + ", " +
                   std::to_string(header.width) + "x" + std::to_string(header.height) + ")";
        report.add(std::move(v));
        return;
    }
    const std::size_t expected = static_cast<std::size_t>(header.width) * header.height * 4u;
    if (decoded.value->size() != expected) {
        ++report.tex_decode_failed;
        AuditViolation v;
        v.rule = "TEX";
        v.severity = AuditSeverity::P1;
        v.signature = "tdxt_size_mismatch";
        v.file = file;
        v.clip = clip;
        v.mode = "-";
        v.detail = "decoded " + std::to_string(decoded.value->size()) + " bytes, expected " +
                   std::to_string(expected);
        report.add(std::move(v));
        return;
    }
    ++report.tex_decoded_ok;
    report.tex_bytes_decoded += decoded.value->size();
    (void)opts;
}

inline void audit_ifs_canvas(afp::format::ByteSpan data, const afp::format::IfsArchive& arc,
                             const afp::format::IfsTextureCanvasMetadata& canvas,
                             const afp::Dialect& dialect, const std::string& file,
                             const AuditOptions& opts, AuditReport& report,
                             std::set<std::string>& consumed) {
    ++report.tex_canvases_audited;
    const auto fail = [&](const char* signature, const std::string& detail) {
        ++report.tex_decode_failed;
        AuditViolation v;
        v.rule = "TEX";
        v.severity = AuditSeverity::P1;
        v.signature = signature;
        v.file = file;
        v.clip = "tex:" + (canvas.path.empty() ? std::string("<images>") : canvas.path);
        v.mode = "-";
        v.detail = detail;
        report.add(std::move(v));
    };
    const auto& table = afp::format::texture_format_table();
    const auto format = std::find_if(table.begin(), table.end(),
                                     [&](const auto& f) { return f.name == canvas.format; });
    if (format == table.end()) {
        fail("canvas_unknown_format", "unknown IFS texture format '" + canvas.format + "'");
        return;
    }
    auto [width, height] = canvas.size;
    if (!width || !height) {
        for (const auto& image : canvas.images) {
            const auto& rect = image.has_imgrect ? image.imgrect_2x : image.uvrect_2x;
            width = std::max(width, rect[1] / 2 + rect[1] % 2);
            height = std::max(height, rect[3] / 2 + rect[3] % 2);
        }
    }
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        fail("canvas_invalid_size", "invalid canvas size " + std::to_string(width) + "x" +
                                        std::to_string(height));
        return;
    }
    const auto w = static_cast<std::uint16_t>(width);
    const auto h = static_cast<std::uint16_t>(height);
    const auto decode = [&](afp::format::ByteSpan source, std::uint16_t tw, std::uint16_t th) {
        const auto wire = afp::format::lookup_texture_format(format->id, dialect.texture_format_dialect);
        const auto active = wire && wire->name == format->name ? dialect.texture_format_dialect
                                                               : afp::TextureFormatDialect::Standard;
        return afp::format::decode_texture_rgba8(source, tw, th, format->id, active);
    };
    const auto check_size = [&](const std::vector<std::uint8_t>& pixels, std::uint16_t tw,
                                std::uint16_t th, const std::string& member) {
        const std::size_t expected = static_cast<std::size_t>(tw) * th * 4u;
        if (pixels.size() != expected) {
            fail("canvas_size_mismatch", member + ": decoded " + std::to_string(pixels.size()) +
                                             " bytes, expected " + std::to_string(expected));
            return false;
        }
        return true;
    };
    if (const auto* whole = canvas.path.empty() ? nullptr : arc.find_entry(canvas.path)) {
        consumed.insert(whole->path);
        auto raw = afp::format::extract_ifs_entry(data, *whole);
        if (!raw.ok()) {
            fail("canvas_extract_failed", raw.error.message);
            return;
        }
        auto decoded = decode(*raw.value, w, h);
        if (!decoded.ok()) {
            fail("canvas_decode_failed", decoded.error.message + " (format " + canvas.format + ")");
            return;
        }
        if (!check_size(*decoded.value, w, h, canvas.path)) return;
        ++report.tex_decoded_ok;
        report.tex_bytes_decoded += decoded.value->size();
    } else {
        bool ok = true;
        std::size_t bytes = 0;
        for (const auto& image : canvas.images) {
            const auto* entry = arc.find_entry(image.path);
            if (!entry) {
                fail("canvas_missing_member", "missing IFS texture member " + image.path);
                ok = false;
                break;
            }
            consumed.insert(entry->path);
            const auto& rect = image.has_imgrect ? image.imgrect_2x : image.uvrect_2x;
            const auto l = rect[0] / 2, r = rect[1] / 2, t = rect[2] / 2, b = rect[3] / 2;
            if (l < 0 || t < 0 || r <= l || b <= t || r > width || b > height) {
                fail("canvas_invalid_rect", "invalid image rectangle for " + image.name);
                ok = false;
                break;
            }
            auto raw = afp::format::extract_ifs_entry(data, *entry);
            if (!raw.ok()) {
                fail("canvas_extract_failed", image.name + ": " + raw.error.message);
                ok = false;
                break;
            }
            const auto iw = static_cast<std::uint16_t>(r - l);
            const auto ih = static_cast<std::uint16_t>(b - t);
            auto decoded = decode(*raw.value, iw, ih);
            if (!decoded.ok()) {
                fail("canvas_decode_failed", image.name + ": " + decoded.error.message +
                                                 " (format " + canvas.format + ")");
                ok = false;
                break;
            }
            if (!check_size(*decoded.value, iw, ih, image.name)) {
                ok = false;
                break;
            }
            bytes += decoded.value->size();
        }
        if (ok) {
            ++report.tex_decoded_ok;
            report.tex_bytes_decoded += bytes;
        }
    }
    (void)opts;
}

inline void write_violation_json(std::ostream& os, const AuditViolation& v) {
    os << "{\"rule\":\"" << audit_json_escape(v.rule) << "\",\"severity\":\""
       << severity_name(v.severity) << "\",\"signature\":\"" << audit_json_escape(v.signature)
       << "\",\"file\":\"" << audit_json_escape(v.file) << "\",\"clip\":\""
       << audit_json_escape(v.clip) << "\",\"mode\":\"" << audit_json_escape(v.mode)
       << "\",\"tick\":" << v.tick << ",\"detail\":\"" << audit_json_escape(v.detail) << "\"}";
}

template <class ScanStats>
inline void write_audit_json(std::ostream& os, const std::string& target, const ScanStats& s,
                             const AuditReport& r, const AuditOptions& opts, double elapsed_seconds) {
    os << "{\n";
    os << "  \"version\": \"" << audit_json_escape(afp::kVersionString) << "\",\n";
    os << "  \"mode\": \"audit\",\n";
    os << "  \"target\": \"" << audit_json_escape(target) << "\",\n";
    os << "  \"elapsed_seconds\": " << elapsed_seconds << ",\n";
    os << "  \"options\": {\"strict\":" << (opts.strict ? "true" : "false")
       << ",\"jobs\":" << opts.jobs << ",\"max_files\":" << opts.max_files
       << ",\"short_max\":" << opts.short_max << ",\"half_window\":" << opts.half_window
       << ",\"tick_cap\":" << opts.tick_cap << ",\"top_n\":" << opts.top_n << "},\n";
    os << "  \"files\": {\"scanned\":" << s.files_scanned << ",\"parsed\":" << s.files_parsed
       << ",\"failed\":" << s.files_failed << "},\n";
    os << "  \"items\": {\"ifs_entries_total\":" << s.ifs_entries_total
       << ",\"ap2_parsed\":" << s.ap2_parsed << ",\"ap2_failed\":" << s.ap2_failed
       << ",\"ge2d_parsed\":" << s.ge2d_parsed << ",\"ge2d_failed\":" << s.ge2d_failed
       << ",\"tdxt_parsed\":" << s.tdxt_parsed << ",\"tdxt_failed\":" << s.tdxt_failed
       << ",\"bsi_parsed\":" << s.bsi_parsed << ",\"bsi_failed\":" << s.bsi_failed
       << ",\"tex_canvases_ok\":" << s.tex_canvases_ok
       << ",\"tex_canvases_failed\":" << s.tex_canvases_failed << "},\n";
    os << "  \"clips\": {\"audited\":" << r.clips_audited << ",\"load_failed\":" << r.clips_load_failed
       << ",\"short\":" << r.short_clips << ",\"long\":" << r.long_clips
       << ",\"empty_timelines\":" << r.empty_timelines
       << ",\"script_free\":" << r.script_free_movies
       << ",\"ticks_executed\":" << r.ticks_executed
       << ",\"ticks_validated\":" << r.ticks_validated
       << ",\"tick_cap_truncated\":" << r.movies_truncated << "},\n";
    os << "  \"textures\": {\"canvases_audited\":" << r.tex_canvases_audited
       << ",\"decoded_ok\":" << r.tex_decoded_ok << ",\"decode_failed\":" << r.tex_decode_failed
       << ",\"bytes_decoded\":" << r.tex_bytes_decoded << "},\n";
    os << "  \"totals\": {\"p0\":" << r.total_p0 << ",\"p1\":" << r.total_p1
       << ",\"p2\":" << r.total_p2 << "},\n";
    os << "  \"watchdogs\": {";
    bool first = true;
    for (const auto& [rule, counts] : r.rules) {
        if (!first) os << ",";
        first = false;
        os << "\n    \"" << audit_json_escape(rule) << "\": {\"p0\":" << counts.p0
           << ",\"p1\":" << counts.p1 << ",\"p2\":" << counts.p2 << "}";
    }
    os << (first ? "},\n" : "\n  },\n");
    os << "  \"w2\": {\"reset_checks\":" << r.w2_reset_checks
       << ",\"reset_mismatches\":" << r.w2_reset_mismatches
       << ",\"one_hop_checks\":" << r.w2_one_hop_checks
       << ",\"one_hop_mismatches\":" << r.w2_one_hop_mismatches << "},\n";
    os << "  \"w3\": {\"checks\":" << r.w3_checks << ",\"mismatches\":" << r.w3_mismatches << "},\n";
    os << "  \"w4\": {\"remove_total\":" << r.remove_total
       << ",\"id_mismatch\":" << r.remove_id_mismatch
       << ",\"depth_miss\":" << r.remove_depth_miss
       << ",\"global_mismatch_rate\":"
       << (r.remove_total > 0u ? static_cast<double>(r.remove_id_mismatch) / static_cast<double>(r.remove_total) : 0.0)
       << ",\"flagged_runs\":" << r.w4_flagged_runs << "},\n";
    os << "  \"w5\": {\"contours_total\":" << r.contours_total
       << ",\"contours_ge3\":" << r.contours_ge3
       << ",\"contours_curve\":" << r.contours_curve
       << ",\"contours_significant_curve\":" << r.contours_significant_curve
       << ",\"predicted_degenerate_ge3\":" << r.contours_predicted_degenerate
       << ",\"empty_mask_contours_runtime\":" << r.empty_mask_contours_runtime
       << ",\"empty_mask_scopes\":" << r.empty_mask_scopes
       << ",\"unexpected_empty_runs\":" << r.w5_unexpected_empty_runs
       << ",\"not_subdivided\":" << r.w5_not_subdivided << "},\n";
    os << "  \"w6\": {\"diagnostics_total\":" << r.vm_diag_total
       << ",\"diagnostics_dropped\":" << r.vm_diag_dropped
       << ",\"unhandled_tag_count\":" << r.unhandled_tag_count
       << ",\"unhandled_flag_count\":" << r.unhandled_flag_count
       << ",\"leak_checks\":" << r.leak_checks << ",\"leak_suspects\":" << r.leak_suspects
       << ",\"bounded_oscillations\":" << r.w6_bounded_oscillations
       << ",\"instance_walks\":" << r.instance_walks << ",\"by_kind\": {";
    first = true;
    for (const auto& [k, v] : r.vm_diag_by_kind) {
        if (!first) os << ",";
        first = false;
        os << "\n      \"" << audit_json_escape(k) << "\": " << v;
    }
    os << (first ? "}},\n" : "\n    }},\n");
    os << "  \"cluster_count\":" << r.clusters.size() << ",\n";
    os << "  \"clusters\": [";

    std::vector<const AuditCluster*> ordered;
    ordered.reserve(r.clusters.size());
    for (const auto& [key, cluster] : r.clusters) ordered.push_back(&cluster);
    std::sort(ordered.begin(), ordered.end(), [](const AuditCluster* a, const AuditCluster* b) {
        if (a->severity != b->severity) return a->severity < b->severity;
        if (a->count != b->count) return a->count > b->count;
        if (a->rule != b->rule) return a->rule < b->rule;
        return a->signature < b->signature;
    });
    std::size_t emitted_per_sev[3] = {0u, 0u, 0u};
    first = true;
    for (const AuditCluster* c : ordered) {
        const auto sev_idx = static_cast<std::size_t>(c->severity);
        if (emitted_per_sev[sev_idx] >= opts.top_n) continue;
        ++emitted_per_sev[sev_idx];
        if (!first) os << ",";
        first = false;
        os << "\n    {\"rule\":\"" << audit_json_escape(c->rule) << "\",\"severity\":\""
           << severity_name(c->severity) << "\",\"signature\":\"" << audit_json_escape(c->signature)
           << "\",\"count\":" << c->count << ",\"files_affected\":" << c->files.size()
           << ",\"samples\":[";
        bool sfirst = true;
        for (const auto& sample : c->samples) {
            if (!sfirst) os << ",";
            sfirst = false;
            os << "\n      ";
            write_violation_json(os, sample);
        }
        os << (sfirst ? "]}" : "\n    ]}");
    }
    os << (first ? "],\n" : "\n  ],\n");
    os << "  \"p0_samples\": [";
    first = true;
    for (const auto& v : r.p0_samples) {
        if (!first) os << ",";
        first = false;
        os << "\n    ";
        write_violation_json(os, v);
    }
    os << (first ? "],\n" : "\n  ],\n");
    os << "  \"errors\": {\"total\":" << s.total_errors << ",\"samples\":[";
    first = true;
    for (const auto& err : s.sample_errors) {
        if (!first) os << ",";
        first = false;
        os << "\n    \"" << audit_json_escape(err) << "\"";
    }
    os << (first ? "]},\n" : "\n  ]},\n");
    os << "  \"coverage_notes\": [\n"
       << "    \"Long clips (>" << opts.short_max << " frames) validate head/mid/tail windows; frames between windows execute but are not emitted/validated.\",\n"
       << "    \"W2 1-hop rewind comparison and W3 terminal freeze run only for script-free movies; child playheads are excluded by design.\",\n"
       << "    \"W4/W5/W6 counters cover forward runs; reset-replay telemetry is not double counted.\",\n"
       << "    \"ResolveFailed is graded P2 when the movie has external dependencies (no host attached).\",\n"
       << "    \"Periodic instance leak needs >=3 wraps and a strict new high (>1.5x vs previous). Script-free growth is P0; scripted suspects get a +4-cycle boundedness re-probe: revisiting the earlier gauge range downgrades to P2 bounded_instance_oscillation, sustained growth stays P1.\",\n"
       << "    \"explicit_clip silent fallback and paired-filter double application are not observable without core diagnostics; left to A3.\"\n"
       << "  ]\n";
    os << "}\n";
}

inline void print_audit_text(std::ostream& os, const std::string& target, const AuditReport& r,
                             const AuditOptions& opts, double elapsed_seconds) {
    os << "afp_inspect audit (" << afp::kVersionString << ") target: " << target << "\n";
    os << "  elapsed=" << elapsed_seconds << "s jobs=" << opts.jobs
       << " clips=" << r.clips_audited << " (short=" << r.short_clips << " long=" << r.long_clips
       << " load_failed=" << r.clips_load_failed << ")\n";
    os << "  ticks executed=" << r.ticks_executed << " validated=" << r.ticks_validated << "\n";
    os << "  textures decoded_ok=" << r.tex_decoded_ok << " failed=" << r.tex_decode_failed << "\n";
    os << "  TOTALS: P0=" << r.total_p0 << " P1=" << r.total_p1 << " P2=" << r.total_p2 << "\n";
    for (const auto& [rule, counts] : r.rules) {
        os << "    " << rule << ": P0=" << counts.p0 << " P1=" << counts.p1 << " P2=" << counts.p2 << "\n";
    }
    os << "  W2 reset=" << r.w2_reset_mismatches << "/" << r.w2_reset_checks
       << " 1-hop=" << r.w2_one_hop_mismatches << "/" << r.w2_one_hop_checks
       << "  W3=" << r.w3_mismatches << "/" << r.w3_checks
       << "  W4 mismatch=" << r.remove_id_mismatch << "/" << r.remove_total
       << "  W5 empty_scopes=" << r.empty_mask_scopes
       << "  W6 leaks=" << r.leak_suspects << "/" << r.leak_checks
       << " bounded_osc=" << r.w6_bounded_oscillations << "\n";

    std::vector<const AuditCluster*> ordered;
    for (const auto& [key, cluster] : r.clusters) ordered.push_back(&cluster);
    std::sort(ordered.begin(), ordered.end(), [](const AuditCluster* a, const AuditCluster* b) {
        if (a->severity != b->severity) return a->severity < b->severity;
        if (a->count != b->count) return a->count > b->count;
        return a->signature < b->signature;
    });
    std::size_t shown[3] = {0u, 0u, 0u};
    for (const AuditCluster* c : ordered) {
        const auto idx = static_cast<std::size_t>(c->severity);
        if (shown[idx] >= 10u) continue;
        ++shown[idx];
        os << "  [" << severity_name(c->severity) << "] " << c->rule << " " << c->signature
           << " x" << c->count << " (" << c->files.size() << " files)\n";
        if (!c->samples.empty()) {
            const auto& s0 = c->samples.front();
            os << "      e.g. " << s0.file << " :: " << s0.clip << " @" << s0.tick << ": "
               << s0.detail.substr(0u, 160u) << "\n";
        }
    }
}

}
