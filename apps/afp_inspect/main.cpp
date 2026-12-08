#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "libafp/libafp.hpp"

#include "audit.hpp"
#include "fingerprint.hpp"

namespace {

namespace fs = std::filesystem;

struct AuditContext {
    afp_inspect::AuditReport* report = nullptr;
    const afp_inspect::AuditOptions* opts = nullptr;
    [[nodiscard]] bool enabled() const noexcept { return report != nullptr; }
};

void audit_parse_failure(const AuditContext& audit, const std::string& file, const std::string& clip,
                         const char* signature, const std::string& detail) {
    if (!audit.enabled()) return;
    afp_inspect::AuditViolation v;
    v.rule = "PARSE";
    v.severity = afp_inspect::AuditSeverity::P1;
    v.signature = signature;
    v.file = file;
    v.clip = clip;
    v.mode = "-";
    v.detail = detail;
    audit.report->add(std::move(v));
}

struct ScanStats {
    std::size_t files_scanned = 0;
    std::size_t files_parsed = 0;
    std::size_t files_failed = 0;

    std::size_t ap2_parsed = 0;
    std::size_t ap2_failed = 0;
    std::size_t ge2d_parsed = 0;
    std::size_t ge2d_failed = 0;
    std::size_t tdxt_parsed = 0;
    std::size_t tdxt_failed = 0;
    std::size_t bsi_parsed = 0;
    std::size_t bsi_failed = 0;
    std::size_t ifs_entries_total = 0;
    std::size_t ifs_super_skipped = 0;

    std::size_t tex_canvases_ok = 0;
    std::size_t tex_canvases_failed = 0;

    std::map<std::string, std::size_t> container_counts;
    std::map<std::uint16_t, std::size_t> tag_histogram;

    std::size_t place_object_count = 0;
    std::size_t place_object_unhandled_count = 0;
    std::map<unsigned, std::size_t> place_flags1_bits;
    std::map<unsigned, std::size_t> place_flags2_bits;

    std::map<std::uint8_t, std::size_t> filter_raw_histogram;
    std::map<std::uint8_t, std::size_t> filter_effective_histogram;
    std::size_t filter_hybrid_88b_count = 0;

    std::map<std::uint8_t, std::size_t> blend_histogram;

    std::size_t bytecode_blobs = 0;
    std::size_t opcode_modern9_total = 0;
    std::size_t opcode_legacy_total = 0;
    std::size_t opcode_unknown_total = 0;
    std::map<std::uint8_t, std::size_t> opcode_histogram;

    std::map<std::uint32_t, std::size_t> ge2d_file_flags_histogram;
    std::map<std::uint8_t, std::size_t> ge2d_draw_flags_histogram;

    std::size_t total_errors = 0;
    std::vector<std::string> sample_errors;

    std::size_t stage_loaded = 0;
    std::size_t stage_failed = 0;
    std::size_t stage_draw_commands = 0;
    std::size_t stage_vm_diagnostics = 0;
    std::vector<std::string> stage_diag_samples;

    void record_error(const std::string& msg) {
        ++total_errors;
        if (sample_errors.size() < 40u) {
            sample_errors.push_back(msg);
        }
    }
};

void merge_scan_stats(ScanStats& dst, const ScanStats& src) {
    dst.files_scanned += src.files_scanned;
    dst.files_parsed += src.files_parsed;
    dst.files_failed += src.files_failed;
    dst.ap2_parsed += src.ap2_parsed;
    dst.ap2_failed += src.ap2_failed;
    dst.ge2d_parsed += src.ge2d_parsed;
    dst.ge2d_failed += src.ge2d_failed;
    dst.tdxt_parsed += src.tdxt_parsed;
    dst.tdxt_failed += src.tdxt_failed;
    dst.bsi_parsed += src.bsi_parsed;
    dst.bsi_failed += src.bsi_failed;
    dst.ifs_entries_total += src.ifs_entries_total;
    dst.ifs_super_skipped += src.ifs_super_skipped;
    dst.tex_canvases_ok += src.tex_canvases_ok;
    dst.tex_canvases_failed += src.tex_canvases_failed;
    for (const auto& [k, v] : src.container_counts) dst.container_counts[k] += v;
    for (const auto& [k, v] : src.tag_histogram) dst.tag_histogram[k] += v;
    dst.place_object_count += src.place_object_count;
    dst.place_object_unhandled_count += src.place_object_unhandled_count;
    for (const auto& [k, v] : src.place_flags1_bits) dst.place_flags1_bits[k] += v;
    for (const auto& [k, v] : src.place_flags2_bits) dst.place_flags2_bits[k] += v;
    for (const auto& [k, v] : src.filter_raw_histogram) dst.filter_raw_histogram[k] += v;
    for (const auto& [k, v] : src.filter_effective_histogram) dst.filter_effective_histogram[k] += v;
    dst.filter_hybrid_88b_count += src.filter_hybrid_88b_count;
    for (const auto& [k, v] : src.blend_histogram) dst.blend_histogram[k] += v;
    dst.bytecode_blobs += src.bytecode_blobs;
    dst.opcode_modern9_total += src.opcode_modern9_total;
    dst.opcode_legacy_total += src.opcode_legacy_total;
    dst.opcode_unknown_total += src.opcode_unknown_total;
    for (const auto& [k, v] : src.opcode_histogram) dst.opcode_histogram[k] += v;
    for (const auto& [k, v] : src.ge2d_file_flags_histogram) dst.ge2d_file_flags_histogram[k] += v;
    for (const auto& [k, v] : src.ge2d_draw_flags_histogram) dst.ge2d_draw_flags_histogram[k] += v;
    dst.total_errors += src.total_errors;
    for (const auto& e : src.sample_errors) {
        if (dst.sample_errors.size() >= 40u) break;
        dst.sample_errors.push_back(e);
    }
    dst.stage_loaded += src.stage_loaded;
    dst.stage_failed += src.stage_failed;
    dst.stage_draw_commands += src.stage_draw_commands;
    dst.stage_vm_diagnostics += src.stage_vm_diagnostics;
    for (const auto& d : src.stage_diag_samples) {
        if (dst.stage_diag_samples.size() >= 20u) break;
        dst.stage_diag_samples.push_back(d);
    }
}

const char* container_kind_name(afp::format::ContainerKind kind) noexcept {
    using afp::format::ContainerKind;
    switch (kind) {
        case ContainerKind::IfsArchive: return "ifs";
        case ContainerKind::AfpPackage: return "afp";
        case ContainerKind::Ap2Stream: return "ap2";
        case ContainerKind::Txp2Texture: return "txp2";
        case ContainerKind::TdxtTexture: return "tdxt";
        case ContainerKind::Ge2dGeometry: return "ge2d";
        case ContainerKind::PmanTable: return "pman";
        case ContainerKind::KbinXml: return "kbin";
        case ContainerKind::BsiScript: return "bsi";
        case ContainerKind::Unknown: return "unknown";
    }
    return "unknown";
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string json_escape(std::string_view s) {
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
                    std::ostringstream oss;
                    oss << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                        << static_cast<unsigned>(c);
                    out += oss.str();
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::string hex_u8(std::uint8_t v) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0')
        << static_cast<unsigned>(v);
    return oss.str();
}

std::string hex_u16(std::uint16_t v) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::uppercase << std::setw(2) << std::setfill('0')
        << static_cast<unsigned>(v);
    return oss.str();
}

std::string hex_u32(std::uint32_t v) {
    std::ostringstream oss;
    oss << "0x" << std::hex << std::uppercase << v;
    return oss.str();
}

bool read_file_bytes(const fs::path& path, std::vector<std::byte>& out, std::string& err) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        err = "failed to open file";
        return false;
    }
    const std::streamsize sz = ifs.tellg();
    if (sz < 0) {
        err = "unable to determine file size";
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(sz));
    if (sz > 0 && !ifs.read(reinterpret_cast<char*>(out.data()), sz)) {
        err = "failed to read file bytes";
        return false;
    }
    return true;
}

