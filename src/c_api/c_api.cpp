#include "libafp/c_api.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "libafp/libafp.hpp"

namespace libafp_c_detail {

static_assert(static_cast<int>(afp::ErrorCode::Ok) == AFP_STATUS_OK);
static_assert(static_cast<int>(afp::ErrorCode::InvalidArgument) == AFP_STATUS_INVALID_ARGUMENT);
static_assert(static_cast<int>(afp::ErrorCode::UnexpectedEof) == AFP_STATUS_UNEXPECTED_EOF);
static_assert(static_cast<int>(afp::ErrorCode::UnsupportedFormat) == AFP_STATUS_UNSUPPORTED_FORMAT);
static_assert(static_cast<int>(afp::ErrorCode::UnsupportedDialect) == AFP_STATUS_UNSUPPORTED_DIALECT);
static_assert(static_cast<int>(afp::ErrorCode::CorruptData) == AFP_STATUS_CORRUPT_DATA);
static_assert(static_cast<int>(afp::ErrorCode::VmFault) == AFP_STATUS_VM_FAULT);
static_assert(static_cast<int>(afp::ErrorCode::NotImplemented) == AFP_STATUS_NOT_IMPLEMENTED);

static_assert(static_cast<int>(afp::format::ContainerKind::Unknown) == AFP_CONTAINER_UNKNOWN);
static_assert(static_cast<int>(afp::format::ContainerKind::IfsArchive) == AFP_CONTAINER_IFS);
static_assert(static_cast<int>(afp::format::ContainerKind::AfpPackage) == AFP_CONTAINER_AFP);
static_assert(static_cast<int>(afp::format::ContainerKind::Ap2Stream) == AFP_CONTAINER_AP2);
static_assert(static_cast<int>(afp::format::ContainerKind::Txp2Texture) == AFP_CONTAINER_TXP2);
static_assert(static_cast<int>(afp::format::ContainerKind::TdxtTexture) == AFP_CONTAINER_TDXT);
static_assert(static_cast<int>(afp::format::ContainerKind::Ge2dGeometry) == AFP_CONTAINER_GE2D);
static_assert(static_cast<int>(afp::format::ContainerKind::PmanTable) == AFP_CONTAINER_PMAN);
static_assert(static_cast<int>(afp::format::ContainerKind::KbinXml) == AFP_CONTAINER_KBIN);
static_assert(static_cast<int>(afp::format::ContainerKind::BsiScript) == AFP_CONTAINER_BSI);

static_assert(afp::kVersionString.data()[afp::kVersionString.size()] == '\0');

[[nodiscard]] AfpStatus map_error(afp::ErrorCode code) noexcept {
    switch (code) {
        case afp::ErrorCode::Ok: return AFP_STATUS_OK;
        case afp::ErrorCode::InvalidArgument: return AFP_STATUS_INVALID_ARGUMENT;
        case afp::ErrorCode::UnexpectedEof: return AFP_STATUS_UNEXPECTED_EOF;
        case afp::ErrorCode::UnsupportedFormat: return AFP_STATUS_UNSUPPORTED_FORMAT;
        case afp::ErrorCode::UnsupportedDialect: return AFP_STATUS_UNSUPPORTED_DIALECT;
        case afp::ErrorCode::CorruptData: return AFP_STATUS_CORRUPT_DATA;
        case afp::ErrorCode::VmFault: return AFP_STATUS_VM_FAULT;
        case afp::ErrorCode::NotImplemented: return AFP_STATUS_NOT_IMPLEMENTED;
    }
    return AFP_STATUS_INTERNAL_ERROR;
}

template <typename Fn>
[[nodiscard]] AfpStatus guard(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (const std::bad_alloc&) {
        return AFP_STATUS_OUT_OF_MEMORY;
    } catch (...) {
        return AFP_STATUS_INTERNAL_ERROR;
    }
}

[[nodiscard]] afp::format::ByteSpan as_bytes(const uint8_t* data, size_t size) noexcept {
    return afp::format::ByteSpan{reinterpret_cast<const std::byte*>(data), size};
}

class CallbackHost final : public afp::host::HostInterface {
public:
    AfpHostCallbacks callbacks{};

    void on_log(int level, std::string_view message) override {
        if (callbacks.on_log == nullptr) return;
        const std::string text(message);
        invoke([&] { callbacks.on_log(callbacks.user_data, level, text.c_str()); });
    }

    void on_sound(std::string_view sound_name) override {
        if (callbacks.on_sound == nullptr) return;
        const std::string text(sound_name);
        invoke([&] { callbacks.on_sound(callbacks.user_data, text.c_str()); });
    }

