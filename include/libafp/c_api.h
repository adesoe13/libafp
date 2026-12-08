#ifndef LIBAFP_C_API_H
#define LIBAFP_C_API_H

#include <stddef.h>
#include <stdint.h>

#if defined(LIBAFP_C_API_STATIC)
#  define LIBAFP_C_API
#elif defined(_WIN32) || defined(__CYGWIN__)
#  if defined(LIBAFP_C_API_EXPORTS)
#    define LIBAFP_C_API __declspec(dllexport)
#  else
#    define LIBAFP_C_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define LIBAFP_C_API __attribute__((visibility("default")))
#else
#  define LIBAFP_C_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AfpMovie AfpMovie;
typedef struct AfpIfs AfpIfs;
typedef struct AfpStage AfpStage;

typedef uint64_t AfpClipHandle;
#define AFP_INVALID_CLIP_HANDLE ((AfpClipHandle)0)

typedef enum AfpStatus {
    AFP_STATUS_OK = 0,
    AFP_STATUS_INVALID_ARGUMENT = 1,
    AFP_STATUS_UNEXPECTED_EOF = 2,
    AFP_STATUS_UNSUPPORTED_FORMAT = 3,
    AFP_STATUS_UNSUPPORTED_DIALECT = 4,
    AFP_STATUS_CORRUPT_DATA = 5,
    AFP_STATUS_VM_FAULT = 6,
    AFP_STATUS_NOT_IMPLEMENTED = 7,
    AFP_STATUS_OUT_OF_MEMORY = 8,
    AFP_STATUS_NOT_LOADED = 9,
    AFP_STATUS_INTERNAL_ERROR = 10
} AfpStatus;

typedef struct AfpStepResult {
    uint64_t ticks_advanced;
    uint64_t ticks_dropped;
    int root_wrapped;
    int root_finished;
} AfpStepResult;

typedef enum AfpContainerKind {
    AFP_CONTAINER_UNKNOWN = 0,
    AFP_CONTAINER_IFS = 1,
    AFP_CONTAINER_AFP = 2,
    AFP_CONTAINER_AP2 = 3,
    AFP_CONTAINER_TXP2 = 4,
    AFP_CONTAINER_TDXT = 5,
    AFP_CONTAINER_GE2D = 6,
    AFP_CONTAINER_PMAN = 7,
    AFP_CONTAINER_KBIN = 8,
    AFP_CONTAINER_BSI = 9
} AfpContainerKind;

typedef enum AfpDialectPreset {
    AFP_DIALECT_AP2_MODERN = 0,
    AFP_DIALECT_AP2_LEGACY = 1,
    AFP_DIALECT_SWF_SCREEN = 2,
    AFP_DIALECT_PES_COMPAT = 3,
    AFP_DIALECT_ABC_MODERN = 4
} AfpDialectPreset;

typedef struct AfpHostCallbacks {
    void* user_data;

    void (*on_log)(void* user_data, int level, const char* message);

    void (*on_sound)(void* user_data, const char* sound_name);

    void (*on_event)(void* user_data, const char* event_name, const char* payload);
} AfpHostCallbacks;

LIBAFP_C_API const char* afp_c_version_string(void);

LIBAFP_C_API void afp_c_version_numbers(int* major, int* minor, int* patch);

LIBAFP_C_API AfpContainerKind afp_c_probe_container(const uint8_t* data, size_t size);

LIBAFP_C_API AfpStatus afp_c_movie_parse(
    const uint8_t* ap2_data, size_t ap2_size,
    const uint8_t* bsi_data, size_t bsi_size,
    AfpMovie** out_movie);

LIBAFP_C_API AfpStatus afp_c_movie_load_ap2(
    const uint8_t* ap2_data, size_t ap2_size,
    const uint8_t* bsi_data, size_t bsi_size,
    AfpDialectPreset preset,
    AfpMovie** out_movie);

LIBAFP_C_API void afp_c_movie_destroy(AfpMovie* movie);

LIBAFP_C_API AfpStatus afp_c_ifs_parse(const uint8_t* data, size_t size, AfpIfs** out_ifs);

LIBAFP_C_API size_t afp_c_ifs_entry_count(const AfpIfs* ifs);
LIBAFP_C_API void afp_c_ifs_destroy(AfpIfs* ifs);

LIBAFP_C_API AfpStatus afp_c_stage_create(
    AfpDialectPreset preset, const AfpHostCallbacks* callbacks, AfpStage** out_stage);

LIBAFP_C_API AfpStatus afp_c_stage_create_from_movie(
    AfpDialectPreset preset, const AfpHostCallbacks* callbacks,
    const AfpMovie* movie, AfpStage** out_stage);

LIBAFP_C_API void afp_c_stage_destroy(AfpStage* stage);

LIBAFP_C_API AfpStatus afp_c_stage_load_movie(AfpStage* stage, const AfpMovie* movie);

LIBAFP_C_API AfpStatus afp_c_stage_reset(AfpStage* stage);

LIBAFP_C_API AfpStatus afp_c_stage_step(AfpStage* stage, float dt_seconds);

LIBAFP_C_API AfpStatus afp_c_stage_step_ticks(
    AfpStage* stage, int ticks, AfpStepResult* out_result);

LIBAFP_C_API AfpStatus afp_c_stage_set_loop_root(AfpStage* stage, int loop);

LIBAFP_C_API AfpStatus afp_c_stage_is_finished(
    const AfpStage* stage, int* out_finished);

LIBAFP_C_API AfpClipHandle afp_c_stage_root(const AfpStage* stage);

LIBAFP_C_API AfpClipHandle afp_c_stage_find_path(const AfpStage* stage, const char* path);

LIBAFP_C_API AfpStatus afp_c_stage_play(AfpStage* stage, AfpClipHandle clip);
LIBAFP_C_API AfpStatus afp_c_stage_stop(AfpStage* stage, AfpClipHandle clip);
LIBAFP_C_API AfpStatus afp_c_stage_goto_frame(
    AfpStage* stage, AfpClipHandle clip, int frame, int play_after);
LIBAFP_C_API AfpStatus afp_c_stage_goto_label(
    AfpStage* stage, AfpClipHandle clip, const char* label, int play_after);

LIBAFP_C_API AfpStatus afp_c_stage_seek_frame_silent(
    AfpStage* stage, AfpClipHandle clip, int frame);

LIBAFP_C_API AfpStatus afp_c_stage_get_visible(
    const AfpStage* stage, AfpClipHandle clip, int* out_visible);
LIBAFP_C_API AfpStatus afp_c_stage_set_visible(
    AfpStage* stage, AfpClipHandle clip, int visible);
LIBAFP_C_API AfpStatus afp_c_stage_current_frame(
    const AfpStage* stage, AfpClipHandle clip, int* out_frame);
LIBAFP_C_API AfpStatus afp_c_stage_frame_count(
    const AfpStage* stage, AfpClipHandle clip, int* out_count);
LIBAFP_C_API AfpStatus afp_c_stage_loop_count(
    const AfpStage* stage, AfpClipHandle clip, int* out_count);

LIBAFP_C_API AfpStatus afp_c_stage_hit_test(
    const AfpStage* stage, AfpClipHandle clip, float x, float y, int* out_hit);

LIBAFP_C_API AfpStatus afp_c_stage_set_rect_mask(
    AfpStage* stage, AfpClipHandle clip, float left, float right, float top, float bottom);

LIBAFP_C_API AfpStatus afp_c_stage_emit_draw_command_count(AfpStage* stage, size_t* out_count);

#ifdef __cplusplus
}
#endif

#endif