void collect_bytecode_stats(const afp::format::BytecodeProgram& prog, ScanStats& stats) {
    ++stats.bytecode_blobs;
    for (const auto& inst : prog.instructions) {
        ++stats.opcode_histogram[inst.opcode];
        if (!inst.is_known) {
            ++stats.opcode_unknown_total;
        } else if (inst.is_modern_core) {
            ++stats.opcode_modern9_total;
        } else {
            ++stats.opcode_legacy_total;
        }
        if (inst.fn_body) {
            collect_bytecode_stats(*inst.fn_body, stats);
        }
    }
}

void collect_block_stats(const afp::format::Ap2ContainerBlock& block, ScanStats& stats) {
    for (const auto& tag : block.tags) {
        ++stats.tag_histogram[tag.tag_id];
        if (const auto* po = std::get_if<afp::format::Ap2PlaceObjectTag>(&tag.payload)) {
            ++stats.place_object_count;
            if (po->unhandled_flags != 0u) {
                ++stats.place_object_unhandled_count;
            }
            for (unsigned b = 0; b < 32u; ++b) {
                if ((po->flags1 & (1u << b)) != 0u) {
                    ++stats.place_flags1_bits[b];
                }
                if ((po->flags2 & (1u << b)) != 0u) {
                    ++stats.place_flags2_bits[b];
                }
            }
            if (po->blend.has_value()) {
                ++stats.blend_histogram[*po->blend];
            }
            for (const auto& flt : po->filters) {
                ++stats.filter_raw_histogram[flt.raw_type];
                ++stats.filter_effective_histogram[flt.effective_type];
                if (flt.is_hybrid_color_matrix_hsv) {
                    ++stats.filter_hybrid_88b_count;
                }
            }
            for (const auto& ev : po->events) {
                if (ev.bytecode.has_value()) {
                    collect_bytecode_stats(*ev.bytecode, stats);
                }
            }
        } else if (const auto* da = std::get_if<afp::format::Ap2DoActionTag>(&tag.payload)) {
            collect_bytecode_stats(da->bytecode, stats);
        } else if (const auto* sp = std::get_if<afp::format::Ap2DefineSpriteTag>(&tag.payload)) {
            if (sp->block) {
                collect_block_stats(*sp->block, stats);
            }
        }
    }
}

void collect_ap2_stats(const afp::format::Ap2Movie& movie, ScanStats& stats) {
    collect_block_stats(movie.root, stats);
    for (const auto& init : movie.initializers) {
        if (init.bytecode.has_value()) {
            collect_bytecode_stats(*init.bytecode, stats);
        }
    }
}

void collect_ge2d_stats(const afp::format::Ge2dShape& shape, ScanStats& stats) {
    ++stats.ge2d_file_flags_histogram[shape.file_flags];
    for (const auto& prim : shape.primitives) {
        ++stats.ge2d_draw_flags_histogram[prim.draw_flags];
    }
}

void smoke_test_stage(
    const afp::format::Ap2Movie& movie,
    const afp::Dialect& dialect,
    ScanStats& stats,
    const std::string& label) {
    try {
        afp::stage::Stage stage(dialect, nullptr);
        if (!stage.load(movie)) {
            ++stats.stage_failed;
            stats.record_error(label + ": stage load failed");
            return;
        }
        ++stats.stage_loaded;
        const float period = 1.0f / stage.fps();
        afp::render::DrawList list;
        for (int i = 0; i < 4; ++i) {
            stage.step(period);
            stage.emit_draw_list(list);
            stats.stage_draw_commands += list.size();
        }
        stats.stage_vm_diagnostics += stage.vm_state().diagnostics.size();
        for (const auto& d : stage.vm_state().diagnostics) {
            if (stats.stage_diag_samples.size() >= 20u) break;
            stats.stage_diag_samples.push_back(label + ": " + d.message);
        }
    } catch (const std::exception& e) {
        ++stats.stage_failed;
        stats.record_error(label + ": stage smoke exception: " + e.what());
    }
}

void run_stage_check(
    const afp::format::Ap2Movie& movie,
    const afp::Dialect& dialect,
    ScanStats& stats,
    const std::string& file,
    const std::string& clip,
    bool smoke,
    const AuditContext& audit) {
    if (audit.enabled()) {
        afp_inspect::AuditMovieInput in;
        in.movie = &movie;
        in.dialect = &dialect;
        in.file = file;
        in.clip = clip;
        const auto before = audit.report->clips_load_failed;
        afp_inspect::audit_movie(in, *audit.opts, *audit.report);
        if (audit.report->clips_load_failed != before) {
            ++stats.stage_failed;
        } else {
            ++stats.stage_loaded;
        }
        return;
    }
    if (smoke) {
        smoke_test_stage(movie, dialect, stats, file + ":" + clip);
    }
}

bool validate_standalone_bsi(afp::format::ByteSpan bsi_bytes, std::string& err) {
    afp::format::BinaryReader reader(bsi_bytes);
    while (reader.remaining() >= 2u) {
        std::uint16_t w = 0;
        if (!reader.read_u16_le(w)) {
            break;
        }
        if (w == 0x0000u) {
            return true;
        }
        const std::uint32_t swap_type = static_cast<std::uint32_t>((w >> 13u) & 0x7u);
        if (swap_type >= 4u) {
            err = "invalid BSI swap_type " + std::to_string(swap_type);
            return false;
        }
    }
    return true;
}

bool is_scannable_extension(const fs::path& p) {
    const std::string ext = to_lower_ascii(p.extension().string());
    return ext == ".ifs" || ext == ".txp2" || ext == ".ap2" || ext == ".geo" || ext == ".bsi";
}