    void on_event(std::string_view event_name, std::string_view payload) override {
        if (callbacks.on_event == nullptr) return;
        const std::string name(event_name);
        const std::string body(payload);
        invoke([&] { callbacks.on_event(callbacks.user_data, name.c_str(), body.c_str()); });
    }

private:
    template <typename Fn>
    static void invoke(Fn&& fn) noexcept {
        try {
            fn();
        } catch (...) {

        }
    }
};

[[nodiscard]] bool dialect_from_preset(const AfpDialectPreset& preset, afp::Dialect& out) noexcept {
    // A C caller can supply a value outside the C++ enum's range.
    std::underlying_type_t<AfpDialectPreset> raw_preset{};
    std::memcpy(&raw_preset, &preset, sizeof(raw_preset));
    switch (raw_preset) {
        case AFP_DIALECT_AP2_MODERN: out = afp::Dialect::ap2_modern(); return true;
        case AFP_DIALECT_AP2_LEGACY: out = afp::Dialect::ap2_legacy(); return true;
        case AFP_DIALECT_SWF_SCREEN: out = afp::Dialect::swf_screen(); return true;
        case AFP_DIALECT_PES_COMPAT: out = afp::Dialect::pes_compat(); return true;
        case AFP_DIALECT_ABC_MODERN: out = afp::Dialect::abc_modern(); return true;
    }
    return false;
}

}

struct AfpMovie {
    afp::stage::LoadedMovie::Ptr movie;
};

struct AfpIfs {
    afp::format::IfsArchive archive;
};

struct AfpStage {

    std::unique_ptr<libafp_c_detail::CallbackHost> host;
    std::unique_ptr<afp::stage::Stage> stage;
};

namespace libafp_c_detail {

[[nodiscard]] afp::stage::ClipInstance* validated_clip(const AfpStage* stage, AfpClipHandle handle) noexcept {
    if (stage == nullptr || stage->stage == nullptr) return nullptr;
    return stage->stage->clip(afp::stage::ClipHandle{handle});
}

[[nodiscard]] AfpStatus parse_movie_handle(
    const uint8_t* ap2_data, size_t ap2_size,
    const uint8_t* bsi_data, size_t bsi_size,
    const afp::Dialect& dialect,
    AfpMovie** out_movie) {
    if (out_movie == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
    *out_movie = nullptr;
    if (ap2_data == nullptr || ap2_size == 0u) return AFP_STATUS_INVALID_ARGUMENT;
    if (bsi_size != 0u && bsi_data == nullptr) return AFP_STATUS_INVALID_ARGUMENT;

    afp::format::ByteSpan bsi_span;
    if (bsi_size != 0u) bsi_span = as_bytes(bsi_data, bsi_size);

    auto result = afp::stage::LoadedMovie::parse(
        as_bytes(ap2_data, ap2_size), bsi_span, dialect);
    if (!result.ok()) return map_error(result.error.code);

    auto movie = std::make_unique<AfpMovie>();
    movie->movie = std::move(*result.value);
    *out_movie = movie.release();
    return AFP_STATUS_OK;
}

}

extern "C" {

LIBAFP_C_API const char* afp_c_version_string(void) {
    return afp::kVersionString.data();
}

LIBAFP_C_API void afp_c_version_numbers(int* major, int* minor, int* patch) {
    if (major != nullptr) *major = afp::kVersionMajor;
    if (minor != nullptr) *minor = afp::kVersionMinor;
    if (patch != nullptr) *patch = afp::kVersionPatch;
}

LIBAFP_C_API AfpContainerKind afp_c_probe_container(const uint8_t* data, size_t size) {
    if (data == nullptr || size == 0u) return AFP_CONTAINER_UNKNOWN;
    const afp::format::ContainerProbe probe =
        afp::format::probe_container(libafp_c_detail::as_bytes(data, size));
    return static_cast<AfpContainerKind>(probe.kind);
}

LIBAFP_C_API AfpStatus afp_c_movie_parse(
    const uint8_t* ap2_data, size_t ap2_size,
    const uint8_t* bsi_data, size_t bsi_size,
    AfpMovie** out_movie) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        return libafp_c_detail::parse_movie_handle(
            ap2_data, ap2_size, bsi_data, bsi_size, afp::Dialect{}, out_movie);
    });
}

