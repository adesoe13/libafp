#include "json.hpp"
#include "synthetic_ap2.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace {

namespace fs = std::filesystem;
using Json = afp_apps::json::Value;

int g_failures = 0;

void expect_true(bool condition, const char* expression, int line) {
    if (!condition) {
        std::cerr << "[FAIL] line " << line << ": " << expression << "\n";
        ++g_failures;
    }
}
#define EXPECT_TRUE(expr) expect_true(static_cast<bool>(expr), #expr, __LINE__)

struct TempDir {
    fs::path path;
    TempDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("afp_batch_test_" + std::to_string(stamp));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

[[nodiscard]] std::string quote(const fs::path& p) { return "\"" + p.string() + "\""; }

[[nodiscard]] std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void write_text(const fs::path& p, std::string_view text) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

struct CliResult {
    int exit_code = -1;
    std::string output;
};

[[nodiscard]] CliResult run_cli(const std::string& exe, const std::string& args, const fs::path& out_file) {
    const std::string command = "\"" + exe + "\" " + args + " > \"" + out_file.string() + "\" 2>&1";
#ifdef _WIN32

    const int exit_code = std::system(("\"" + command + "\"").c_str());
#else
    const int rc = std::system(command.c_str());
    const int exit_code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
#endif
    return {exit_code, read_text(out_file)};
}

[[nodiscard]] bool contains(const std::string& haystack, std::string_view needle) {
    return haystack.find(needle) != std::string::npos;
}

[[nodiscard]] long long child_int(const Json& node, std::string_view key) {
    const Json* child = node.find(key);
    return child ? child->as_int() : -1;
}

[[nodiscard]] Json load_json(const fs::path& p, int line) {
    const auto parsed = afp_apps::json::parse(read_text(p));
    if (!parsed.ok) {
        std::cerr << "[FAIL] line " << line << ": " << p.string() << ": " << parsed.error << "\n";
        ++g_failures;
        return Json::null();
    }
    return std::move(parsed.value);
}
#define LOAD_JSON(path) load_json(path, __LINE__)

void save_json(const fs::path& p, const Json& value) { write_text(p, afp_apps::json::serialize(value)); }

[[nodiscard]] std::string exe_path(const char* macro_value) { return macro_value; }

[[nodiscard]] bool is_hex64(const std::string& text) {
    return text.size() == 18u && text[0] == '0' && text[1] == 'x' &&
           std::all_of(text.begin() + 2, text.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
}

[[nodiscard]] Json& first_frame(Json& baseline) {
    return baseline.find("canaries")->items[0].find("frames")->items[0];
}

[[nodiscard]] Json* find_package(Json& baseline, std::string_view suffix) {
    Json* canaries = baseline.find("canaries");
    if (!canaries) return nullptr;
    for (Json& canary : canaries->items) {
        const std::string& file = canary.find("file")->as_string();
        if (file.size() >= suffix.size() && std::string_view(file).ends_with(suffix)) return &canary;
    }
    return nullptr;
}

void set_int(Json& node, std::string_view key, std::int64_t value) {
    if (Json* existing = node.find(key)) *existing = Json::of(value);
    else node.set(std::string(key), Json::of(value));
}

bool unusable(const Json& baseline, const char* what) {
    if (baseline.find("canaries") && baseline.find("totals")) return false;
    std::cerr << "[FAIL] " << what << " is not a usable baseline; see the viewer output above\n";
    ++g_failures;
    return true;
}

}

int main() {
    TempDir tmp;
    const fs::path corpus = tmp.path / "canaries";
    synthetic::write_canary_corpus(corpus);
    const fs::path manifest = tmp.path / "canary_manifest.json";
    const fs::path baseline = tmp.path / "canary_baseline.json";
    const fs::path second = tmp.path / "canary_baseline_2.json";
    const fs::path edited = tmp.path / "canary_edited.json";
    const fs::path out = tmp.path / "cli_out.txt";
    const fs::path dumps = tmp.path / "frames";
    const std::string inspect = exe_path(LIBAFP_INSPECT_EXE);
    const std::string viewer = exe_path(LIBAFP_VIEWER_EXE);
    const std::string batch = "--batch " + quote(manifest);

    const auto fingerprint = run_cli(inspect, "--fingerprint " + quote(corpus) + " --json " + quote(manifest), out);
    EXPECT_TRUE(fingerprint.exit_code == 0);
    const Json canary_manifest = LOAD_JSON(manifest);
    long long expected_frames = 0;
    if (const Json* canaries = canary_manifest.find("canaries")) {
        for (const Json& canary : canaries->as_array()) expected_frames += static_cast<long long>(canary.find("frames")->as_array().size());
    }
    EXPECT_TRUE(expected_frames > 20);

    const auto record = run_cli(viewer, batch + " --out " + quote(baseline) + " --dump-dir " + quote(dumps), out);
    EXPECT_TRUE(record.exit_code == 0);
    EXPECT_TRUE(contains(record.output, "driver="));
    EXPECT_TRUE(contains(record.output, "result written"));
    Json recorded = LOAD_JSON(baseline);
    if (unusable(recorded, "the recorded baseline")) {
        std::cerr << record.output;
        return 1;
    }
    const Json* format = recorded.find("format");
    EXPECT_TRUE(format && format->as_string() == "libafp-canary-baseline");
    EXPECT_TRUE(recorded.find("hash_algorithm") && recorded.find("hash_algorithm")->find("pixels")->as_string() == "fnv1a64");
    EXPECT_TRUE(child_int(recorded, "schema_version") == 1);
    const Json* totals = recorded.find("totals");
    const Json* recorded_canaries = recorded.find("canaries");
    std::uint64_t package_blend_drops = 0, package_filter_drops = 0, stray_drops = 0;
    EXPECT_TRUE(totals != nullptr);
    EXPECT_TRUE(recorded_canaries != nullptr);
    if (totals && recorded_canaries) {
        EXPECT_TRUE(child_int(*totals, "frames") == expected_frames);
        EXPECT_TRUE(child_int(*totals, "frames_ok") == expected_frames);
        EXPECT_TRUE(child_int(*totals, "frames_error") == 0);
        std::size_t bitmaps = 0;
        for (const auto& entry : fs::directory_iterator(dumps)) bitmaps += entry.path().extension() == ".bmp" ? 1u : 0u;
        EXPECT_TRUE(bitmaps == static_cast<std::size_t>(expected_frames));

        for (const Json& canary : recorded_canaries->as_array()) {
            EXPECT_TRUE(canary.find("status")->as_string() == "ok");
            const std::string& file = canary.find("file")->as_string();
            const bool loose = std::string_view(file).ends_with(".ap2");
            const bool ifs = std::string_view(file).ends_with(".ifs");
            const bool txp2 = std::string_view(file).ends_with(".txp2");
            EXPECT_TRUE(loose || ifs || txp2);
            for (const Json& frame : canary.find("frames")->as_array()) {
                EXPECT_TRUE(frame.find("status")->as_string() == "ok");
                EXPECT_TRUE(is_hex64(frame.find("pixel_fnv1a64")->as_string()));
                EXPECT_TRUE(is_hex64(frame.find("ir_fnv1a64")->as_string()));
                EXPECT_TRUE(child_int(frame, "nonzero_pixels") >= 0);
                EXPECT_TRUE(child_int(frame, "nonzero_pixels") <= child_int(frame, "pixels"));
                EXPECT_TRUE(child_int(frame, "pixels") > 0);
                const Json* stats = frame.find("stats");
                EXPECT_TRUE(stats != nullptr);
                if (!stats) continue;
                const auto stat = [&](const char* field) { return static_cast<std::uint64_t>(child_int(*stats, field)); };
                std::uint64_t drops = 0;
                for (const char* field : {"dropped_missing_texture", "dropped_unsupported_blend", "dropped_unsupported_filter",
                                          "dropped_invalid_lut", "dropped_bad_indices", "dropped_empty_mask",
                                          "dropped_invalid_quad", "dropped_empty_scissor", "dropped_no_triangles",
                                          "dropped_unsupported_primitive"}) {
                    drops += stat(field);
                }
                for (const char* field : {"commands", "draw_shapes", "vector_masks", "mask_scopes", "blend_layers",
                                          "filters", "rect_clips", "draw_calls", "mask_draw_calls", "triangles", "aborted"}) {
                    EXPECT_TRUE(stats->find(field) != nullptr);
                }
                EXPECT_TRUE(stat("aborted") == 0u);
                EXPECT_TRUE(child_int(*stats, "commands") == child_int(frame, "commands"));
                if (loose) {

                    EXPECT_TRUE(stat("dropped_invalid_quad") == stat("draw_shapes"));
                    stray_drops += drops - stat("dropped_invalid_quad") - stat("dropped_unsupported_filter");
                } else if (ifs) {
                    package_blend_drops += stat("dropped_unsupported_blend");
                    stray_drops += drops - stat("dropped_unsupported_blend");
                } else {
                    package_filter_drops += stat("dropped_unsupported_filter");
                    stray_drops += drops - stat("dropped_unsupported_filter");
                }
            }
        }
        const Json* ifs_canary = find_package(recorded, ".ifs");
        const Json* txp2_canary = find_package(recorded, ".txp2");
        EXPECT_TRUE(ifs_canary && txp2_canary);
        if (ifs_canary && txp2_canary) {

            EXPECT_TRUE(package_blend_drops == static_cast<std::uint64_t>(ifs_canary->find("frames")->as_array().size()));
            EXPECT_TRUE(package_filter_drops == static_cast<std::uint64_t>(txp2_canary->find("frames")->as_array().size()));
        }
        EXPECT_TRUE(stray_drops == 0u);
    }

    const auto again = run_cli(viewer, batch + " --out " + quote(second), out);
    EXPECT_TRUE(again.exit_code == 0);
    EXPECT_TRUE(read_text(second) == read_text(baseline));
    const auto self_compare = run_cli(viewer, batch + " --compare " + quote(baseline), out);
    EXPECT_TRUE(self_compare.exit_code == 0);
    EXPECT_TRUE(contains(self_compare.output, "PASS: no drift against the baseline"));
    EXPECT_TRUE(contains(self_compare.output, "pixel_drift=0 ir_drift=0 dropped_worse=0 aborted=0 render_error=0 missing_baseline=0"));

    if (recorded_canaries && recorded_canaries->as_array().size() >= 2u) {
        const auto& list = recorded_canaries->as_array();
        const std::string ids = list[0].find("id")->as_string() + "," + list[1].find("id")->as_string();
        const auto subset = run_cli(viewer, batch + " --only " + ids + " --compare " + quote(baseline), out);
        EXPECT_TRUE(subset.exit_code == 0);
        EXPECT_TRUE(contains(subset.output, "canaries=2/2"));
        EXPECT_TRUE(contains(subset.output, "stale_baseline="));
    }

    const auto tampered_run = [&](const char* what, const std::function<void(Json&)>& mutate, const char* expected_detail) {
        Json edited_baseline = LOAD_JSON(baseline);
        mutate(edited_baseline);
        save_json(edited, edited_baseline);
        const CliResult result = run_cli(viewer, batch + " --compare " + quote(edited), out);
        EXPECT_TRUE(result.exit_code == 1);
        if (!contains(result.output, expected_detail) || !contains(result.output, "FAIL:")) {
            std::cerr << "[FAIL] " << what << ": expected \"" << expected_detail << "\" and a FAIL line, got:\n"
                      << result.output;
            ++g_failures;
        }
    };
    tampered_run("pixel hash", [](Json& b) { first_frame(b).find("pixel_fnv1a64")->text = "0x0123456789abcdef"; }, "pixel_drift=1");
    tampered_run("ir hash", [](Json& b) { first_frame(b).find("ir_fnv1a64")->text = "0xfedcba9876543210"; }, "ir_drift=1");
    tampered_run("dropped counter lowered in the baseline", [](Json& b) {
        Json* canary = find_package(b, ".ifs");
        if (canary) set_int(*canary->find("frames")->items[0].find("stats"), "dropped_unsupported_blend", 0);
    }, "dropped_unsupported_blend 0->1");
    tampered_run("frame removed from the baseline", [](Json& b) { b.find("canaries")->items[0].find("frames")->items.pop_back(); },
                 "missing_baseline=1");

    {
        Json better = LOAD_JSON(baseline);
        if (Json* canary = find_package(better, ".ifs")) {
            set_int(*canary->find("frames")->items[0].find("stats"), "dropped_unsupported_blend", 5);
        }
        save_json(edited, better);
        const CliResult improved = run_cli(viewer, batch + " --compare " + quote(edited), out);
        EXPECT_TRUE(improved.exit_code == 0);
        EXPECT_TRUE(contains(improved.output, "dropped_better=1"));
        EXPECT_TRUE(contains(improved.output, "PASS: no drift"));
    }
    {
        Json old_failure = LOAD_JSON(baseline);
        Json& frame = first_frame(old_failure);
        frame.set("error", Json::str("synthetic old failure"));
        frame.find("status")->text = "error";
        save_json(edited, old_failure);
        const CliResult run = run_cli(viewer, batch + " --compare " + quote(edited), out);
        EXPECT_TRUE(run.exit_code == 0);
        EXPECT_TRUE(contains(run.output, "recovered=1"));
    }

    EXPECT_TRUE(run_cli(viewer, "--batch " + quote(tmp.path / "missing.json"), out).exit_code == 2);
    write_text(tmp.path / "not_json.json", "this is not json");
    EXPECT_TRUE(run_cli(viewer, "--batch " + quote(tmp.path / "not_json.json"), out).exit_code == 2);
    write_text(tmp.path / "not_manifest.json", "{\"format\": \"something-else\", \"canaries\": []}");
    EXPECT_TRUE(run_cli(viewer, "--batch " + quote(tmp.path / "not_manifest.json"), out).exit_code == 2);
    EXPECT_TRUE(run_cli(viewer, batch + " --compare " + quote(manifest), out).exit_code == 2);
    EXPECT_TRUE(run_cli(viewer, batch + " --bogus", out).exit_code == 2);
    EXPECT_TRUE(run_cli(viewer, "--batch", out).exit_code == 2);
    EXPECT_TRUE(run_cli(viewer, batch + " --only no-such-canary", out).exit_code == 2);
    EXPECT_TRUE(run_cli(viewer, batch + " --width 0", out).exit_code == 2);

    {
        const CliResult sized = run_cli(viewer, batch + " --width 64 --height 32 --out " + quote(edited), out);
        EXPECT_TRUE(sized.exit_code == 0);
        const Json sized_baseline = LOAD_JSON(edited);
        if (const Json* canaries = sized_baseline.find("canaries")) {
            for (const Json& canary : canaries->as_array()) {
                for (const Json& frame : canary.find("frames")->as_array()) {
                    EXPECT_TRUE(child_int(frame, "pixels") == 64 * 32);
                }
            }
        }
    }

    {
        std::string first_file;
        if (const Json* canaries = canary_manifest.find("canaries"); canaries && !canaries->as_array().empty()) {
            first_file = canaries->as_array()[0].find("file")->as_string();
        }
        EXPECT_TRUE(!first_file.empty());
        synthetic::write_bytes(fs::path(first_file), {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}});
        const std::size_t broken_frames = first_file.empty() ? 0u : canary_manifest.find("canaries")->as_array()[0].find("frames")->as_array().size();
        const fs::path error_baseline_path = tmp.path / "error_baseline.json";
        const CliResult errors = run_cli(viewer, batch + " --out " + quote(error_baseline_path), out);
        EXPECT_TRUE(errors.exit_code == 3);
        const Json error_baseline = LOAD_JSON(error_baseline_path);
        if (unusable(error_baseline, "the error baseline")) return 1;
        EXPECT_TRUE(child_int(*error_baseline.find("totals"), "frames") == expected_frames);
        EXPECT_TRUE(child_int(*error_baseline.find("totals"), "frames_error") == static_cast<long long>(broken_frames));
        EXPECT_TRUE(contains(error_baseline.find("canaries")->items[0].find("error")->as_string(), "package load failed"));
        const CliResult against_good = run_cli(viewer, batch + " --compare " + quote(baseline), out);
        EXPECT_TRUE(against_good.exit_code == 1);
        EXPECT_TRUE(contains(against_good.output, "missing_baseline=0"));
        EXPECT_TRUE(!contains(against_good.output, "render_error=0"));
        const CliResult stable = run_cli(viewer, batch + " --compare " + quote(error_baseline_path), out);
        EXPECT_TRUE(stable.exit_code == 3);
        EXPECT_TRUE(contains(stable.output, "PASS: no drift against the baseline"));
        Json changed = error_baseline;
        first_frame(changed).find("error")->text = "a different old failure";
        save_json(edited, changed);
        const CliResult changed_run = run_cli(viewer, batch + " --compare " + quote(edited), out);
        EXPECT_TRUE(changed_run.exit_code == 1);
        EXPECT_TRUE(!contains(changed_run.output, "error_changed=0"));
    }

    {
        Json moved = canary_manifest;
        moved.find("canaries")->items[0].find("file")->text = (tmp.path / "nowhere.ifs").string();
        const fs::path moved_manifest = tmp.path / "moved_manifest.json";
        save_json(moved_manifest, moved);
        const CliResult moved_run = run_cli(viewer, "--batch " + quote(moved_manifest) + " --compare " + quote(baseline), out);
        EXPECT_TRUE(moved_run.exit_code == 1);
        EXPECT_TRUE(!contains(moved_run.output, "missing_baseline=0"));
    }

    if (g_failures > 0) {
        std::cerr << "FAILED: " << g_failures << " assertion(s) failed.\n";
        return 1;
    }
    std::cout << "OK: all afp_viewer batch CLI tests passed.\n";
    return 0;
}