void scan_ifs_buffer(
    const std::string& label,
    afp::format::ByteSpan data,
    const afp::Dialect& dialect,
    ScanStats& stats,
    bool& file_ok,
    bool smoke,
    const AuditContext& audit) {
    auto ifs_res = afp::format::parse_ifs(data);
    if (!ifs_res.ok()) {
        file_ok = false;
        stats.record_error(label + ": IFS parse failed: " + ifs_res.error.message);
        audit_parse_failure(audit, label, "-", "ifs_parse_failed", ifs_res.error.message);
        return;
    }

    const auto& arc = *ifs_res.value;
    stats.ifs_entries_total += arc.entries.size();

    std::map<std::string, bool> consumed_tex;
    if (audit.enabled() && arc.texture_list.has_value()) {
        for (const auto& canvas : arc.texture_list->canvases) {
            std::set<std::string> consumed;
            const auto before = audit.report->tex_decode_failed;
            afp_inspect::audit_ifs_canvas(data, arc, canvas, dialect, label, *audit.opts,
                                          *audit.report, consumed);
            const bool ok = audit.report->tex_decode_failed == before;
            for (const auto& path : consumed) consumed_tex[path] = ok;
        }
    }

    for (const auto& entry : arc.entries) {
        if (entry.super_ref.has_value()) {
            ++stats.ifs_super_skipped;
            continue;
        }
        if (entry.path.ends_with(".xml") || entry.path == "magic" || entry.path.ends_with("/magic")) {
            continue;
        }

        const bool is_bsi =
            entry.path.starts_with("afp/bsi/") ||
            entry.path.find("/afp/bsi/") != std::string::npos ||
            entry.path.starts_with("bsi/");
        if (is_bsi) {
            auto raw_res = afp::format::extract_ifs_entry(data, entry, true);
            if (raw_res.ok()) {
                std::string bsi_err;
                if (validate_standalone_bsi(*raw_res.value, bsi_err)) {
                    ++stats.bsi_parsed;
                } else {
                    ++stats.bsi_failed;
                    stats.record_error(label + ":" + entry.path + ": " + bsi_err);
                    audit_parse_failure(audit, label, entry.path, "bsi_invalid", bsi_err);
                }
            }
            continue;
        }

        const bool is_afp_clip =
            entry.path.starts_with("afp/") ||
            entry.path.find("/afp/") != std::string::npos;

        const bool is_geo =
            entry.path.starts_with("geo/") ||
            entry.path.find("/geo/") != std::string::npos;

        if (is_afp_clip) {
            auto ap2_bytes_res = afp::format::extract_ifs_entry(data, entry, true);
            if (!ap2_bytes_res.ok()) {
                ++stats.ap2_failed;
                stats.record_error(label + ":" + entry.path + ": " + ap2_bytes_res.error.message);
                audit_parse_failure(audit, label, entry.path, "ap2_extract_failed", ap2_bytes_res.error.message);
                continue;
            }

            std::string bsi_path;
            if (entry.path.starts_with("afp/")) {
                bsi_path = "afp/bsi/" + entry.path.substr(4u);
            } else {
                const std::size_t pos = entry.path.find("/afp/");
                bsi_path = entry.path.substr(0u, pos) + "/afp/bsi/" + entry.path.substr(pos + 5u);
            }

            std::vector<std::byte> bsi_bytes;
            if (const auto* bsi_entry = arc.find_entry(bsi_path)) {
                auto bsi_res = afp::format::extract_ifs_entry(data, *bsi_entry, true);
                if (bsi_res.ok()) {
                    bsi_bytes = std::move(*bsi_res.value);
                }
            } else {

                std::string raw_bsi_path;
                if (entry.raw_path.starts_with("afp/")) {
                    raw_bsi_path = "afp/bsi/" + entry.raw_path.substr(4u);
                }
                if (!raw_bsi_path.empty()) {
                    if (const auto* raw_bsi_entry = arc.find_entry(raw_bsi_path)) {
                        auto bsi_res = afp::format::extract_ifs_entry(data, *raw_bsi_entry, true);
                        if (bsi_res.ok()) {
                            bsi_bytes = std::move(*bsi_res.value);
                        }
                    }
                }
            }

            auto ap2_res = afp::format::parse_ap2(*ap2_bytes_res.value, bsi_bytes, dialect);
            if (!ap2_res.ok()) {
                ++stats.ap2_failed;
                stats.record_error(label + ":" + entry.path + ": AP2 parse failed: " + ap2_res.error.message);
                audit_parse_failure(audit, label, entry.path, "ap2_parse_failed", ap2_res.error.message);
            } else {
                ++stats.ap2_parsed;
                collect_ap2_stats(*ap2_res.value, stats);
                run_stage_check(*ap2_res.value, dialect, stats, label, entry.path, smoke, audit);
            }
            continue;
        }

        if (is_geo) {
            auto geo_bytes_res = afp::format::extract_ifs_entry(data, entry, true);
            if (!geo_bytes_res.ok()) {
                ++stats.ge2d_failed;
                stats.record_error(label + ":" + entry.path + ": " + geo_bytes_res.error.message);
                audit_parse_failure(audit, label, entry.path, "ge2d_extract_failed", geo_bytes_res.error.message);
                continue;
            }
            auto geo_res = afp::format::parse_ge2d(*geo_bytes_res.value, false);
            if (!geo_res.ok()) {
                ++stats.ge2d_failed;
                stats.record_error(label + ":" + entry.path + ": GE2D parse failed: " + geo_res.error.message);
                audit_parse_failure(audit, label, entry.path, "ge2d_parse_failed", geo_res.error.message);
            } else {
                ++stats.ge2d_parsed;
                collect_ge2d_stats(*geo_res.value, stats);
            }
            continue;
        }

        const bool is_tex =
            entry.path.starts_with("tex/") ||
            entry.path.find("/tex/") != std::string::npos;
        if (is_tex) {
            if (const auto it = consumed_tex.find(entry.path); it != consumed_tex.end()) {

                if (it->second) {
                    ++stats.tex_canvases_ok;
                } else {
                    ++stats.tex_canvases_failed;
                }
                continue;
            }
            auto tex_bytes_res = afp::format::extract_ifs_entry(data, entry, true);
            if (tex_bytes_res.ok()) {
                ++stats.tex_canvases_ok;
            } else {
                ++stats.tex_canvases_failed;
                stats.record_error(label + ":" + entry.path + ": canvas extract failed: " + tex_bytes_res.error.message);
                audit_parse_failure(audit, label, entry.path, "tex_extract_failed", tex_bytes_res.error.message);
            }
            continue;
        }

        if (entry.size >= 4u && entry.offset + entry.size <= data.size()) {
            const auto probe = afp::format::probe_container(data.subspan(entry.offset, entry.size));
            if (probe.kind == afp::format::ContainerKind::TdxtTexture) {
                auto tdxt_res = afp::format::parse_tdxt(
                    data.subspan(entry.offset, entry.size),
                    dialect.texture_format_dialect);
                if (tdxt_res.ok()) {
                    ++stats.tdxt_parsed;
                    if (audit.enabled()) {
                        afp_inspect::audit_tdxt_decode(data.subspan(entry.offset, entry.size),
                                                       *tdxt_res.value, dialect, label, entry.path,
                                                       *audit.opts, *audit.report);
                    }
                } else {
                    ++stats.tdxt_failed;
                    stats.record_error(label + ":" + entry.path + ": TDXT failed: " + tdxt_res.error.message);
                    audit_parse_failure(audit, label, entry.path, "tdxt_parse_failed", tdxt_res.error.message);
                }
            }
        }
    }
}

