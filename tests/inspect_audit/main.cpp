#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

#include "json.hpp"
#include "libafp/libafp.hpp"
#include "synthetic_ap2.hpp"

namespace {

namespace fs = std::filesystem;

int g_failures = 0;

void expect_true(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(expr) expect_true(static_cast<bool>(expr), #expr, __LINE__)

using namespace synthetic;

[[nodiscard]] std::vector<std::byte> build_clean_movie() {
    TestStrings ts;
    TestBlock root;
    root.tag(0x84u, shape_def(5));
    PlaceOpts po;
    po.char_id = 5;
    po.object_id = 0x11;
    po.name_ref = ts.add("hero");
    root.tag(0x7Fu, build_place(1, po));
    root.end_frame();
    root.end_frame();
    root.tag(0x80u, remove_tag(0x11, 1));
    root.end_frame();
    return assemble_movie(ts, "clean", 60.0f, root.finish());
}

[[nodiscard]] std::vector<std::byte> build_remove_mismatch_movie() {
    TestStrings ts;
    TestBlock root;
    root.tag(0x84u, shape_def(5));
    PlaceOpts po;
    po.char_id = 5;
    po.object_id = 0x11;
    root.tag(0x7Fu, build_place(1, po));
    root.end_frame();
    for (int i = 0; i < 7; ++i) {
        root.tag(0x80u, remove_tag(0x99, 1));
        root.end_frame();
    }
    return assemble_movie(ts, "mismatch", 60.0f, root.finish());
}

[[nodiscard]] std::vector<std::byte> build_empty_mask_movie() {
    TestStrings ts;
    TestBlock empty_sprite;
    empty_sprite.end_frame();
    TestBlock root;
    root.tag(0x84u, shape_def(5));
    root.tag(0x79u, sprite_def(20, empty_sprite.finish()));
    PlaceOpts masker;
    masker.char_id = 20;
    masker.object_id = 0x21;
    masker.clip_depth = std::uint16_t{5};
    root.tag(0x7Fu, build_place(1, masker));
    PlaceOpts masked;
    masked.char_id = 5;
    masked.object_id = 0x22;
    root.tag(0x7Fu, build_place(6, masked));
    root.end_frame();
    root.end_frame();
    return assemble_movie(ts, "emptymask", 60.0f, root.finish());
}

[[nodiscard]] std::vector<std::byte> build_script_types_movie() {
    TestStrings ts;
    TestBlock root;
    root.end_frame();
    Bc action(&ts);
    action.push_i32(0);
    action.push_str("ghost_fn");
    action.op(0x1Eu);
    action.push_i32(1);
    action.push_str("aep_set_frame_control");
    action.op(0x1Eu);
    action.end();
    root.tag(0x7Au, action.finish());
    root.end_frame();
    root.end_frame();
    return assemble_movie(ts, "types", 60.0f, root.finish());
}

[[nodiscard]] std::vector<std::byte> build_guard_loop_movie() {
    TestStrings ts;
    TestBlock root;
    root.end_frame();
    Bc loop(&ts);
    loop.goto_frame2(0x03u, 1u);
    loop.end();
    root.tag(0x7Au, loop.finish());
    root.end_frame();
    return assemble_movie(ts, "guard", 60.0f, root.finish());
}

[[nodiscard]] std::vector<std::byte> build_degenerate_mask_movie() {
    TestStrings ts;
    TestBlock root;
    root.tag(0x84u, shape_def(5));
    PlaceOpts po;
    po.char_id = 5;
    po.object_id = 0x31;
    std::vector<std::byte> mask;
    push_u32_le(mask, 0xFFu);
    for (int s = 0; s < 8; ++s) {
        push_u16_le(mask, 0u);
        push_i16_le(mask, 3);
        push_i16_le(mask, 0); push_i16_le(mask, 0);
        push_i16_le(mask, 20); push_i16_le(mask, 0);
        push_i16_le(mask, 40); push_i16_le(mask, 0);
    }
    po.vector_mask_payload = mask;
    root.tag(0x7Fu, build_place(1, po));
    root.end_frame();
    root.end_frame();
    return assemble_movie(ts, "degenerate", 60.0f, root.finish());
}

struct TempDir {
    fs::path path;
    TempDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("afp_audit_test_" + std::to_string(stamp));
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

void write_bytes(const fs::path& p, const std::vector<std::byte>& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

[[nodiscard]] std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

struct CliResult {
    int exit_code = -1;
    std::string output;
};

[[nodiscard]] CliResult run_cli(const std::string& args, const fs::path& out_file) {
    const std::string exe =
#ifdef LIBAFP_INSPECT_EXE
        LIBAFP_INSPECT_EXE;
#else
        "afp_inspect";
#endif
    const std::string cmd = "\"" + exe + "\" " + args + " > \"" + out_file.string() + "\" 2>&1";
#ifdef _WIN32

    const std::string wrapped = "\"" + cmd + "\"";
    const int rc = std::system(wrapped.c_str());
#else
    const int rc = std::system(cmd.c_str());
#endif
    CliResult result;
#ifdef _WIN32
    result.exit_code = rc;
#else
    result.exit_code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
#endif
    result.output = read_text(out_file);
    return result;
}

[[nodiscard]] bool contains(const std::string& haystack, std::string_view needle) {
    return haystack.find(needle) != std::string::npos;
}

[[nodiscard]] long long json_number(const std::string& json, std::string_view key) {
    const std::string marker = "\"" + std::string(key) + "\":";
    const auto pos = json.find(marker);
    if (pos == std::string::npos) return -1;
    auto i = pos + marker.size();
    while (i < json.size() && (json[i] == ' ' || json[i] == '\t')) ++i;
    bool neg = false;
    if (i < json.size() && json[i] == '-') { neg = true; ++i; }
    long long value = 0;
    bool any = false;
    while (i < json.size() && json[i] >= '0' && json[i] <= '9') {
        value = value * 10 + (json[i] - '0');
        ++i;
        any = true;
    }
    if (!any) return -1;
    return neg ? -value : value;
}

[[nodiscard]] std::string quote(const fs::path& p) { return "\"" + p.string() + "\""; }

void test_clean_and_legacy_compat(const TempDir& tmp) {
    const fs::path dir = tmp.path / "clean";
    fs::create_directories(dir);
    write_bytes(dir / "clean.ap2", build_clean_movie());
    const fs::path report = tmp.path / "clean_report.json";
    const fs::path cli_out = tmp.path / "clean_out.txt";

    const auto r = run_cli("--audit " + quote(dir) + " --strict --json " + quote(report), cli_out);
    EXPECT_TRUE(r.exit_code == 0);
    const std::string json = read_text(report);
    EXPECT_TRUE(contains(json, "\"mode\": \"audit\""));
    EXPECT_TRUE(json_number(json, "p0") == 0);
    EXPECT_TRUE(json_number(json, "audited") == 1);
    EXPECT_TRUE(json_number(json, "reset_checks") == 2);
    EXPECT_TRUE(json_number(json, "one_hop_checks") == 1);
    EXPECT_TRUE(json_number(json, "checks") == 1);
    EXPECT_TRUE(json_number(json, "mismatches") == 0);
    EXPECT_TRUE(json_number(json, "script_free") == 1);

    const auto smoke = run_cli("inspect " + quote(dir / "clean.ap2") + " --smoke", cli_out);
    EXPECT_TRUE(smoke.exit_code == 0);
    EXPECT_TRUE(contains(smoke.output, "StageSmoke"));
    const auto legacy_json = run_cli("inspect " + quote(dir / "clean.ap2") + " --json", cli_out);
    EXPECT_TRUE(legacy_json.exit_code == 0);
    EXPECT_TRUE(contains(legacy_json.output, "\"files\""));
    EXPECT_TRUE(contains(legacy_json.output, "\"stage_smoke\""));

    const auto alias = run_cli("inspect " + quote(dir) + " --audit --json " + quote(report), cli_out);
    EXPECT_TRUE(alias.exit_code == 0);
    EXPECT_TRUE(contains(read_text(report), "\"mode\": \"audit\""));

    const auto single = run_cli("--audit " + quote(dir / "clean.ap2") + " --json " + quote(report), cli_out);
    EXPECT_TRUE(single.exit_code == 0);
    EXPECT_TRUE(json_number(read_text(report), "audited") == 1);
}

void test_w4_remove_mismatch(const TempDir& tmp) {
    const fs::path dir = tmp.path / "mismatch";
    fs::create_directories(dir);
    write_bytes(dir / "mismatch.ap2", build_remove_mismatch_movie());
    const fs::path report = tmp.path / "mismatch_report.json";
    const fs::path cli_out = tmp.path / "mismatch_out.txt";

    const auto r = run_cli("--audit " + quote(dir) + " --strict --json " + quote(report), cli_out);
    EXPECT_TRUE(r.exit_code == 0);
    const std::string json = read_text(report);
    EXPECT_TRUE(contains(json, "\"signature\":\"remove_id_mismatch_rate\""));

    EXPECT_TRUE(json_number(json, "id_mismatch") == 30);
    EXPECT_TRUE(json_number(json, "remove_total") == 30);
    EXPECT_TRUE(json_number(json, "flagged_runs") == 2);
    EXPECT_TRUE(json_number(json, "p0") == 0);
}

void test_w5_empty_mask_strict(const TempDir& tmp) {
    const fs::path dir = tmp.path / "emptymask";
    fs::create_directories(dir);
    write_bytes(dir / "emptymask.ap2", build_empty_mask_movie());
    const fs::path report = tmp.path / "emptymask_report.json";
    const fs::path cli_out = tmp.path / "emptymask_out.txt";

    const auto relaxed = run_cli("--audit " + quote(dir) + " --json " + quote(report), cli_out);
    EXPECT_TRUE(relaxed.exit_code == 0);
    const std::string json = read_text(report);
    EXPECT_TRUE(contains(json, "\"signature\":\"empty_mask_scope\""));
    EXPECT_TRUE(json_number(json, "empty_mask_scopes") >= 2);
    EXPECT_TRUE(json_number(json, "p0") >= 2);

    const auto strict = run_cli("--audit " + quote(dir) + " --strict --json " + quote(report), cli_out);
    EXPECT_TRUE(strict.exit_code == 1);
    EXPECT_TRUE(contains(strict.output, "strict:"));
}

void test_w6_vm_grading(const TempDir& tmp) {
    const fs::path dir = tmp.path / "vm";
    fs::create_directories(dir);
    write_bytes(dir / "types.ap2", build_script_types_movie());
    write_bytes(dir / "guard.ap2", build_guard_loop_movie());
    const fs::path report = tmp.path / "vm_report.json";
    const fs::path cli_out = tmp.path / "vm_out.txt";

    const auto r = run_cli("--audit " + quote(dir) + " --strict --json " + quote(report), cli_out);
    EXPECT_TRUE(r.exit_code == 1);
    const std::string json = read_text(report);
    EXPECT_TRUE(contains(json, "TypeError:0x1E:aep_set_frame_control"));
    EXPECT_TRUE(contains(json, "ResolveFailed:0x1E:ghost_fn"));
    EXPECT_TRUE(contains(json, "Guard:0x47"));
    EXPECT_TRUE(json_number(json, "diagnostics_total") >= 6);
}

void test_w5_degenerate_rate(const TempDir& tmp) {
    const fs::path dir = tmp.path / "degenerate";
    fs::create_directories(dir);
    write_bytes(dir / "degenerate.ap2", build_degenerate_mask_movie());
    const fs::path report = tmp.path / "degenerate_report.json";
    const fs::path cli_out = tmp.path / "degenerate_out.txt";

    const auto r = run_cli("--audit " + quote(dir) + " --strict --json " + quote(report), cli_out);
    EXPECT_TRUE(r.exit_code == 0);
    const std::string json = read_text(report);
    EXPECT_TRUE(contains(json, "\"signature\":\"degenerate_contour_rate\""));
    EXPECT_TRUE(json_number(json, "contours_ge3") == 8);
    EXPECT_TRUE(json_number(json, "predicted_degenerate_ge3") == 8);
    EXPECT_TRUE(json_number(json, "empty_mask_contours_runtime") >= 16);
    EXPECT_TRUE(json_number(json, "empty_mask_scopes") == 0);
    EXPECT_TRUE(contains(json, "\"signature\":\"empty_mask_contours\""));
}

void test_texture_decode(const TempDir& tmp) {
    const fs::path dir = tmp.path / "tex";
    fs::create_directories(dir);

    write_bytes(dir / "ok.txp2", build_tdxt(4, 4, 0x01u, 16u));

    write_bytes(dir / "bad.txp2", build_tdxt(8, 8, 0x1Au, 16u));
    const fs::path report = tmp.path / "tex_report.json";
    const fs::path cli_out = tmp.path / "tex_out.txt";

    const auto r = run_cli("--audit " + quote(dir) + " --json " + quote(report), cli_out);
    EXPECT_TRUE(r.exit_code == 0);
    const std::string json = read_text(report);
    EXPECT_TRUE(json_number(json, "decoded_ok") == 1);
    EXPECT_TRUE(json_number(json, "decode_failed") == 1);
    EXPECT_TRUE(contains(json, "\"signature\":\"tdxt_decode_failed\""));
}

void test_max_files_and_jobs(const TempDir& tmp) {
    const fs::path dir = tmp.path / "multi";
    fs::create_directories(dir);
    write_bytes(dir / "a_clean.ap2", build_clean_movie());
    write_bytes(dir / "b_mismatch.ap2", build_remove_mismatch_movie());
    write_bytes(dir / "c_emptymask.ap2", build_empty_mask_movie());
    const fs::path report = tmp.path / "multi_report.json";
    const fs::path cli_out = tmp.path / "multi_out.txt";

    const auto limited = run_cli("--audit " + quote(dir) + " --max-files 1 --json " + quote(report), cli_out);
    EXPECT_TRUE(limited.exit_code == 0);
    EXPECT_TRUE(json_number(read_text(report), "scanned") == 1);

    const auto serial = run_cli("--audit " + quote(dir) + " --jobs 1 --json " + quote(report), cli_out);
    EXPECT_TRUE(serial.exit_code == 0);
    const std::string j1 = read_text(report);
    const auto parallel = run_cli("--audit " + quote(dir) + " --jobs 3 --json " + quote(report), cli_out);
    EXPECT_TRUE(parallel.exit_code == 0);
    const std::string j3 = read_text(report);
    EXPECT_TRUE(json_number(j1, "p0") == json_number(j3, "p0"));
    EXPECT_TRUE(json_number(j1, "p1") == json_number(j3, "p1"));
    EXPECT_TRUE(json_number(j1, "p2") == json_number(j3, "p2"));
    EXPECT_TRUE(json_number(j1, "audited") == 3);
    EXPECT_TRUE(json_number(j3, "audited") == 3);
}

void test_strict_p0_gate_ignores_p1_parse_failures(const TempDir& tmp) {
    const fs::path dir = tmp.path / "junk";
    fs::create_directories(dir);

    write_bytes(dir / "junk.ifs", {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}});
    const fs::path report = tmp.path / "junk_report.json";
    const fs::path cli_out = tmp.path / "junk_out.txt";

    const auto strict = run_cli("--audit " + quote(dir) + " --strict --json " + quote(report), cli_out);
    EXPECT_TRUE(strict.exit_code == 0);
    const std::string json = read_text(report);
    EXPECT_TRUE(json_number(json, "p0") == 0);
    EXPECT_TRUE(json_number(json, "p1") >= 1);
    EXPECT_TRUE(json_number(json, "failed") == 1);

    const auto relaxed = run_cli("--audit " + quote(dir) + " --json " + quote(report), cli_out);
    EXPECT_TRUE(relaxed.exit_code == 1);
}

[[nodiscard]] afp_apps::json::Value parse_json_or_fail(const std::string& text, int line) {
    auto parsed = afp_apps::json::parse(text);
    if (!parsed.ok) {
        std::cerr << "[FAIL] line " << line << ": JSON parse error at " << parsed.offset << ": " << parsed.error << "\n";
        ++g_failures;
        return afp_apps::json::Value::null();
    }
    return std::move(parsed.value);
}
#define PARSE_JSON(text) parse_json_or_fail(text, __LINE__)

using Json = afp_apps::json::Value;

[[nodiscard]] long long json_child_int(const Json& node, std::string_view key) {
    const Json* child = node.find(key);
    return child ? child->as_int() : -1;
}

[[nodiscard]] bool feature_covered(const Json& manifest, std::string_view feature) {
    const Json* features = manifest.find("features");
    if (!features) return false;
    const Json* entry = features->find(feature);
    const Json* owners = entry ? entry->find("canaries") : nullptr;
    return owners && !owners->as_array().empty();
}

[[nodiscard]] const Json* coverage_array(const Json& manifest) { return manifest.find("coverage"); }

[[nodiscard]] std::string canary_signature(const Json& canary) {
    Json copy = Json::object();
    for (const auto& [key, value] : canary.members) {
        if (key != "reinforced_coverage") copy.set(key, value);
    }
    return afp_apps::json::serialize(copy);
}

void expect_manifest_shape(const Json& manifest) {
    const Json* coverage = manifest.find("coverage");
    const Json* canaries = manifest.find("canaries");
    EXPECT_TRUE(coverage != nullptr);
    EXPECT_TRUE(canaries != nullptr);
    if (!coverage || !canaries) return;
    EXPECT_TRUE(json_child_int(manifest, "schema_version") == 1);
    EXPECT_TRUE(json_child_int(*coverage, "features_total") > 60);
    EXPECT_TRUE(json_child_int(*coverage, "features_covered") == json_child_int(*coverage, "features_total"));
    EXPECT_TRUE(json_child_int(*coverage, "coverage_percent_x100") == 10000);
    EXPECT_TRUE(coverage->find("uncovered")->as_array().empty());

    EXPECT_TRUE(json_child_int(*coverage, "min_coverage") == 2);
    EXPECT_TRUE(json_child_int(*coverage, "features_at_min_coverage") < json_child_int(*coverage, "features_total"));
    EXPECT_TRUE(static_cast<long long>(coverage->find("under_covered")->as_array().size()) ==
                json_child_int(*coverage, "features_total") - json_child_int(*coverage, "features_at_min_coverage"));
    EXPECT_TRUE(json_child_int(*coverage, "canaries_for_full_coverage") <= static_cast<long long>(canaries->as_array().size()));
    EXPECT_TRUE(!canaries->as_array().empty());
    EXPECT_TRUE(canaries->as_array().size() <= 48u);
    long long richest = 0;
    for (const Json& canary : canaries->as_array()) richest = std::max(richest, json_child_int(canary, "feature_count"));
    for (std::size_t i = 0; i < canaries->as_array().size(); ++i) {
        const Json& canary = canaries->as_array()[i];

        const Json* reinforced = canary.find("reinforced_coverage");
        EXPECT_TRUE(reinforced && !reinforced->as_array().empty());
        EXPECT_TRUE(canary.find("new_coverage") != nullptr);

        const Json* frames = canary.find("frames");
        EXPECT_TRUE(frames && !frames->as_array().empty() && frames->as_array().size() <= 6u);
        if (!frames || frames->as_array().empty()) continue;
        EXPECT_TRUE(json_child_int(frames->as_array().front(), "tick") == 0);
        long long previous = -1;
        long long last_roles = 0;
        for (const Json& frame : frames->as_array()) {
            const long long tick = json_child_int(frame, "tick");
            EXPECT_TRUE(tick > previous);
            previous = tick;
            EXPECT_TRUE(tick <= json_child_int(canary, "frames_total") + 2);
            last_roles += frame.find("role")->as_string() == "last" ? 1 : 0;
        }
        EXPECT_TRUE(last_roles == 1);

        if (i == 0) EXPECT_TRUE(json_child_int(canary, "feature_count") == richest);
    }

    for (const char* feature :
         {"place:filter:hybrid_88b", "ir:blend:difference", "ir:3d", "ir:vmask:colored", "ir:vmask:plain",
          "ir:mask:stencil", "ir:frame:empty", "ir:filter:lookup_table", "ir:filter:blur", "ir:draw:masked",
          "ir:ge2d:resolved", "ir:texture:resolved", "ir:draw:solid",
          "script:init", "script:events", "op:goto_frame2", "op:store_register", "nest:d1", "nest:d2",
          "pkg:ifs", "pkg:txp2", "pkg:ap2", "ge2d:vertex_color", "ge2d:big_endian", "ge2d:region_label",
          "tex:fmt:argb8888rev", "tex:avslz", "tex:members", "tex:whole_canvas", "place:events",
          "place:camera:focal", "run:vm_diag:resolve_failed"}) {
        EXPECT_TRUE(feature_covered(manifest, feature));
    }
}

void test_fingerprint(const TempDir& tmp) {
    const fs::path dir = tmp.path / "canaries";
    write_canary_corpus(dir);
    const fs::path report = tmp.path / "canary_manifest.json";
    const fs::path other = tmp.path / "canary_other.json";
    const fs::path out = tmp.path / "fp_out.txt";

    const auto run = run_cli("--fingerprint " + quote(dir) + " --jobs 1 --json " + quote(report), out);
    EXPECT_TRUE(run.exit_code == 0);
    EXPECT_TRUE(contains(run.output, "canary manifest written"));
    const std::string text = read_text(report);
    const Json manifest = PARSE_JSON(text);
    EXPECT_TRUE(manifest.find("format") && manifest.find("format")->as_string() == "libafp-canary-manifest");
    const Json* scan = manifest.find("scan");
    EXPECT_TRUE(scan != nullptr);
    if (scan) {

        EXPECT_TRUE(json_child_int(*scan, "files_scanned") == 13);
        EXPECT_TRUE(json_child_int(*scan, "files_failed") == 1);
        EXPECT_TRUE(json_child_int(*scan, "packages_ok") == 12);
        EXPECT_TRUE(json_child_int(*scan, "packages_rejected") == 0);
        EXPECT_TRUE(json_child_int(*scan, "clips_candidates") == 12);
        EXPECT_TRUE(json_child_int(*scan, "clips_parse_failed") == 0);
        EXPECT_TRUE(json_child_int(*scan, "clips_stage_failed") == 0);
        EXPECT_TRUE(json_child_int(*scan, "ticks_sampled") > 12);
    }
    expect_manifest_shape(manifest);

    const Json* canaries = manifest.find("canaries");
    if (canaries) {
        for (const Json& canary : canaries->as_array()) {
            if (canary.find("clip")->as_string() != "long") continue;
            bool in_window = false;
            for (const Json& frame : canary.find("frames")->as_array()) {
                const long long tick = json_child_int(frame, "tick");
                in_window = in_window || (tick >= 100 && tick < 199);
            }
            EXPECT_TRUE(in_window);
            EXPECT_TRUE(canary.find("features")->as_array().size() >= 1u);
            EXPECT_TRUE(json_child_int(canary.find("frames")->as_array().back(), "tick") == 199);
        }
    }

    const auto jobs3 = run_cli("--fingerprint " + quote(dir) + " --jobs 3 --json " + quote(other), out);
    EXPECT_TRUE(jobs3.exit_code == 0);
    EXPECT_TRUE(read_text(other) == text);
    const auto alias = run_cli("fingerprint " + quote(dir) + " --jobs 2 --json " + quote(other), out);
    EXPECT_TRUE(alias.exit_code == 0);
    EXPECT_TRUE(read_text(other) == text);
    const auto nested = run_cli("inspect " + quote(dir) + " --fingerprint --jobs 4 --json " + quote(other), out);
    EXPECT_TRUE(nested.exit_code == 0);
    EXPECT_TRUE(read_text(other) == text);

    const Json* full = manifest.find("canaries");
    const auto two = run_cli("--fingerprint " + quote(dir) + " --max-canaries 2 --json " + quote(other), out);
    EXPECT_TRUE(two.exit_code == 0);
    const Json m2 = PARSE_JSON(read_text(other));
    EXPECT_TRUE(m2.find("canaries")->as_array().size() == 2u);
    EXPECT_TRUE(json_child_int(*m2.find("coverage"), "features_covered") < json_child_int(*m2.find("coverage"), "features_total"));
    EXPECT_TRUE(static_cast<long long>(m2.find("coverage")->find("uncovered")->as_array().size()) ==
                json_child_int(*m2.find("coverage"), "features_total") - json_child_int(*m2.find("coverage"), "features_covered"));
    if (full && full->as_array().size() >= 2u) {
        EXPECT_TRUE(afp_apps::json::serialize(full->as_array()[0]) == afp_apps::json::serialize(m2.find("canaries")->as_array()[0]));
        EXPECT_TRUE(afp_apps::json::serialize(full->as_array()[1]) == afp_apps::json::serialize(m2.find("canaries")->as_array()[1]));
    }
    const auto one = run_cli("--fingerprint " + quote(dir) + " --max-canaries 1 --json " + quote(other), out);
    EXPECT_TRUE(one.exit_code == 0);
    EXPECT_TRUE(PARSE_JSON(read_text(other)).find("canaries")->as_array().size() == 1u);

    const auto single_pass = run_cli("--fingerprint " + quote(dir) + " --min-coverage 1 --json " + quote(other), out);
    EXPECT_TRUE(single_pass.exit_code == 0);
    const Json m1 = PARSE_JSON(read_text(other));
    EXPECT_TRUE(coverage_array(m1)->find("under_covered")->as_array().empty());
    EXPECT_TRUE(static_cast<long long>(m1.find("canaries")->as_array().size()) ==
                json_child_int(*coverage_array(m1), "canaries_for_full_coverage"));
    if (full) {
        const auto& once = m1.find("canaries")->as_array();
        EXPECT_TRUE(once.size() <= full->as_array().size());
        for (std::size_t i = 0; i < once.size(); ++i) {
            EXPECT_TRUE(canary_signature(once[i]) == canary_signature(full->as_array()[i]));
        }
    }

    const auto to_stdout = run_cli("--fingerprint " + quote(dir) + " --max-canaries 3", out);
    EXPECT_TRUE(to_stdout.exit_code == 0);
    EXPECT_TRUE(contains(to_stdout.output, "\"format\": \"libafp-canary-manifest\""));
    EXPECT_TRUE(contains(to_stdout.output, "\"uncovered\": ["));
    const Json stream = PARSE_JSON(to_stdout.output);
    EXPECT_TRUE(stream.find("canaries")->as_array().size() == 3u);

    const auto single = run_cli("--fingerprint " + quote(dir / "single.ap2") + " --json " + quote(other), out);
    EXPECT_TRUE(single.exit_code == 0);
    const Json single_manifest = PARSE_JSON(read_text(other));
    EXPECT_TRUE(single_manifest.find("canaries")->as_array().size() == 1u);
    EXPECT_TRUE(single_manifest.find("canaries")->as_array()[0].find("clip")->as_string() == "single");
    const fs::path empty = tmp.path / "empty";
    fs::create_directories(empty);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(empty) + " --json " + quote(other), out).exit_code == 1);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(dir / "junk.ifs") + " --json " + quote(other), out).exit_code == 1);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(dir) + " --max-canaries 0 --json " + quote(other), out).exit_code == 2);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(dir) + " --min-coverage 0 --json " + quote(other), out).exit_code == 2);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(dir) + " --max-frames 1", out).exit_code == 2);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(dir) + " --bogus", out).exit_code == 2);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(dir) + " --json", out).exit_code == 2);
    EXPECT_TRUE(run_cli("--fingerprint", out).exit_code == 2);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(dir) + " --audit", out).exit_code == 2);
    EXPECT_TRUE(run_cli("--fingerprint " + quote(tmp.path / "missing_dir"), out).exit_code == 1);
}

}

int main(int argc, char** argv) {
    if (argc > 1) {

        (void)argv;
    }
    TempDir tmp;
    test_clean_and_legacy_compat(tmp);
    test_w4_remove_mismatch(tmp);
    test_w5_empty_mask_strict(tmp);
    test_w6_vm_grading(tmp);
    test_w5_degenerate_rate(tmp);
    test_texture_decode(tmp);
    test_max_files_and_jobs(tmp);
    test_strict_p0_gate_ignores_p1_parse_failures(tmp);
    test_fingerprint(tmp);
    if (g_failures > 0) {
        std::cerr << "FAILED: " << g_failures << " assertion(s) failed.\n";
        return 1;
    }
    std::cout << "OK: all afp_inspect audit + fingerprint CLI tests passed.\n";
    return 0;
}