LIBAFP_C_API AfpStatus afp_c_movie_load_ap2(
    const uint8_t* ap2_data, size_t ap2_size,
    const uint8_t* bsi_data, size_t bsi_size,
    AfpDialectPreset preset,
    AfpMovie** out_movie) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        afp::Dialect dialect;
        if (!libafp_c_detail::dialect_from_preset(preset, dialect)) {
            if (out_movie != nullptr) *out_movie = nullptr;
            return AFP_STATUS_INVALID_ARGUMENT;
        }
        return libafp_c_detail::parse_movie_handle(
            ap2_data, ap2_size, bsi_data, bsi_size, dialect, out_movie);
    });
}

LIBAFP_C_API void afp_c_movie_destroy(AfpMovie* movie) {
    delete movie;
}

LIBAFP_C_API AfpStatus afp_c_ifs_parse(const uint8_t* data, size_t size, AfpIfs** out_ifs) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (out_ifs == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        *out_ifs = nullptr;
        if (data == nullptr || size == 0u) return AFP_STATUS_INVALID_ARGUMENT;

        afp::Result<afp::format::IfsArchive> result =
            afp::format::parse_ifs(libafp_c_detail::as_bytes(data, size));
        if (!result.ok()) return libafp_c_detail::map_error(result.error.code);

        auto ifs = std::make_unique<AfpIfs>();
        ifs->archive = std::move(*result.value);
        *out_ifs = ifs.release();
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API size_t afp_c_ifs_entry_count(const AfpIfs* ifs) {
    return ifs != nullptr ? ifs->archive.entries.size() : 0u;
}

LIBAFP_C_API void afp_c_ifs_destroy(AfpIfs* ifs) {
    delete ifs;
}

LIBAFP_C_API AfpStatus afp_c_stage_create(
    AfpDialectPreset preset, const AfpHostCallbacks* callbacks, AfpStage** out_stage) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (out_stage == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        *out_stage = nullptr;

        afp::Dialect dialect;
        if (!libafp_c_detail::dialect_from_preset(preset, dialect)) {
            return AFP_STATUS_INVALID_ARGUMENT;
        }

        auto stage = std::make_unique<AfpStage>();
        if (callbacks != nullptr) {
            stage->host = std::make_unique<libafp_c_detail::CallbackHost>();
            stage->host->callbacks = *callbacks;
        }
        stage->stage = std::make_unique<afp::stage::Stage>(dialect, stage->host.get());
        *out_stage = stage.release();
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_create_from_movie(
    AfpDialectPreset preset, const AfpHostCallbacks* callbacks,
    const AfpMovie* movie, AfpStage** out_stage) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (out_stage == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        *out_stage = nullptr;
        if (movie == nullptr) return AFP_STATUS_INVALID_ARGUMENT;

        afp::Dialect dialect;
        if (!libafp_c_detail::dialect_from_preset(preset, dialect)) {
            return AFP_STATUS_INVALID_ARGUMENT;
        }

        auto stage = std::make_unique<AfpStage>();
        if (callbacks != nullptr) {
            stage->host = std::make_unique<libafp_c_detail::CallbackHost>();
            stage->host->callbacks = *callbacks;
        }
        stage->stage = std::make_unique<afp::stage::Stage>(dialect, stage->host.get());
        if (!stage->stage->load(movie->movie)) return AFP_STATUS_INTERNAL_ERROR;
        *out_stage = stage.release();
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API void afp_c_stage_destroy(AfpStage* stage) {
    delete stage;
}

LIBAFP_C_API AfpStatus afp_c_stage_load_movie(AfpStage* stage, const AfpMovie* movie) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (stage == nullptr || stage->stage == nullptr || movie == nullptr) {
            return AFP_STATUS_INVALID_ARGUMENT;
        }
        if (!stage->stage->load(movie->movie)) return AFP_STATUS_INTERNAL_ERROR;
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_reset(AfpStage* stage) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (stage == nullptr || stage->stage == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (!stage->stage->loaded()) return AFP_STATUS_NOT_LOADED;
        if (!stage->stage->reset()) return AFP_STATUS_INTERNAL_ERROR;
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_step(AfpStage* stage, float dt_seconds) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (stage == nullptr || stage->stage == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (!stage->stage->loaded()) return AFP_STATUS_NOT_LOADED;
        if (!std::isfinite(dt_seconds)) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->step(dt_seconds);
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_step_ticks(
    AfpStage* stage, int ticks, AfpStepResult* out_result) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (stage == nullptr || stage->stage == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (ticks < 0) return AFP_STATUS_INVALID_ARGUMENT;
        if (!stage->stage->loaded()) return AFP_STATUS_NOT_LOADED;
        const afp::stage::StepResult result = stage->stage->step_ticks(ticks);
        if (out_result != nullptr) {
            out_result->ticks_advanced = result.ticks_advanced;
            out_result->ticks_dropped = result.ticks_dropped;
            out_result->root_wrapped = result.root_wrapped ? 1 : 0;
            out_result->root_finished = result.root_finished ? 1 : 0;
        }
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_set_loop_root(AfpStage* stage, int loop) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (stage == nullptr || stage->stage == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->set_loop_root(loop != 0);
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_is_finished(
    const AfpStage* stage, int* out_finished) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (stage == nullptr || stage->stage == nullptr || out_finished == nullptr) {
            return AFP_STATUS_INVALID_ARGUMENT;
        }
        *out_finished = stage->stage->is_finished() ? 1 : 0;
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpClipHandle afp_c_stage_root(const AfpStage* stage) {
    if (stage == nullptr || stage->stage == nullptr) return AFP_INVALID_CLIP_HANDLE;
    return stage->stage->root().id;
}

LIBAFP_C_API AfpClipHandle afp_c_stage_find_path(const AfpStage* stage, const char* path) {
    if (stage == nullptr || stage->stage == nullptr || path == nullptr) {
        return AFP_INVALID_CLIP_HANDLE;
    }
    try {
        return stage->stage->find_path(path).id;
    } catch (...) {
        return AFP_INVALID_CLIP_HANDLE;
    }
}

LIBAFP_C_API AfpStatus afp_c_stage_play(AfpStage* stage, AfpClipHandle clip) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->play(afp::stage::ClipHandle{clip});
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_stop(AfpStage* stage, AfpClipHandle clip) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->stop(afp::stage::ClipHandle{clip});
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_goto_frame(
    AfpStage* stage, AfpClipHandle clip, int frame, int play_after) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->goto_frame(afp::stage::ClipHandle{clip}, frame, play_after != 0);
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_goto_label(
    AfpStage* stage, AfpClipHandle clip, const char* label, int play_after) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (label == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->goto_label(afp::stage::ClipHandle{clip}, label, play_after != 0);
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_seek_frame_silent(
    AfpStage* stage, AfpClipHandle clip, int frame) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->seek_frame_silent(afp::stage::ClipHandle{clip}, frame);
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_get_visible(
    const AfpStage* stage, AfpClipHandle clip, int* out_visible) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (out_visible == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        *out_visible = stage->stage->get_visible(afp::stage::ClipHandle{clip}) ? 1 : 0;
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_set_visible(AfpStage* stage, AfpClipHandle clip, int visible) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->set_visible(afp::stage::ClipHandle{clip}, visible != 0);
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_current_frame(
    const AfpStage* stage, AfpClipHandle clip, int* out_frame) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (out_frame == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        *out_frame = stage->stage->current_frame(afp::stage::ClipHandle{clip});
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_frame_count(
    const AfpStage* stage, AfpClipHandle clip, int* out_count) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (out_count == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        *out_count = stage->stage->frame_count(afp::stage::ClipHandle{clip});
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_loop_count(
    const AfpStage* stage, AfpClipHandle clip, int* out_count) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (out_count == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        *out_count = stage->stage->loop_count(afp::stage::ClipHandle{clip});
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_hit_test(
    const AfpStage* stage, AfpClipHandle clip, float x, float y, int* out_hit) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (out_hit == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        *out_hit = stage->stage->hit_test(afp::stage::ClipHandle{clip}, x, y) ? 1 : 0;
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_set_rect_mask(
    AfpStage* stage, AfpClipHandle clip, float left, float right, float top, float bottom) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (libafp_c_detail::validated_clip(stage, clip) == nullptr) return AFP_STATUS_INVALID_ARGUMENT;
        stage->stage->set_rect_mask(afp::stage::ClipHandle{clip}, left, right, top, bottom);
        return AFP_STATUS_OK;
    });
}

LIBAFP_C_API AfpStatus afp_c_stage_emit_draw_command_count(AfpStage* stage, size_t* out_count) {
    return libafp_c_detail::guard([&]() -> AfpStatus {
        if (stage == nullptr || stage->stage == nullptr || out_count == nullptr) {
            return AFP_STATUS_INVALID_ARGUMENT;
        }
        afp::render::DrawList list;
        stage->stage->emit_draw_list(list);
        *out_count = list.size();
        return AFP_STATUS_OK;
    });
}

}