void scan_txp2_buffer(
    const std::string& label,
    afp::format::ByteSpan data,
    const afp::Dialect& dialect,
    ScanStats& stats,
    bool& file_ok,
    bool smoke,
    const AuditContext& audit) {
    auto txp_res = afp::format::parse_txp2(data);
    if (!txp_res.ok()) {
        file_ok = false;
        stats.record_error(label + ": TXP2 parse failed: " + txp_res.error.message);
        audit_parse_failure(audit, label, "-", "txp2_parse_failed", txp_res.error.message);
        return;
    }

    const auto& arc = *txp_res.value;
    for (std::size_t i = 0; i < arc.textures.size(); ++i) {
        auto tex_res = afp::format::extract_txp2_texture(data, arc, i);
        if (!tex_res.ok()) {
            ++stats.tdxt_failed;
            stats.record_error(label + ":tex[" + std::to_string(i) + "]: " + tex_res.error.message);
            audit_parse_failure(audit, label, "tex[" + std::to_string(i) + "]",
                                "tdxt_extract_failed", tex_res.error.message);
            continue;
        }
        auto tdxt_res = afp::format::parse_tdxt(*tex_res.value, dialect.texture_format_dialect);
        if (tdxt_res.ok()) {
            ++stats.tdxt_parsed;
            if (audit.enabled()) {
                afp_inspect::audit_tdxt_decode(*tex_res.value, *tdxt_res.value, dialect, label,
                                               "tex[" + std::to_string(i) + "]",
                                               *audit.opts, *audit.report);
            }
        } else {
            ++stats.tdxt_failed;
            stats.record_error(label + ":tex[" + std::to_string(i) + "]: " + tdxt_res.error.message);
            audit_parse_failure(audit, label, "tex[" + std::to_string(i) + "]",
                                "tdxt_parse_failed", tdxt_res.error.message);
        }
    }

    for (std::size_t i = 0; i < arc.ap2_clips.size(); ++i) {
        const auto& clip = arc.ap2_clips[i];
        if (clip.data_offset > data.size() || clip.data_length > data.size() - clip.data_offset) {
            ++stats.ap2_failed;
            stats.record_error(label + ":ap2[" + clip.name + "]: out of bounds");
            audit_parse_failure(audit, label, "ap2[" + clip.name + "]", "ap2_out_of_bounds", "clip data out of bounds");
            continue;
        }
        afp::format::ByteSpan bsi_span;
        if (i < arc.bsi_headers.size()) {
            const auto& bsi = arc.bsi_headers[i];
            if (bsi.data_offset <= data.size() && bsi.data_length <= data.size() - bsi.data_offset) {
                bsi_span = data.subspan(bsi.data_offset, bsi.data_length);
            }
        }
        auto ap2_res = afp::format::parse_ap2(
            data.subspan(clip.data_offset, clip.data_length),
            bsi_span,
            dialect);
        if (!ap2_res.ok()) {
            ++stats.ap2_failed;
            stats.record_error(label + ":ap2[" + clip.name + "]: " + ap2_res.error.message);
            audit_parse_failure(audit, label, "ap2[" + clip.name + "]", "ap2_parse_failed", ap2_res.error.message);
        } else {
            ++stats.ap2_parsed;
            collect_ap2_stats(*ap2_res.value, stats);
            run_stage_check(*ap2_res.value, dialect, stats, label, "ap2[" + clip.name + "]", smoke, audit);
        }
    }

    for (const auto& shp : arc.ge2d_shapes) {
        if (shp.data_offset > data.size() || shp.data_length > data.size() - shp.data_offset) {
            ++stats.ge2d_failed;
            stats.record_error(label + ":geo[" + shp.name + "]: out of bounds");
            audit_parse_failure(audit, label, "geo[" + shp.name + "]", "ge2d_out_of_bounds", "shape data out of bounds");
            continue;
        }
        auto geo_res = afp::format::parse_ge2d(
            data.subspan(shp.data_offset, shp.data_length),
            arc.text_obfuscated);
        if (!geo_res.ok()) {
            ++stats.ge2d_failed;
            stats.record_error(label + ":geo[" + shp.name + "]: " + geo_res.error.message);
            audit_parse_failure(audit, label, "geo[" + shp.name + "]", "ge2d_parse_failed", geo_res.error.message);
        } else {
            ++stats.ge2d_parsed;
            collect_ge2d_stats(*geo_res.value, stats);
        }
    }
}

void scan_single_file(const fs::path& file_path, const afp::Dialect& dialect, ScanStats& stats,
                      bool smoke, const AuditContext& audit) {
    ++stats.files_scanned;
    const std::string label = file_path.string();
    std::vector<std::byte> buf;
    std::string io_err;
    if (!read_file_bytes(file_path, buf, io_err)) {
        ++stats.files_failed;
        stats.record_error(label + ": " + io_err);
        audit_parse_failure(audit, label, "-", "io_failed", io_err);
        return;
    }

    const std::string ext = to_lower_ascii(file_path.extension().string());
    const auto probe = afp::format::probe_container(buf);

    if (ext == ".bsi" && probe.kind == afp::format::ContainerKind::Unknown) {
        ++stats.container_counts["bsi"];
        std::string bsi_err;
        if (validate_standalone_bsi(buf, bsi_err)) {
            ++stats.bsi_parsed;
            ++stats.files_parsed;
        } else {
            ++stats.bsi_failed;
            ++stats.files_failed;
            stats.record_error(label + ": " + bsi_err);
            audit_parse_failure(audit, label, "-", "bsi_invalid", bsi_err);
        }
        return;
    }

    ++stats.container_counts[container_kind_name(probe.kind)];
    bool file_ok = true;

    switch (probe.kind) {
        case afp::format::ContainerKind::IfsArchive:
            scan_ifs_buffer(label, buf, dialect, stats, file_ok, smoke, audit);
            break;
        case afp::format::ContainerKind::Txp2Texture:
            scan_txp2_buffer(label, buf, dialect, stats, file_ok, smoke, audit);
            break;
        case afp::format::ContainerKind::Ge2dGeometry: {
            auto res = afp::format::parse_ge2d(buf, false);
            if (res.ok()) {
                ++stats.ge2d_parsed;
                collect_ge2d_stats(*res.value, stats);
            } else {
                ++stats.ge2d_failed;
                file_ok = false;
                stats.record_error(label + ": " + res.error.message);
                audit_parse_failure(audit, label, "-", "ge2d_parse_failed", res.error.message);
            }
            break;
        }
        case afp::format::ContainerKind::TdxtTexture: {
            auto res = afp::format::parse_tdxt(buf, dialect.texture_format_dialect);
            if (res.ok()) {
                ++stats.tdxt_parsed;
                if (audit.enabled()) {
                    afp_inspect::audit_tdxt_decode(buf, *res.value, dialect, label, "-",
                                                   *audit.opts, *audit.report);
                }
            } else {
                ++stats.tdxt_failed;
                file_ok = false;
                stats.record_error(label + ": " + res.error.message);
                audit_parse_failure(audit, label, "-", "tdxt_parse_failed", res.error.message);
            }
            break;
        }
        case afp::format::ContainerKind::Ap2Stream: {
            auto res = afp::format::parse_ap2(buf, {}, dialect);
            if (res.ok()) {
                ++stats.ap2_parsed;
                collect_ap2_stats(*res.value, stats);
                run_stage_check(*res.value, dialect, stats, label, "root", smoke, audit);
            } else {
                ++stats.ap2_failed;
                file_ok = false;
                stats.record_error(label + ": " + res.error.message);
                audit_parse_failure(audit, label, "-", "ap2_parse_failed", res.error.message);
            }
            break;
        }
        default:
            file_ok = false;
            stats.record_error(label + ": unknown or unsupported container format");
            audit_parse_failure(audit, label, "-", "unknown_container", "unknown or unsupported container format");
            break;
    }

    if (file_ok) {
        ++stats.files_parsed;
    } else {
        ++stats.files_failed;
    }
}

