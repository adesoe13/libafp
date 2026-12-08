#pragma once

#include "fnv1a.hpp"
#include "json.hpp"
#include "libafp/gpu_sdl/package_loader.hpp"
#include "libafp/render/draw_list_validator.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afp_viewer {

namespace fs = std::filesystem;
using afp::gpu_sdl::PackageAssetBinder;
using afp::gpu_sdl::RenderOptions;
using afp::gpu_sdl::RenderStats;
using afp::gpu_sdl::SdlGpuRenderer;
using Json = afp_apps::json::Value;

inline constexpr int kExitRegression = 1;
inline constexpr int kExitUsage = 2;
inline constexpr int kExitRenderError = 3;

inline constexpr const char* kBaselineFormat = "libafp-canary-baseline";

[[nodiscard]] inline int fail(std::string_view message) {
    std::cerr << "afp_viewer: " << message << '\n';
    return 1;
}

[[nodiscard]] inline afp::Rect logical_bounds(const PackageAssetBinder& package) {
    const auto [l, r, t, b] = package.header().rect_lrtb;
    return {static_cast<float>(l), static_cast<float>(t),
            r > l ? static_cast<float>(r - l) : 640.0f, b > t ? static_cast<float>(b - t) : 480.0f};
}

[[nodiscard]] inline RenderOptions render_options(const PackageAssetBinder& package) {
    return {package.header().has_bg_color ? package.header().bg_color : afp::Color4{0, 0, 0, 0},
            logical_bounds(package)};
}

inline void advance(PackageAssetBinder& package, std::uint64_t count) {
    auto& stage = package.stage();
    while (count != 0) {
        const auto batch = std::min(count, static_cast<std::uint64_t>(std::numeric_limits<int>::max()));
        if (stage.step_ticks(static_cast<int>(batch)).ticks_advanced != batch) break;
        count -= batch;
    }
}

[[nodiscard]] inline bool save_bmp(const char* file, unsigned w, unsigned h, std::vector<std::uint8_t>& pixels) {
    const auto surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>(
        SDL_CreateSurfaceFrom(static_cast<int>(w), static_cast<int>(h), SDL_PIXELFORMAT_RGBA32,
                              pixels.data(), static_cast<int>(w * 4)), SDL_DestroySurface);
    return surface && SDL_SaveBMP(surface.get(), file);
}

struct BatchOptions {
    std::string manifest_path;
    std::string out_path;
    std::string compare_path;
    std::string only;
    std::string dump_dir;
    unsigned width = 0;
    unsigned height = 0;
};

struct ManifestCanary {
    std::string id;
    std::string file;
    std::string clip;
    std::vector<std::uint64_t> frames;
};