void print_json_report(const std::string& target, const ScanStats& s) {
    std::cout << "{\n"
              << "  \"version\": \"" << json_escape(afp::kVersionString) << "\",\n"
              << "  \"target\": \"" << json_escape(target) << "\",\n"
              << "  \"files\": {\n"
              << "    \"scanned\": " << s.files_scanned << ",\n"
              << "    \"parsed\": " << s.files_parsed << ",\n"
              << "    \"failed\": " << s.files_failed << "\n"
              << "  },\n"
              << "  \"items\": {\n"
              << "    \"ifs_entries_total\": " << s.ifs_entries_total << ",\n"
              << "    \"ifs_super_skipped\": " << s.ifs_super_skipped << ",\n"
              << "    \"ap2_parsed\": " << s.ap2_parsed << ",\n"
              << "    \"ap2_failed\": " << s.ap2_failed << ",\n"
              << "    \"ge2d_parsed\": " << s.ge2d_parsed << ",\n"
              << "    \"ge2d_failed\": " << s.ge2d_failed << ",\n"
              << "    \"tdxt_parsed\": " << s.tdxt_parsed << ",\n"
              << "    \"tdxt_failed\": " << s.tdxt_failed << ",\n"
              << "    \"bsi_parsed\": " << s.bsi_parsed << ",\n"
              << "    \"bsi_failed\": " << s.bsi_failed << ",\n"
              << "    \"tex_canvases_ok\": " << s.tex_canvases_ok << ",\n"
              << "    \"tex_canvases_failed\": " << s.tex_canvases_failed << "\n"
              << "  },\n";

    std::cout << "  \"containers\": {";
    bool first = true;
    for (const auto& [k, v] : s.container_counts) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n    \"" << json_escape(k) << "\": " << v;
    }
    std::cout << (first ? "},\n" : "\n  },\n");

    std::cout << "  \"tags\": {";
    first = true;
    for (const auto& [id, cnt] : s.tag_histogram) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n    \"" << hex_u16(id) << ":" << afp::format::ap2_tag_name(id) << "\": " << cnt;
    }
    std::cout << (first ? "},\n" : "\n  },\n");

    std::cout << "  \"place_object\": {\n"
              << "    \"total\": " << s.place_object_count << ",\n"
              << "    \"with_unhandled_flags\": " << s.place_object_unhandled_count << ",\n"
              << "    \"flags1_bits\": {";
    first = true;
    for (const auto& [bit, cnt] : s.place_flags1_bits) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n      \"" << hex_u32(1u << bit) << "\": " << cnt;
    }
    std::cout << (first ? "},\n" : "\n    },\n");
    std::cout << "    \"flags2_bits\": {";
    first = true;
    for (const auto& [bit, cnt] : s.place_flags2_bits) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n      \"" << hex_u32(1u << bit) << "\": " << cnt;
    }
    std::cout << (first ? "}\n" : "\n    }\n");
    std::cout << "  },\n";

    std::cout << "  \"filters\": {\n"
              << "    \"hybrid_88b_count\": " << s.filter_hybrid_88b_count << ",\n"
              << "    \"raw_types\": {";
    first = true;
    for (const auto& [id, cnt] : s.filter_raw_histogram) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n      \"" << static_cast<unsigned>(id) << "\": " << cnt;
    }
    std::cout << (first ? "},\n" : "\n    },\n");
    std::cout << "    \"effective_types\": {";
    first = true;
    for (const auto& [id, cnt] : s.filter_effective_histogram) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n      \"" << static_cast<unsigned>(id) << "\": " << cnt;
    }
    std::cout << (first ? "}\n" : "\n    }\n");
    std::cout << "  },\n";

    std::cout << "  \"blends\": {";
    first = true;
    for (const auto& [id, cnt] : s.blend_histogram) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n    \"" << static_cast<unsigned>(id) << "\": " << cnt;
    }
    std::cout << (first ? "},\n" : "\n  },\n");

    std::cout << "  \"bytecode\": {\n"
              << "    \"blobs\": " << s.bytecode_blobs << ",\n"
              << "    \"modern9_ops\": " << s.opcode_modern9_total << ",\n"
              << "    \"legacy_ops\": " << s.opcode_legacy_total << ",\n"
              << "    \"unknown_ops\": " << s.opcode_unknown_total << ",\n"
              << "    \"opcodes\": {";
    first = true;
    for (const auto& [op, cnt] : s.opcode_histogram) {
        if (!first) std::cout << ",";
        first = false;
        const auto info = afp::format::lookup_opcode(op);
        std::cout << "\n      \"" << hex_u8(op) << ":" << info.mnemonic << "\": " << cnt;
    }
    std::cout << (first ? "}\n" : "\n    }\n");
    std::cout << "  },\n";

    std::cout << "  \"ge2d\": {\n"
              << "    \"file_flags\": {";
    first = true;
    for (const auto& [fl, cnt] : s.ge2d_file_flags_histogram) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n      \"" << hex_u32(fl) << "\": " << cnt;
    }
    std::cout << (first ? "},\n" : "\n    },\n");
    std::cout << "    \"draw_flags\": {";
    first = true;
    for (const auto& [fl, cnt] : s.ge2d_draw_flags_histogram) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n      \"" << hex_u8(fl) << "\": " << cnt;
    }
    std::cout << (first ? "}\n" : "\n    }\n");
    std::cout << "  },\n";

    std::cout << "  \"errors\": {\n"
              << "    \"total\": " << s.total_errors << ",\n"
              << "    \"samples\": [";
    first = true;
    for (const auto& err : s.sample_errors) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n      \"" << json_escape(err) << "\"";
    }
    std::cout << (first ? "]\n" : "\n    ]\n");
    std::cout << "  },\n";

    std::cout << "  \"stage_smoke\": {\n"
              << "    \"loaded\": " << s.stage_loaded << ",\n"
              << "    \"failed\": " << s.stage_failed << ",\n"
              << "    \"draw_commands\": " << s.stage_draw_commands << ",\n"
              << "    \"vm_diagnostics\": " << s.stage_vm_diagnostics << ",\n"
              << "    \"diag_samples\": [";
    first = true;
    for (const auto& d : s.stage_diag_samples) {
        if (!first) std::cout << ",";
        first = false;
        std::cout << "\n      \"" << json_escape(d) << "\"";
    }
    std::cout << (first ? "]\n" : "\n    ]\n");
    std::cout << "  }\n"
              << "}\n";
}

void print_text_report(const std::string& target, const ScanStats& s) {
    std::cout << "afp_inspect (" << afp::kVersionString << ") report for: " << target << "\n"
              << "  Files      : scanned=" << s.files_scanned
              << " parsed=" << s.files_parsed
              << " failed=" << s.files_failed << "\n"
              << "  Items      : ifs_entries=" << s.ifs_entries_total
              << " super_skipped=" << s.ifs_super_skipped
              << " ap2=" << s.ap2_parsed << "/" << (s.ap2_parsed + s.ap2_failed)
              << " ge2d=" << s.ge2d_parsed << "/" << (s.ge2d_parsed + s.ge2d_failed)
              << " tdxt=" << s.tdxt_parsed << "/" << (s.tdxt_parsed + s.tdxt_failed)
              << " bsi=" << s.bsi_parsed << "/" << (s.bsi_parsed + s.bsi_failed)
              << " tex_canvas=" << s.tex_canvases_ok << "/" << (s.tex_canvases_ok + s.tex_canvases_failed) << "\n";

    std::cout << "  Containers :";
    for (const auto& [k, v] : s.container_counts) {
        std::cout << " " << k << "=" << v;
    }
    std::cout << "\n";

    if (!s.tag_histogram.empty()) {
        std::cout << "  AP2 Tags   :";
        for (const auto& [id, cnt] : s.tag_histogram) {
            std::cout << " " << hex_u16(id) << "(" << afp::format::ap2_tag_name(id) << ")=" << cnt;
        }
        std::cout << "\n";
    }

    if (s.place_object_count > 0u) {
        std::cout << "  PlaceObject: total=" << s.place_object_count
                  << " unhandled=" << s.place_object_unhandled_count << "\n";
        std::cout << "    flags1   :";
        for (const auto& [bit, cnt] : s.place_flags1_bits) {
            std::cout << " " << hex_u32(1u << bit) << "=" << cnt;
        }
        std::cout << "\n";
        if (!s.place_flags2_bits.empty()) {
            std::cout << "    flags2   :";
            for (const auto& [bit, cnt] : s.place_flags2_bits) {
                std::cout << " " << hex_u32(1u << bit) << "=" << cnt;
            }
            std::cout << "\n";
        }
    }

    if (!s.filter_raw_histogram.empty()) {
        std::cout << "  Filters    : hybrid_88b=" << s.filter_hybrid_88b_count;
        for (const auto& [id, cnt] : s.filter_effective_histogram) {
            std::cout << " id" << static_cast<unsigned>(id) << "=" << cnt;
        }
        std::cout << "\n";
    }

    if (!s.blend_histogram.empty()) {
        std::cout << "  Blends     :";
        for (const auto& [id, cnt] : s.blend_histogram) {
            std::cout << " id" << static_cast<unsigned>(id) << "=" << cnt;
        }
        std::cout << "\n";
    }

    if (s.bytecode_blobs > 0u) {
        std::cout << "  Bytecode   : blobs=" << s.bytecode_blobs
                  << " modern9=" << s.opcode_modern9_total
                  << " legacy=" << s.opcode_legacy_total
                  << " unknown=" << s.opcode_unknown_total << "\n";
        std::cout << "    opcodes  :";
        for (const auto& [op, cnt] : s.opcode_histogram) {
            const auto info = afp::format::lookup_opcode(op);
            std::cout << " " << hex_u8(op) << "(" << info.mnemonic << ")=" << cnt;
        }
        std::cout << "\n";
    }

    if (!s.ge2d_file_flags_histogram.empty() || !s.ge2d_draw_flags_histogram.empty()) {
        std::cout << "  GE2D flags : file={";
        bool first = true;
        for (const auto& [fl, cnt] : s.ge2d_file_flags_histogram) {
            if (!first) std::cout << ", ";
            first = false;
            std::cout << hex_u32(fl) << ":" << cnt;
        }
        std::cout << "} draw={";
        first = true;
        for (const auto& [fl, cnt] : s.ge2d_draw_flags_histogram) {
            if (!first) std::cout << ", ";
            first = false;
            std::cout << hex_u8(fl) << ":" << cnt;
        }
        std::cout << "}\n";
    }

    std::cout << "  Errors     : " << s.total_errors << "\n";
    for (const auto& err : s.sample_errors) {
        std::cout << "    - " << err << "\n";
    }
    if (s.stage_loaded > 0u || s.stage_failed > 0u) {
        std::cout << "  StageSmoke : loaded=" << s.stage_loaded
                  << " failed=" << s.stage_failed
                  << " draw_cmds=" << s.stage_draw_commands
                  << " vm_diags=" << s.stage_vm_diagnostics << "\n";
    }
}

void print_usage() {
    std::cout << "afp_inspect (" << afp::kVersionString << ")\n"
              << "Usage:\n"
              << "  afp_inspect --version\n"
              << "  afp_inspect inspect <path> [--json] [--max-files N] [--smoke]\n"
              << "  afp_inspect --audit <path> [--strict] [--json <report.json>]\n"
              << "                             [--max-files N] [--top N] [--jobs N]\n"
              << "  afp_inspect audit <path> ...          (alias of --audit)\n"
              << "  afp_inspect inspect <path> --audit ... (audit inside inspect)\n"
              << "  afp_inspect --fingerprint <path> [--json <manifest.json>] [--max-canaries N]\n"
              << "                             [--min-coverage K] [--max-frames N] [--sample-ticks N]\n"
              << "                             [--tick-cap N] [--max-files N] [--jobs N]\n"
              << "  afp_inspect fingerprint <path> ...     (alias of --fingerprint)\n"
              << "  afp_inspect inspect <path> --fingerprint ... (fingerprint inside inspect)\n"
              << "\n"
              << "--audit runs the W1-W6 dynamic semantic watchdogs over every playable\n"
              << "clip (dual loop_root modes, adaptive full-lifecycle stepping, texture\n"
              << "RGBA8 decode checks). --strict exits non-zero on any P0 violation.\n"
              << "--fingerprint extracts a structural + runtime feature set from every\n"
              << "clip afp_viewer can load and picks at most N (default 48) high-coverage\n"
              << "(file, clip) canaries plus representative frames by greedy set cover:\n"
              << "first until every feature is shown once, then (default --min-coverage 2)\n"
              << "until every feature is shown by K canaries. The JSON manifest feeds\n"
              << "afp_viewer --batch; without --json it goes to stdout.\n";
}

int collect_scan_files(const std::string& target_path, std::size_t max_files,
                       std::vector<fs::path>& files) {
    std::error_code ec;
    const fs::path root(target_path);
    if (!fs::exists(root, ec)) {
        std::cerr << "error: path does not exist: " << target_path << "\n";
        return 1;
    }
    if (fs::is_regular_file(root, ec)) {
        files.push_back(root);
    } else if (fs::is_directory(root, ec)) {
        for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (it->is_regular_file(ec) && is_scannable_extension(it->path())) {
                files.push_back(it->path());
            }
        }
        std::sort(files.begin(), files.end());
        if (max_files > 0u && files.size() > max_files) {
            files.resize(max_files);
        }
    } else {
        std::cerr << "error: unsupported path type: " << target_path << "\n";
        return 1;
    }
    return 0;
}