[[nodiscard]] inline bool read_file(const std::string& path, std::string& out, std::string& error) {
    std::ifstream in(fs::path(path), std::ios::binary);
    if (!in) {
        error = "cannot open " + path;
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (in.bad()) {
        error = "cannot read " + path;
        return false;
    }
    return true;
}

[[nodiscard]] inline bool write_text_file(const std::string& path, const std::string& text, std::string& error) {
    std::ofstream out(fs::path(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "cannot open " + path + " for writing";
        return false;
    }
    out << text << '\n';
    out.flush();
    if (!out) {
        error = "failed writing " + path;
        return false;
    }
    return true;
}

[[nodiscard]] inline std::set<std::string, std::less<>> split_ids(const std::string& text) {
    std::set<std::string, std::less<>> ids;
    std::size_t begin = 0;
    for (;;) {
        const std::size_t comma = text.find(',', begin);
        const std::size_t end = comma == std::string::npos ? text.size() : comma;
        std::string_view id(text.data() + begin, end - begin);
        const auto first = id.find_first_not_of(" \t");
        id = first == std::string_view::npos ? std::string_view{} : id.substr(first);
        const auto last = id.find_last_not_of(" \t");
        if (last != std::string_view::npos) id = id.substr(0, last + 1u);
        if (!id.empty()) ids.emplace(id);
        if (comma == std::string::npos) break;
        begin = comma + 1u;
    }
    return ids;
}

[[nodiscard]] inline bool load_manifest(const std::string& path, std::vector<ManifestCanary>& canaries,
                                        std::string& manifest_bytes, std::string& error) {
    if (!read_file(path, manifest_bytes, error)) return false;
    const auto parsed = afp_apps::json::parse(manifest_bytes);
    if (!parsed.ok) {
        error = path + ": invalid JSON at byte " + std::to_string(parsed.offset) + ": " + parsed.error;
        return false;
    }
    const Json& root = parsed.value;
    const Json* format = root.find("format");
    const Json* list = root.find("canaries");
    if (!format || format->as_string() != "libafp-canary-manifest" || !list || !list->is(Json::Type::Array)) {
        error = path + ": not a libafp-canary-manifest (expected \"format\" and \"canaries\")";
        return false;
    }
    const fs::path base = fs::path(path).parent_path();
    for (const Json& entry : list->as_array()) {
        const Json* id = entry.find("id");
        const Json* file = entry.find("file");
        const Json* clip = entry.find("clip");
        const Json* frames = entry.find("frames");
        if (!id || !file || !clip || !frames || !frames->is(Json::Type::Array)) {
            error = path + ": canary entry without id / file / clip / frames";
            return false;
        }
        ManifestCanary canary;
        canary.id = id->as_string();
        canary.file = file->as_string();
        canary.clip = clip->as_string();
        if (canary.file.empty()) {
            error = path + ": canary " + canary.id + " has an empty file";
            return false;
        }

        const fs::path file_path(canary.file);
        if (file_path.is_relative()) canary.file = (base / file_path).string();
        std::uint64_t previous = 0;
        for (const Json& frame : frames->as_array()) {
            const Json* tick = frame.find("tick");
            if (!tick || tick->as_int() < 0) {
                error = path + ": canary " + canary.id + " has a frame without a non-negative tick";
                return false;
            }
            const auto value = static_cast<std::uint64_t>(tick->as_int());
            if (value < previous) {
                error = path + ": canary " + canary.id + " frames are not in ascending tick order";
                return false;
            }
            previous = value;
            canary.frames.push_back(value);
        }
        if (canary.frames.empty()) {
            error = path + ": canary " + canary.id + " has no frames";
            return false;
        }
        canaries.push_back(std::move(canary));
    }
    return true;
}

struct StatField {
    const char* name;
    std::uint32_t RenderStats::* member;
    bool dropped;
};
inline constexpr StatField kStatFields[]{
    {"commands", &RenderStats::commands, false},
    {"draw_shapes", &RenderStats::draw_shapes, false},
    {"vector_masks", &RenderStats::vector_masks, false},
    {"mask_scopes", &RenderStats::mask_scopes, false},
    {"blend_layers", &RenderStats::blend_layers, false},
    {"filters", &RenderStats::filters, false},
    {"rect_clips", &RenderStats::rect_clips, false},
    {"draw_calls", &RenderStats::draw_calls, false},
    {"mask_draw_calls", &RenderStats::mask_draw_calls, false},
    {"triangles", &RenderStats::triangles, false},
    {"dropped_missing_texture", &RenderStats::dropped_missing_texture, true},
    {"dropped_unsupported_blend", &RenderStats::dropped_unsupported_blend, true},
    {"dropped_unsupported_filter", &RenderStats::dropped_unsupported_filter, true},
    {"dropped_invalid_lut", &RenderStats::dropped_invalid_lut, true},
    {"dropped_bad_indices", &RenderStats::dropped_bad_indices, true},
    {"dropped_empty_mask", &RenderStats::dropped_empty_mask, true},
    {"dropped_invalid_quad", &RenderStats::dropped_invalid_quad, true},
    {"dropped_empty_scissor", &RenderStats::dropped_empty_scissor, true},
    {"dropped_no_triangles", &RenderStats::dropped_no_triangles, true},
    {"dropped_unsupported_primitive", &RenderStats::dropped_unsupported_primitive, true},
    {"aborted", &RenderStats::aborted, false},
};

struct FrameResult {
    std::uint64_t tick = 0;
    bool ok = false;
    std::string error;
    unsigned width = 0, height = 0;
    std::uint32_t commands = 0;
    std::uint64_t ir_hash = 0;
    std::uint64_t pixel_hash = 0;
    std::uint64_t nonzero_pixels = 0;
    RenderStats stats;
};

struct CanaryResult {
    const ManifestCanary* manifest = nullptr;
    std::string error;
    std::vector<FrameResult> frames;
};

struct Totals {
    std::size_t canaries = 0, frames = 0, frames_ok = 0, frames_error = 0;
    std::uint64_t ticks_stepped = 0;
    RenderStats stats;
};

[[nodiscard]] inline Json stats_json(const RenderStats& stats) {
    Json object = Json::object();
    for (const StatField& field : kStatFields) {
        object.set(field.name, Json::of(static_cast<std::uint64_t>(stats.*field.member)));
    }
    return object;
}

inline std::vector<CanaryResult> run_canaries(SdlGpuRenderer& renderer, const std::vector<ManifestCanary>& canaries,
                                              const BatchOptions& options, Totals& totals) {
    std::vector<CanaryResult> results;
    results.reserve(canaries.size());
    if (!options.dump_dir.empty()) {
        std::error_code ec;
        fs::create_directories(fs::path(options.dump_dir), ec);
    }
    for (std::size_t i = 0; i < canaries.size();) {
        std::size_t end = i;
        while (end < canaries.size() && canaries[end].file == canaries[i].file) ++end;
        PackageAssetBinder package(renderer);
        std::string load_error;
        if (const auto err = package.load(fs::path(canaries[i].file)); !err.ok()) {
            load_error = "package load failed: " + err.message;
        }
        for (std::size_t k = i; k < end; ++k) {
            const ManifestCanary& manifest = canaries[k];
            CanaryResult result;
            result.manifest = &manifest;
            result.frames.resize(manifest.frames.size());
            for (std::size_t f = 0; f < manifest.frames.size(); ++f) result.frames[f].tick = manifest.frames[f];
            const auto fail_all = [&](std::string message) {
                result.error = message;
                for (auto& frame : result.frames) frame.error = message;
            };
            if (!load_error.empty()) {
                fail_all(load_error);
                results.push_back(std::move(result));
                continue;
            }
            if (const auto err = package.select_clip(manifest.clip); !err.ok()) {
                fail_all("clip load failed: " + err.message);
                results.push_back(std::move(result));
                continue;
            }
            const auto bounds = logical_bounds(package);
            const auto width = options.width != 0u ? options.width : static_cast<unsigned>(bounds.width);
            const auto height = options.height != 0u ? options.height : static_cast<unsigned>(bounds.height);

            if (width == 0u || height == 0u || static_cast<std::uint64_t>(width) * height > 268435456ull) {
                fail_all("invalid render size " + std::to_string(width) + "x" + std::to_string(height));
                results.push_back(std::move(result));
                continue;
            }
            const RenderOptions options_for_package = render_options(package);
            afp::render::DrawList list;
            std::uint64_t current = 0;
            for (FrameResult& frame : result.frames) {
                const auto delta = frame.tick - current;
                advance(package, delta);
                current = frame.tick;
                totals.ticks_stepped += delta;
                frame.width = width;
                frame.height = height;
                try {
                    package.stage().emit_draw_list(list);
                    frame.commands = static_cast<std::uint32_t>(list.size());
                    frame.ir_hash = afp::render::DrawListCanonicalizer::hash(
                        list, afp::render::CanonicalizeOptions::golden());
                    auto rgba = renderer.render_to_rgba8(list, width, height, options_for_package, &frame.stats);
                    if (!rgba.ok()) {
                        frame.error = "render failed: " + rgba.error.message;
                        continue;
                    }
                    const std::span<const std::uint8_t> pixels(*rgba.value);
                    frame.pixel_hash = afp_apps::fnv1a64(pixels);
                    for (std::size_t p = 3; p < pixels.size(); p += 4) frame.nonzero_pixels += pixels[p] != 0u ? 1u : 0u;
                    if (!options.dump_dir.empty()) {
                        const fs::path bmp = fs::path(options.dump_dir) / (manifest.id + "_" + std::to_string(frame.tick) + ".bmp");
                        if (!save_bmp(bmp.string().c_str(), width, height, *rgba.value)) {
                            frame.error = "cannot write " + bmp.string() + ": " + SDL_GetError();
                            continue;
                        }
                    }
                    frame.ok = true;
                } catch (const std::exception& e) {
                    frame.error = std::string("exception: ") + e.what();
                }
            }
            results.push_back(std::move(result));
        }
        i = end;
    }
    for (const auto& result : results) {
        totals.canaries += result.error.empty() ? 1u : 0u;
        for (const auto& frame : result.frames) {
            ++totals.frames;
            if (frame.ok) ++totals.frames_ok;
            else ++totals.frames_error;
            for (const StatField& field : kStatFields) totals.stats.*field.member += frame.stats.*field.member;
        }
    }
    return results;
}

[[nodiscard]] inline Json build_baseline(const std::vector<CanaryResult>& results, const Totals& totals,
                                         const BatchOptions& options, const std::string& manifest_bytes,
                                         const char* gpu_driver) {
    Json root = Json::object();
    Json hash_algorithm = Json::object();
    hash_algorithm.set("pixels", Json::str("fnv1a64")).set("draw_list_ir", Json::str("fnv1a64"));
    Json gpu = Json::object();
    gpu.set("driver", Json::str(std::string(gpu_driver ? gpu_driver : "")));
    Json manifest = Json::object();
    manifest.set("path", Json::str(options.manifest_path))
        .set("fnv1a64", Json::str(afp_apps::hex64(afp_apps::fnv1a64(
            {reinterpret_cast<const std::uint8_t*>(manifest_bytes.data()), manifest_bytes.size()}))));
    root.set("format", Json::str(kBaselineFormat))
        .set("schema_version", Json::of(std::int64_t{1}))
        .set("tool", Json::str("afp_viewer"))
        .set("libafp_version", Json::str(std::string(afp::kVersionString)))
        .set("mode", Json::str("batch"))
        .set("hash_algorithm", std::move(hash_algorithm))
        .set("ir_hash_profile", Json::str("DrawListCanonicalizer::hash(CanonicalizeOptions::golden())"))
        .set("gpu", std::move(gpu))
        .set("manifest", std::move(manifest));
    if (options.width != 0u || options.height != 0u) {
        Json size = Json::object();
        size.set("width", Json::of(options.width)).set("height", Json::of(options.height));
        root.set("size_override", std::move(size));
    } else {
        root.set("size_override", Json::null());
    }
    Json total = Json::object();
    total.set("canaries", Json::of(static_cast<std::uint64_t>(totals.canaries)))
        .set("frames", Json::of(static_cast<std::uint64_t>(totals.frames)))
        .set("frames_ok", Json::of(static_cast<std::uint64_t>(totals.frames_ok)))
        .set("frames_error", Json::of(static_cast<std::uint64_t>(totals.frames_error)))
        .set("ticks_stepped", Json::of(totals.ticks_stepped))
        .set("stats", stats_json(totals.stats));
    root.set("totals", std::move(total));

    Json list = Json::array();
    for (const CanaryResult& result : results) {
        Json canary = Json::object();
        canary.set("id", Json::str(result.manifest->id))
            .set("file", Json::str(result.manifest->file))
            .set("clip", Json::str(result.manifest->clip))
            .set("status", Json::str(result.error.empty() ? "ok" : "error"));
        if (!result.error.empty()) canary.set("error", Json::str(result.error));
        Json frames = Json::array();
        for (const FrameResult& frame : result.frames) {
            Json entry = Json::object();
            entry.set("tick", Json::of(frame.tick)).set("status", Json::str(frame.ok ? "ok" : "error"));
            if (!frame.ok) entry.set("error", Json::str(frame.error));
            entry.set("width", Json::of(frame.width))
                .set("height", Json::of(frame.height))
                .set("commands", Json::of(frame.commands))
                .set("ir_fnv1a64", Json::str(afp_apps::hex64(frame.ir_hash)));
            if (frame.ok) {
                entry.set("pixel_fnv1a64", Json::str(afp_apps::hex64(frame.pixel_hash)))
                    .set("nonzero_pixels", Json::of(frame.nonzero_pixels))
                    .set("pixels", Json::of(static_cast<std::uint64_t>(frame.width) * frame.height));
            }
            entry.set("stats", stats_json(frame.stats));
            frames.push(std::move(entry));
        }
        canary.set("frames", std::move(frames));
        list.push(std::move(canary));
    }
    root.set("canaries", std::move(list));
    return root;
}

struct CompareCounts {
    std::size_t baseline_frames = 0, compared = 0;

    std::size_t pixel_drift = 0, ir_drift = 0, dropped_worse = 0, aborted = 0, render_error = 0;
    std::size_t missing_baseline = 0, error_changed = 0;

    std::size_t dropped_better = 0, recovered = 0, stale_baseline = 0, stats_changed = 0;
    [[nodiscard]] std::size_t regressions() const noexcept {
        return pixel_drift + ir_drift + dropped_worse + aborted + render_error + missing_baseline + error_changed;
    }
};

struct CompareReport {
    CompareCounts counts;
    std::vector<std::string> lines;
};

[[nodiscard]] inline std::string frame_key(std::string_view file, std::string_view clip, std::uint64_t tick) {
    return std::string(file) + '\n' + std::string(clip) + '\n' + std::to_string(tick);
}

[[nodiscard]] inline bool load_baseline(const std::string& path, std::map<std::string, Json>& frames,
                                        std::string& error) {
    std::string bytes;
    if (!read_file(path, bytes, error)) return false;
    const auto parsed = afp_apps::json::parse(bytes);
    if (!parsed.ok) {
        error = path + ": invalid JSON at byte " + std::to_string(parsed.offset) + ": " + parsed.error;
        return false;
    }
    const Json* format = parsed.value.find("format");
    const Json* list = parsed.value.find("canaries");
    if (!format || format->as_string() != kBaselineFormat || !list || !list->is(Json::Type::Array)) {
        error = path + ": not a " + std::string(kBaselineFormat);
        return false;
    }
    for (const Json& canary : list->as_array()) {
        const Json* file = canary.find("file");
        const Json* clip = canary.find("clip");
        const Json* frame_list = canary.find("frames");
        if (!file || !clip || !frame_list) continue;
        for (const Json& frame : frame_list->as_array()) {
            const Json* tick = frame.find("tick");
            frames[frame_key(file->as_string(), clip->as_string(),
                             static_cast<std::uint64_t>(tick ? tick->as_int() : 0))] = frame;
        }
    }
    return true;
}

inline CompareReport compare_baseline(const std::vector<CanaryResult>& results, const std::map<std::string, Json>& baseline) {
    CompareReport report;
    report.counts.baseline_frames = baseline.size();
    std::set<std::string> visited;
    for (const CanaryResult& result : results) {
        const std::string where = result.manifest->id + " " + result.manifest->file + " :: " + result.manifest->clip + " @";
        for (const FrameResult& frame : result.frames) {
            const std::string key = frame_key(result.manifest->file, result.manifest->clip, frame.tick);
            visited.insert(key);
            const auto it = baseline.find(key);
            if (it == baseline.end()) {
                ++report.counts.missing_baseline;
                report.lines.push_back(where + std::to_string(frame.tick) + ": missing_baseline (not covered by the baseline)");
                continue;
            }
            const Json& base = it->second;
            const Json* base_status = base.find("status");
            const Json* base_error = base.find("error");
            const bool base_ok = base_status && base_status->as_string() == "ok";
            const auto note = [&](std::string detail) { report.lines.push_back(where + std::to_string(frame.tick) + ": " + detail); };
            if (!frame.ok) {
                if (base_ok) {
                    ++report.counts.render_error;
                    note("render_error: " + frame.error);
                } else if (!base_error || base_error->as_string() != frame.error) {
                    ++report.counts.error_changed;
                    note("error_changed: " + (base_error ? base_error->as_string() : std::string("<none>")) + " -> " + frame.error);
                }
                continue;
            }
            if (!base_ok) {
                ++report.counts.recovered;
                continue;
            }
            ++report.counts.compared;
            bool regressed = false, improved = false, other_changed = false;
            bool dropped_regressed = false, aborted_regressed = false;
            std::string details;
            const Json* base_pixel = base.find("pixel_fnv1a64");
            if (!base_pixel || base_pixel->as_string() != afp_apps::hex64(frame.pixel_hash)) {
                ++report.counts.pixel_drift;
                regressed = true;
                std::string before = base_pixel ? base_pixel->as_string() : std::string("<none>");
                if (const Json* nonzero = base.find("nonzero_pixels")) before += " " + std::to_string(nonzero->as_int()) + "px";
                details += " pixel " + before + " -> " + afp_apps::hex64(frame.pixel_hash) + " " +
                           std::to_string(frame.nonzero_pixels) + "px;";
            }
            const Json* base_ir = base.find("ir_fnv1a64");
            if (!base_ir || base_ir->as_string() != afp_apps::hex64(frame.ir_hash)) {
                ++report.counts.ir_drift;
                regressed = true;
                details += " ir " + (base_ir ? base_ir->as_string() : std::string("<none>")) + " -> " +
                           afp_apps::hex64(frame.ir_hash) + ";";
            }
            if (const Json* base_stats = base.find("stats")) {
                for (const StatField& field : kStatFields) {
                    const Json* before_json = base_stats->find(field.name);
                    const std::int64_t before = before_json ? before_json->as_int() : 0;
                    const auto now = static_cast<std::int64_t>(frame.stats.*field.member);
                    if (before == now) continue;
                    const std::string delta = " " + std::string(field.name) + " " + std::to_string(before) + "->" + std::to_string(now) + ";";
                    if (field.dropped) {
                        if (now > before) {
                            regressed = true;
                            dropped_regressed = true;
                            details += delta;
                        } else {
                            improved = true;
                        }
                    } else if (std::string_view(field.name) == "aborted") {
                        if (now > before) {
                            regressed = true;
                            aborted_regressed = true;
                            details += delta;
                        }
                    } else {
                        other_changed = true;
                    }
                }
            }
            if (other_changed) ++report.counts.stats_changed;
            if (regressed) {
                if (dropped_regressed) ++report.counts.dropped_worse;
                if (aborted_regressed) ++report.counts.aborted;
                note("REGRESSION:" + details);
            } else if (improved) {
                ++report.counts.dropped_better;
            }
        }
    }
    for (const auto& entry : baseline) {
        if (visited.count(entry.first) == 0u) ++report.counts.stale_baseline;
    }
    return report;
}

inline void print_stats_summary(std::ostream& os, const RenderStats& stats) {
    os << "  draw_calls=" << stats.draw_calls << " mask_draw_calls=" << stats.mask_draw_calls
       << " triangles=" << stats.triangles << " aborted=" << stats.aborted << "\n";
    os << "  dropped_*: total=" << stats.dropped_total();
    for (const StatField& field : kStatFields) {
        if (field.dropped) os << ' ' << (field.name + std::string_view("dropped_").size()) << '=' << stats.*field.member;
    }
    os << "\n";
}

inline int run_batch(const BatchOptions& options) {
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();

    std::vector<ManifestCanary> canaries;
    std::string manifest_bytes, error;
    if (!load_manifest(options.manifest_path, canaries, manifest_bytes, error)) {
        std::cerr << "afp_viewer: " << error << '\n';
        return kExitUsage;
    }
    std::map<std::string, Json> baseline;
    if (!options.compare_path.empty() && !load_baseline(options.compare_path, baseline, error)) {
        std::cerr << "afp_viewer: " << error << '\n';
        return kExitUsage;
    }
    if (!options.only.empty()) {
        const auto wanted = split_ids(options.only);
        std::vector<ManifestCanary> selected;
        for (auto& canary : canaries) {
            if (wanted.count(canary.id) != 0u) selected.push_back(std::move(canary));
        }
        canaries = std::move(selected);
    }
    if (canaries.empty()) {
        std::cerr << "afp_viewer: the manifest selects no canary\n";
        return kExitUsage;
    }

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "afp_viewer: " << SDL_GetError() << '\n';
        return kExitUsage;
    }
    struct QuitSdl {
        ~QuitSdl() { SDL_Quit(); }
    } quit;
    const auto created = SdlGpuRenderer::create();
    if (!created.ok()) {
        std::cerr << "afp_viewer: " << created.error.message << '\n';
        return kExitUsage;
    }
    auto& renderer = **created.value;
    const char* gpu_driver = SDL_GetGPUDeviceDriver(renderer.device());

    Totals totals;
    const auto results = run_canaries(renderer, canaries, options, totals);
    const std::string baseline_text = afp_apps::json::serialize(
        build_baseline(results, totals, options, manifest_bytes, gpu_driver));
    const double elapsed = std::chrono::duration<double>(clock::now() - t0).count();

    std::cout << "afp_viewer batch (" << afp::kVersionString << ") driver=" << (gpu_driver ? gpu_driver : "?")
              << " manifest=" << options.manifest_path << "\n";
    std::cout << "  canaries=" << totals.canaries << "/" << canaries.size() << " frames=" << totals.frames
              << " ok=" << totals.frames_ok << " error=" << totals.frames_error
              << " ticks=" << totals.ticks_stepped << " elapsed=" << elapsed << "s\n";
    print_stats_summary(std::cout, totals.stats);

    if (!options.out_path.empty()) {
        if (!write_text_file(options.out_path, baseline_text, error)) {
            std::cerr << "afp_viewer: " << error << '\n';
            return kExitUsage;
        }
        std::cout << "  result written: " << options.out_path << "\n";
    }
    if (!options.compare_path.empty()) {
        const CompareReport report = compare_baseline(results, baseline);
        const CompareCounts& c = report.counts;
        std::cout << "  compare " << options.compare_path << ": baseline_frames=" << c.baseline_frames
                  << " compared=" << c.compared << " | REGRESSION pixel_drift=" << c.pixel_drift
                  << " ir_drift=" << c.ir_drift << " dropped_worse=" << c.dropped_worse << " aborted=" << c.aborted
                  << " render_error=" << c.render_error << " missing_baseline=" << c.missing_baseline
                  << " error_changed=" << c.error_changed << " | improved dropped_better=" << c.dropped_better
                  << " recovered=" << c.recovered << " | stale_baseline=" << c.stale_baseline
                  << " stats_changed=" << c.stats_changed << "\n";
        constexpr std::size_t kMaxLines = 60;
        for (std::size_t i = 0; i < report.lines.size() && i < kMaxLines; ++i) std::cout << "    " << report.lines[i] << "\n";
        if (report.lines.size() > kMaxLines) std::cout << "    ... " << (report.lines.size() - kMaxLines) << " more\n";
        if (c.regressions() != 0u) {
            std::cout << "  FAIL: " << c.regressions() << " regression(s) against the baseline\n";
            return kExitRegression;
        }
        std::cout << "  PASS: no drift against the baseline\n";
    }
    if (totals.frames_error != 0u) {
        std::size_t shown = 0;
        for (const CanaryResult& result : results) {
            for (const FrameResult& frame : result.frames) {
                if (frame.ok || shown >= 20u) continue;
                ++shown;
                std::cout << "    error " << result.manifest->id << " " << result.manifest->file << " :: "
                          << result.manifest->clip << " @" << frame.tick << ": " << frame.error << "\n";
            }
        }
        return kExitRenderError;
    }
    return 0;
}

}