int run_audit(const std::string& target_path, const std::vector<fs::path>& files,
              const afp_inspect::AuditOptions& opts, const std::string& json_path) {
    const auto t0 = std::chrono::steady_clock::now();
    const afp::Dialect dialect = afp::Dialect::ap2_modern();
    ScanStats stats;
    afp_inspect::AuditReport report;
    report.options = &opts;

    unsigned jobs = opts.jobs;
    if (jobs == 0u) jobs = 1u;
    if (jobs > 64u) jobs = 64u;
    if (jobs > files.size()) jobs = static_cast<unsigned>(std::max<std::size_t>(files.size(), 1u));

    std::atomic<std::size_t> processed{0u};
    std::atomic<bool> done{false};
    std::thread monitor;
    if (jobs > 1u && files.size() > 1u) {
        monitor = std::thread([&] {
            while (!done.load()) {
                std::this_thread::sleep_for(std::chrono::seconds(10));
                if (done.load()) break;
                std::cerr << "[audit] " << processed.load() << "/" << files.size() << " files\n";
            }
        });
    }

    if (jobs <= 1u) {
        const AuditContext ctx{&report, &opts};
        for (const auto& f : files) {
            scan_single_file(f, dialect, stats, false, ctx);
            processed.fetch_add(1u);
        }
    } else {
        struct Worker {
            ScanStats stats;
            afp_inspect::AuditReport report;
        };
        std::vector<Worker> workers(jobs);
        for (auto& w : workers) w.report.options = &opts;
        std::vector<std::thread> threads;
        threads.reserve(jobs);
        for (unsigned j = 0; j < jobs; ++j) {
            const std::size_t begin = files.size() * j / jobs;
            const std::size_t end = files.size() * (j + 1u) / jobs;
            threads.emplace_back([&, j, begin, end] {
                const AuditContext ctx{&workers[j].report, &opts};
                for (std::size_t i = begin; i < end; ++i) {
                    scan_single_file(files[i], dialect, workers[j].stats, false, ctx);
                    processed.fetch_add(1u);
                }
            });
        }
        for (auto& t : threads) t.join();
        for (const auto& w : workers) {
            merge_scan_stats(stats, w.stats);
            report.merge(w.report);
        }
    }
    done.store(true);
    if (monitor.joinable()) monitor.join();

    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!json_path.empty()) {
        std::ofstream out(json_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            std::cerr << "error: cannot open report path: " << json_path << "\n";
            return 1;
        }
        afp_inspect::write_audit_json(out, target_path, stats, report, opts, elapsed);
        out.flush();
        if (!out) {
            std::cerr << "error: failed writing report: " << json_path << "\n";
            return 1;
        }
        std::cout << "audit report written: " << json_path << "\n";
    }
    afp_inspect::print_audit_text(std::cout, target_path, report, opts, elapsed);

    const bool any_failed =
        stats.files_failed > 0u ||
        stats.ap2_failed > 0u ||
        stats.bsi_failed > 0u ||
        stats.ge2d_failed > 0u ||
        stats.tdxt_failed > 0u ||
        stats.tex_canvases_failed > 0u ||
        stats.stage_failed > 0u;
    if (opts.strict) {
        if (report.total_p0 > 0u) {
            std::cerr << "strict: " << report.total_p0 << " P0 violation(s)\n";
            return 1;
        }

        return 0;
    }
    return any_failed ? 1 : 0;
}

int run_fingerprint(const std::string& target_path, const std::vector<fs::path>& files,
                    const afp_inspect::FingerprintOptions& opts, const std::string& json_path) {
    const auto t0 = std::chrono::steady_clock::now();
    const afp::Dialect dialect = afp::Dialect::ap2_modern();
    afp_inspect::FeatureRegistry registry;
    afp_inspect::FingerprintResult result;
    std::vector<afp_inspect::ClipFeatures>& clips = result.clips;

    unsigned jobs = opts.jobs == 0u ? 1u : opts.jobs;
    if (jobs > 64u) jobs = 64u;
    if (jobs > files.size()) jobs = static_cast<unsigned>(std::max<std::size_t>(files.size(), 1u));

    const auto scan_one = [&](const fs::path& file, afp_inspect::FingerprintScanStats& stats,
                              std::vector<afp_inspect::ClipFeatures>& out) {
        std::vector<std::byte> buf;
        std::string io_err;
        if (!read_file_bytes(file, buf, io_err)) {
            ++stats.files_scanned;
            ++stats.files_failed;
            stats.record_error(file.string() + ": " + io_err);
            return;
        }
        try {
            afp_inspect::fingerprint_scan_buffer(file.string(), buf, dialect, opts, registry, out, stats);
        } catch (const std::exception& e) {

            ++stats.packages_rejected;
            ++stats.reject_reasons["exception"];
            stats.record_error(file.string() + ": exception: " + e.what());
        }
    };

    std::atomic<std::size_t> processed{0u};
    std::atomic<bool> done{false};
    std::thread monitor;
    if (jobs > 1u && files.size() > 1u) {

        monitor = std::thread([&] {
            auto next_report = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!done.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if (done.load()) break;
                if (std::chrono::steady_clock::now() >= next_report) {
                    std::cerr << "[fingerprint] " << processed.load() << "/" << files.size() << " files\n";
                    next_report += std::chrono::seconds(10);
                }
            }
        });
    }

    if (jobs <= 1u) {
        for (const auto& f : files) {
            scan_one(f, result.stats, clips);
            processed.fetch_add(1u);
        }
    } else {
        struct Worker {
            afp_inspect::FingerprintScanStats stats;
            std::vector<afp_inspect::ClipFeatures> clips;
        };
        std::vector<Worker> workers(jobs);
        std::vector<std::thread> threads;
        threads.reserve(jobs);
        for (unsigned j = 0; j < jobs; ++j) {
            const std::size_t begin = files.size() * j / jobs;
            const std::size_t end = files.size() * (j + 1u) / jobs;
            threads.emplace_back([&, j, begin, end] {
                for (std::size_t i = begin; i < end; ++i) {
                    scan_one(files[i], workers[j].stats, workers[j].clips);
                    processed.fetch_add(1u);
                }
            });
        }
        for (auto& t : threads) t.join();
        for (auto& w : workers) {
            result.stats.merge(w.stats);
            clips.insert(clips.end(), std::make_move_iterator(w.clips.begin()), std::make_move_iterator(w.clips.end()));
        }
    }
    done.store(true);
    if (monitor.joinable()) monitor.join();

    std::sort(clips.begin(), clips.end(), [](const auto& a, const auto& b) {
        return a.file != b.file ? a.file < b.file : a.clip_index < b.clip_index;
    });
    result.cover = afp_inspect::greedy_set_cover(clips, registry, opts);

    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (json_path.empty()) {
        std::cout << afp_apps::json::serialize(afp_inspect::build_manifest(result, registry, target_path, opts)) << "\n";
    } else {
        std::ofstream out(json_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            std::cerr << "error: cannot open manifest path: " << json_path << "\n";
            return 1;
        }
        out << afp_apps::json::serialize(afp_inspect::build_manifest(result, registry, target_path, opts)) << "\n";
        out.flush();
        if (!out) {
            std::cerr << "error: failed writing manifest: " << json_path << "\n";
            return 1;
        }
        std::cout << "canary manifest written: " << json_path << "\n";
        afp_inspect::print_fingerprint_text(std::cout, result, registry, target_path, opts, elapsed);
    }
    if (result.cover.canaries.empty()) {
        std::cerr << "error: no viewer-loadable clip found, nothing to select\n";
        return 1;
    }
    return 0;
}

}

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 0;
    }

    const std::string_view cmd = argv[1];
    if (cmd == "--version" || cmd == "-v") {
        std::cout << "libafp " << afp::kVersionString << "\n";
        return 0;
    }
    if (cmd == "--help" || cmd == "-h") {
        print_usage();
        return 0;
    }

    bool audit_mode = (cmd == "--audit" || cmd == "audit");
    bool fingerprint_mode = (cmd == "--fingerprint" || cmd == "fingerprint");
    if (cmd == "inspect") {
        for (int i = 2; i < argc; ++i) {
            if (std::string_view(argv[i]) == "--audit") audit_mode = true;
            if (std::string_view(argv[i]) == "--fingerprint") fingerprint_mode = true;
        }
    }
    if (audit_mode && fingerprint_mode) {
        std::cerr << "error: --audit and --fingerprint are mutually exclusive\n";
        return 2;
    }

    if (fingerprint_mode) {
        std::string target_path;
        std::string json_path;
        afp_inspect::FingerprintOptions opts;
        const auto number = [&](int& i, long long& value) -> bool {
            if (i + 1 >= argc) return false;
            try {
                value = std::stoll(argv[++i]);
            } catch (...) {
                return false;
            }
            return true;
        };
        for (int i = 2; i < argc; ++i) {
            const std::string_view arg = argv[i];
            long long value = 0;
            if (arg == "--fingerprint") {
                continue;
            } else if (arg == "--json") {
                if (i + 1 >= argc || std::string_view(argv[i + 1]).starts_with("--")) {
                    std::cerr << "error: --json requires a manifest path\n";
                    return 2;
                }
                json_path = argv[++i];
            } else if (arg == "--max-canaries") {
                if (!number(i, value) || value < 1 || value > 100000) {
                    std::cerr << "error: invalid --max-canaries value (1..100000)\n";
                    return 2;
                }
                opts.max_canaries = static_cast<std::size_t>(value);
            } else if (arg == "--min-coverage") {
                if (!number(i, value) || value < 1 || value > 8) {
                    std::cerr << "error: invalid --min-coverage value (1..8)\n";
                    return 2;
                }
                opts.min_coverage = static_cast<std::size_t>(value);
            } else if (arg == "--max-frames") {
                if (!number(i, value) || value < 2 || value > 64) {
                    std::cerr << "error: invalid --max-frames value (2..64)\n";
                    return 2;
                }
                opts.max_frames = static_cast<std::size_t>(value);
            } else if (arg == "--sample-ticks") {
                if (!number(i, value) || value < 2 || value > 256) {
                    std::cerr << "error: invalid --sample-ticks value (2..256)\n";
                    return 2;
                }
                opts.sample_ticks = static_cast<unsigned>(value);
            } else if (arg == "--tick-cap") {
                if (!number(i, value) || value < 3) {
                    std::cerr << "error: invalid --tick-cap value (>= 3)\n";
                    return 2;
                }
                opts.tick_cap = static_cast<std::uint64_t>(value);
            } else if (arg == "--max-files") {
                if (!number(i, value) || value < 0) {
                    std::cerr << "error: invalid --max-files value\n";
                    return 2;
                }
                opts.max_files = static_cast<std::size_t>(value);
            } else if (arg == "--jobs") {
                if (!number(i, value) || value < 1 || value > 64) {
                    std::cerr << "error: invalid --jobs value (1..64)\n";
                    return 2;
                }
                opts.jobs = static_cast<unsigned>(value);
            } else if (target_path.empty()) {
                target_path = std::string(arg);
            } else {
                std::cerr << "error: unexpected argument: " << arg << "\n";
                return 2;
            }
        }
        if (target_path.empty()) {
            print_usage();
            return 2;
        }
        std::vector<fs::path> files;
        if (const int rc = collect_scan_files(target_path, opts.max_files, files); rc != 0) {
            return rc;
        }
        return run_fingerprint(target_path, files, opts, json_path);
    }

    if (audit_mode && argc >= 2) {
        std::string target_path;
        std::string json_path;
        afp_inspect::AuditOptions opts;
        const int start = (cmd == "inspect") ? 2 : 2;
        for (int i = start; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--audit" || arg == "--smoke") {
                continue;
            } else if (arg == "--strict") {
                opts.strict = true;
            } else if (arg == "--json") {
                if (i + 1 >= argc) {
                    std::cerr << "error: --json requires a report path in audit mode\n";
                    return 2;
                }
                json_path = argv[++i];
            } else if (arg == "--max-files" && i + 1 < argc) {
                try {
                    const long long v = std::stoll(argv[++i]);
                    opts.max_files = v > 0 ? static_cast<std::size_t>(v) : 0u;
                } catch (...) {
                    std::cerr << "error: invalid --max-files value\n";
                    return 2;
                }
            } else if (arg == "--top" && i + 1 < argc) {
                try {
                    const long long v = std::stoll(argv[++i]);
                    opts.top_n = v > 0 ? static_cast<std::size_t>(v) : 1u;
                } catch (...) {
                    std::cerr << "error: invalid --top value\n";
                    return 2;
                }
            } else if (arg == "--jobs" && i + 1 < argc) {
                try {
                    const long long v = std::stoll(argv[++i]);
                    opts.jobs = v > 0 ? static_cast<unsigned>(std::min<long long>(v, 64)) : 1u;
                } catch (...) {
                    std::cerr << "error: invalid --jobs value\n";
                    return 2;
                }
            } else if (target_path.empty()) {
                target_path = std::string(arg);
            } else {
                std::cerr << "error: unexpected argument: " << arg << "\n";
                return 2;
            }
        }
        if (target_path.empty()) {
            print_usage();
            return 2;
        }
        std::vector<fs::path> files;
        if (const int rc = collect_scan_files(target_path, opts.max_files, files); rc != 0) {
            return rc;
        }
        return run_audit(target_path, files, opts, json_path);
    }

    if (cmd == "inspect" && argc >= 3) {
        std::string target_path;
        bool json_output = false;
        bool smoke = false;
        std::size_t max_files = 0;

        for (int i = 2; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--json") {
                json_output = true;
            } else if (arg == "--smoke") {
                smoke = true;
            } else if (arg == "--max-files" && i + 1 < argc) {
                try {
                    const long long v = std::stoll(argv[++i]);
                    max_files = v > 0 ? static_cast<std::size_t>(v) : 0u;
                } catch (...) {
                    std::cerr << "error: invalid --max-files value\n";
                    return 2;
                }
            } else if (target_path.empty()) {
                target_path = std::string(arg);
            } else {
                std::cerr << "error: unexpected argument: " << arg << "\n";
                return 2;
            }
        }

        if (target_path.empty()) {
            print_usage();
            return 2;
        }

        std::vector<fs::path> files;
        if (const int rc = collect_scan_files(target_path, max_files, files); rc != 0) {
            return rc;
        }

        ScanStats stats;
        const afp::Dialect dialect = afp::Dialect::ap2_modern();
        const AuditContext no_audit;
        for (const auto& f : files) {
            scan_single_file(f, dialect, stats, smoke, no_audit);
        }

        if (json_output) {
            print_json_report(target_path, stats);
        } else {
            print_text_report(target_path, stats);
        }

        const bool any_failed =
            stats.files_failed > 0u ||
            stats.ap2_failed > 0u ||
            stats.bsi_failed > 0u ||
            stats.ge2d_failed > 0u ||
            stats.tdxt_failed > 0u ||
            stats.tex_canvases_failed > 0u ||
            stats.stage_failed > 0u;
        return any_failed ? 1 : 0;
    }

    print_usage();
    return 2;
}
