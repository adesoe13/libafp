#include "libafp/c_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            ++g_failures;                                                 \
        }                                                                 \
    } while (0)

typedef struct {
    uint8_t* data;
    size_t size;
    size_t cap;
} Bytes;

static void bytes_init(Bytes* b) {
    b->data = NULL;
    b->size = 0;
    b->cap = 0;
}

static void bytes_free(Bytes* b) {
    free(b->data);
    bytes_init(b);
}

static void bytes_reserve(Bytes* b, size_t extra) {
    if (b->size + extra <= b->cap) return;
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->size + extra) cap *= 2;
    uint8_t* p = (uint8_t*)realloc(b->data, cap);
    if (p == NULL) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    b->data = p;
    b->cap = cap;
}

static void bytes_u8(Bytes* b, uint8_t v) {
    bytes_reserve(b, 1);
    b->data[b->size++] = v;
}

static void bytes_raw(Bytes* b, const void* p, size_t n) {
    bytes_reserve(b, n);
    memcpy(b->data + b->size, p, n);
    b->size += n;
}

static void bytes_u16le(Bytes* b, uint16_t v) {
    bytes_u8(b, (uint8_t)(v & 0xFFu));
    bytes_u8(b, (uint8_t)((v >> 8) & 0xFFu));
}

static void bytes_u32le(Bytes* b, uint32_t v) {
    bytes_u8(b, (uint8_t)(v & 0xFFu));
    bytes_u8(b, (uint8_t)((v >> 8) & 0xFFu));
    bytes_u8(b, (uint8_t)((v >> 16) & 0xFFu));
    bytes_u8(b, (uint8_t)((v >> 24) & 0xFFu));
}

static void bytes_u16be(Bytes* b, uint16_t v) {
    bytes_u8(b, (uint8_t)((v >> 8) & 0xFFu));
    bytes_u8(b, (uint8_t)(v & 0xFFu));
}

static void bytes_u32be(Bytes* b, uint32_t v) {
    bytes_u8(b, (uint8_t)((v >> 24) & 0xFFu));
    bytes_u8(b, (uint8_t)((v >> 16) & 0xFFu));
    bytes_u8(b, (uint8_t)((v >> 8) & 0xFFu));
    bytes_u8(b, (uint8_t)(v & 0xFFu));
}

static void bytes_align4(Bytes* b) {
    while ((b->size & 3u) != 0u) bytes_u8(b, 0);
}

static void build_main_movie(Bytes* out) {
    static const uint8_t strtab[28] = {
        0, 0, 0, 0,
        'h', 'e', 'r', 'o', 0, 0, 0, 0,
        'l', 'e', 'a', 'f', 0, 0, 0, 0,
        'e', 'n', 'd', 0, 0, 0, 0, 0
    };

    Bytes blk;
    bytes_init(&blk);
    bytes_u16le(&blk, 0x4u);
    bytes_u16le(&blk, 1u);
    bytes_u32le(&blk, 2u);
    bytes_u32le(&blk, 2u);
    bytes_u32le(&blk, 24u);
    bytes_u32le(&blk, 28u);
    bytes_u32le(&blk, 36u);
    bytes_u16le(&blk, 1u);
    bytes_u16le(&blk, 20u);
    bytes_u32le(&blk, (2u << 20) | 0u);
    bytes_u32le(&blk, (0u << 20) | 2u);

    bytes_u32le(&blk, (0x84u << 22) | 4u);
    bytes_u16le(&blk, 0u);
    bytes_u16le(&blk, 5u);

    bytes_u32le(&blk, (0x7Fu << 22) | 12u);
    bytes_u32le(&blk, 0x22u);
    bytes_u16le(&blk, 1u);
    bytes_u16le(&blk, 0u);
    bytes_u16le(&blk, 5u);
    bytes_u16le(&blk, 12u);
    bytes_align4(&blk);

    const uint32_t strtab_off = 56u;
    const uint32_t root_off = strtab_off + (uint32_t)sizeof(strtab);
    const uint32_t total = root_off + (uint32_t)blk.size;

    bytes_init(out);
    bytes_u8(out, 10u);
    bytes_u8(out, (uint8_t)('2' | 0x80));
    bytes_u8(out, (uint8_t)('P' | 0x80));
    bytes_u8(out, (uint8_t)('A' | 0x80));
    bytes_u32le(out, total);
    bytes_u16le(out, 0x200u);
    bytes_u16le(out, 4u);
    bytes_u32le(out, 0x2u);
    bytes_u16le(out, 0u);
    bytes_u16le(out, 1280u);
    bytes_u16le(out, 0u);
    bytes_u16le(out, 720u);
    bytes_u32le(out, 10u * 1024u);
    bytes_u32le(out, 0u);
    bytes_u16le(out, 0u);
    bytes_u16le(out, 0u);
    bytes_u32le(out, root_off);
    bytes_u32le(out, 0u);
    bytes_u32le(out, 0u);
    bytes_u32le(out, strtab_off);
    bytes_u32le(out, (uint32_t)sizeof(strtab));
    bytes_raw(out, strtab, sizeof(strtab));
    bytes_raw(out, blk.data, blk.size);
    bytes_free(&blk);
}

static void build_callback_movie(Bytes* out) {
    static const uint8_t bytecode[11] = {
        0xFFu, 0x00u,
        0x43u, 0x01u,
        0x07u, 0x00u, 0x00u, 0x00u, 0x2Au,
        0x14u,
        0x00u
    };

    Bytes blk;
    bytes_init(&blk);
    bytes_u16le(&blk, 0u);
    bytes_u16le(&blk, 0u);
    bytes_u32le(&blk, 1u);
    bytes_u32le(&blk, 1u);
    bytes_u32le(&blk, 24u);
    bytes_u32le(&blk, 24u);
    bytes_u32le(&blk, 28u);
    bytes_u32le(&blk, (1u << 20) | 0u);
    bytes_u32le(&blk, (0x7Au << 22) | (uint32_t)sizeof(bytecode));
    bytes_raw(&blk, bytecode, sizeof(bytecode));
    bytes_align4(&blk);

    const uint32_t strtab_off = 56u;
    const uint32_t root_off = strtab_off + 4u;
    const uint32_t total = root_off + (uint32_t)blk.size;

    bytes_init(out);
    bytes_u8(out, 10u);
    bytes_u8(out, (uint8_t)('2' | 0x80));
    bytes_u8(out, (uint8_t)('P' | 0x80));
    bytes_u8(out, (uint8_t)('A' | 0x80));
    bytes_u32le(out, total);
    bytes_u16le(out, 0x200u);
    bytes_u16le(out, 0u);
    bytes_u32le(out, 0x2u);
    bytes_u16le(out, 0u);
    bytes_u16le(out, 1280u);
    bytes_u16le(out, 0u);
    bytes_u16le(out, 720u);
    bytes_u32le(out, 60u * 1024u);
    bytes_u32le(out, 0u);
    bytes_u16le(out, 0u);
    bytes_u16le(out, 0u);
    bytes_u32le(out, root_off);
    bytes_u32le(out, 0u);
    bytes_u32le(out, 0u);
    bytes_u32le(out, strtab_off);
    bytes_u32le(out, 4u);
    bytes_u32le(out, 0u);
    bytes_raw(out, blk.data, blk.size);
    bytes_free(&blk);
}

static void build_ifs(Bytes* out) {
    static const char manifest[] =
        "<imgfs><afp><clip __type=\"3s32\">0 4 0</clip></afp></imgfs>";
    static const char payload[4] = { 't', 'e', 's', 't' };
    const uint32_t manifest_len = (uint32_t)(sizeof(manifest) - 1u);
    const uint32_t data_index = 20u + manifest_len;

    bytes_init(out);
    bytes_u32be(out, 0x6CAD8F89u);
    bytes_u16be(out, 1u);
    bytes_u16be(out, 0xFFFEu);
    bytes_u32be(out, 0u);
    bytes_u32be(out, manifest_len);
    bytes_u32be(out, data_index);
    bytes_raw(out, manifest, manifest_len);
    bytes_raw(out, payload, sizeof(payload));
}

typedef struct {
    int log_count;
    int sound_count;
    int event_count;
    char last_event[64];
    char last_payload[64];
} HostCounters;

static void test_on_log(void* user_data, int level, const char* message) {
    HostCounters* c = (HostCounters*)user_data;
    (void)level;
    (void)message;
    if (c != NULL) c->log_count++;
}

static void test_on_sound(void* user_data, const char* sound_name) {
    HostCounters* c = (HostCounters*)user_data;
    (void)sound_name;
    if (c != NULL) c->sound_count++;
}

static void test_on_event(void* user_data, const char* event_name, const char* payload) {
    HostCounters* c = (HostCounters*)user_data;
    if (c == NULL) return;
    c->event_count++;
    snprintf(c->last_event, sizeof(c->last_event), "%s", event_name ? event_name : "");
    snprintf(c->last_payload, sizeof(c->last_payload), "%s", payload ? payload : "");
}

static void test_version(void) {
    CHECK(strcmp(afp_c_version_string(), "0.1.0") == 0);
    int major = -1;
    int minor = -1;
    int patch = -1;
    afp_c_version_numbers(&major, &minor, &patch);
    CHECK(major == 0);
    CHECK(minor == 1);
    CHECK(patch == 0);
    afp_c_version_numbers(NULL, NULL, NULL);
}

static void test_probe_and_parsers(void) {
    Bytes movie;
    Bytes ifs;
    build_main_movie(&movie);
    build_ifs(&ifs);

    CHECK(afp_c_probe_container(NULL, 0) == AFP_CONTAINER_UNKNOWN);
    CHECK(afp_c_probe_container(movie.data, movie.size) == AFP_CONTAINER_AP2);
    CHECK(afp_c_probe_container(ifs.data, ifs.size) == AFP_CONTAINER_IFS);
    const uint8_t junk[4] = { 1u, 2u, 3u, 4u };
    CHECK(afp_c_probe_container(junk, sizeof(junk)) == AFP_CONTAINER_UNKNOWN);

    AfpMovie* m = NULL;
    CHECK(afp_c_movie_parse(NULL, 0, NULL, 0, &m) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_movie_parse(movie.data, movie.size, NULL, 0, NULL) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_movie_parse(junk, sizeof(junk), NULL, 0, &m) != AFP_STATUS_OK);
    CHECK(m == NULL);
    CHECK(afp_c_movie_parse(movie.data, 10u, NULL, 0, &m) != AFP_STATUS_OK);
    CHECK(m == NULL);
    CHECK(afp_c_movie_parse(movie.data, movie.size, NULL, 0, &m) == AFP_STATUS_OK);
    CHECK(m != NULL);
    afp_c_movie_destroy(m);
    afp_c_movie_destroy(NULL);

    AfpIfs* archive = NULL;
    CHECK(afp_c_ifs_parse(NULL, 0, &archive) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_ifs_parse(junk, sizeof(junk), &archive) != AFP_STATUS_OK);
    CHECK(archive == NULL);
    CHECK(afp_c_ifs_parse(ifs.data, ifs.size, &archive) == AFP_STATUS_OK);
    CHECK(archive != NULL);
    CHECK(afp_c_ifs_entry_count(archive) == 1u);
    CHECK(afp_c_ifs_entry_count(NULL) == 0u);
    afp_c_ifs_destroy(archive);
    afp_c_ifs_destroy(NULL);

    bytes_free(&movie);
    bytes_free(&ifs);
}

static void test_stage_control(void) {
    Bytes movie;
    build_main_movie(&movie);
    AfpMovie* m = NULL;
    CHECK(afp_c_movie_parse(movie.data, movie.size, NULL, 0, &m) == AFP_STATUS_OK);

    AfpStage* stage = NULL;
    CHECK(afp_c_stage_create(AFP_DIALECT_AP2_MODERN, NULL, &stage) == AFP_STATUS_OK);
    CHECK(stage != NULL);

    AfpStage* bad = NULL;
    CHECK(afp_c_stage_create((AfpDialectPreset)999, NULL, &bad) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(bad == NULL);
    CHECK(afp_c_stage_create(AFP_DIALECT_AP2_MODERN, NULL, NULL) == AFP_STATUS_INVALID_ARGUMENT);

    CHECK(afp_c_stage_root(stage) == AFP_INVALID_CLIP_HANDLE);
    CHECK(afp_c_stage_step(stage, 0.1f) == AFP_STATUS_NOT_LOADED);
    CHECK(afp_c_stage_load_movie(stage, NULL) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_load_movie(NULL, m) == AFP_STATUS_INVALID_ARGUMENT);

    CHECK(afp_c_stage_load_movie(stage, m) == AFP_STATUS_OK);
    const AfpClipHandle root = afp_c_stage_root(stage);
    CHECK(root != AFP_INVALID_CLIP_HANDLE);
    CHECK(afp_c_stage_find_path(stage, "") == root);
    CHECK(afp_c_stage_find_path(stage, NULL) == AFP_INVALID_CLIP_HANDLE);
    const AfpClipHandle leaf = afp_c_stage_find_path(stage, "leaf");
    CHECK(leaf != AFP_INVALID_CLIP_HANDLE);
    CHECK(afp_c_stage_find_path(stage, "missing") == AFP_INVALID_CLIP_HANDLE);

    int n = -1;
    CHECK(afp_c_stage_frame_count(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 2);
    CHECK(afp_c_stage_current_frame(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 0);
    CHECK(afp_c_stage_loop_count(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 0);

    CHECK(afp_c_stage_step(stage, 0.1f) == AFP_STATUS_OK);
    CHECK(afp_c_stage_current_frame(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 1);
    CHECK(afp_c_stage_step(stage, 0.1f) == AFP_STATUS_OK);
    CHECK(afp_c_stage_current_frame(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 0);
    CHECK(afp_c_stage_loop_count(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 1);

    CHECK(afp_c_stage_stop(stage, root) == AFP_STATUS_OK);
    CHECK(afp_c_stage_step(stage, 0.1f) == AFP_STATUS_OK);
    CHECK(afp_c_stage_current_frame(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 0);
    CHECK(afp_c_stage_play(stage, root) == AFP_STATUS_OK);
    CHECK(afp_c_stage_step(stage, 0.1f) == AFP_STATUS_OK);
    CHECK(afp_c_stage_current_frame(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 1);

    CHECK(afp_c_stage_goto_frame(stage, root, 0, 0) == AFP_STATUS_OK);
    CHECK(afp_c_stage_current_frame(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 0);
    CHECK(afp_c_stage_goto_label(stage, root, "end", 0) == AFP_STATUS_OK);
    CHECK(afp_c_stage_current_frame(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 1);
    CHECK(afp_c_stage_goto_label(stage, root, "no_such_label", 0) == AFP_STATUS_OK);
    CHECK(afp_c_stage_current_frame(stage, root, &n) == AFP_STATUS_OK);
    CHECK(n == 1);
    CHECK(afp_c_stage_goto_label(stage, root, NULL, 0) == AFP_STATUS_INVALID_ARGUMENT);

    int visible = -1;
    CHECK(afp_c_stage_get_visible(stage, leaf, &visible) == AFP_STATUS_OK);
    CHECK(visible == 1);
    CHECK(afp_c_stage_set_visible(stage, leaf, 0) == AFP_STATUS_OK);
    CHECK(afp_c_stage_get_visible(stage, leaf, &visible) == AFP_STATUS_OK);
    CHECK(visible == 0);
    CHECK(afp_c_stage_set_visible(stage, leaf, 1) == AFP_STATUS_OK);

    int hit = -1;
    CHECK(afp_c_stage_hit_test(stage, leaf, 50.0f, 50.0f, &hit) == AFP_STATUS_OK);
    CHECK(hit == 0);
    CHECK(afp_c_stage_set_rect_mask(stage, leaf, 0.0f, 100.0f, 0.0f, 100.0f) == AFP_STATUS_OK);
    CHECK(afp_c_stage_hit_test(stage, leaf, 50.0f, 50.0f, &hit) == AFP_STATUS_OK);
    CHECK(hit == 1);
    CHECK(afp_c_stage_hit_test(stage, leaf, 200.0f, 200.0f, &hit) == AFP_STATUS_OK);
    CHECK(hit == 0);

    size_t draw_count = 0;
    CHECK(afp_c_stage_emit_draw_command_count(stage, &draw_count) == AFP_STATUS_OK);
    CHECK(draw_count > 0u);
    CHECK(afp_c_stage_emit_draw_command_count(stage, NULL) == AFP_STATUS_INVALID_ARGUMENT);

    const AfpClipHandle bogus = (AfpClipHandle)0xDEADu;
    CHECK(afp_c_stage_play(stage, bogus) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_stop(stage, bogus) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_goto_frame(stage, bogus, 0, 0) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_get_visible(stage, bogus, &visible) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_set_visible(stage, bogus, 1) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_current_frame(stage, bogus, &n) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_frame_count(stage, bogus, &n) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_loop_count(stage, bogus, &n) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_hit_test(stage, bogus, 0.0f, 0.0f, &hit) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_set_rect_mask(stage, bogus, 0.0f, 1.0f, 0.0f, 1.0f) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_play(NULL, root) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_step(NULL, 0.1f) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_root(NULL) == AFP_INVALID_CLIP_HANDLE);
    CHECK(afp_c_stage_find_path(NULL, "") == AFP_INVALID_CLIP_HANDLE);
    CHECK(afp_c_stage_emit_draw_command_count(NULL, &draw_count) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_get_visible(stage, leaf, NULL) == AFP_STATUS_INVALID_ARGUMENT);

    afp_c_stage_destroy(stage);
    afp_c_stage_destroy(NULL);
    afp_c_movie_destroy(m);
    bytes_free(&movie);
}

static void test_shared_movie_and_deterministic_control(void) {
    Bytes movie;
    build_main_movie(&movie);

    AfpMovie* shared = NULL;
    CHECK(afp_c_movie_load_ap2(
              movie.data, movie.size, NULL, 0, AFP_DIALECT_AP2_MODERN, &shared) == AFP_STATUS_OK);
    CHECK(shared != NULL);
    AfpMovie* rejected = shared;
    CHECK(afp_c_movie_load_ap2(
              movie.data, movie.size, NULL, 0, (AfpDialectPreset)999, &rejected) ==
          AFP_STATUS_INVALID_ARGUMENT);
    CHECK(rejected == NULL);
    CHECK(afp_c_movie_load_ap2(NULL, 0, NULL, 0, AFP_DIALECT_AP2_MODERN, &rejected) ==
          AFP_STATUS_INVALID_ARGUMENT);
    CHECK(rejected == NULL);

    AfpStage* a = NULL;
    AfpStage* b = NULL;
    CHECK(afp_c_stage_create_from_movie(AFP_DIALECT_AP2_MODERN, NULL, shared, &a) ==
          AFP_STATUS_OK);
    CHECK(a != NULL);
    CHECK(afp_c_stage_create_from_movie(AFP_DIALECT_AP2_MODERN, NULL, NULL, &b) ==
          AFP_STATUS_INVALID_ARGUMENT);
    CHECK(b == NULL);
    CHECK(afp_c_stage_create(AFP_DIALECT_AP2_MODERN, NULL, &b) == AFP_STATUS_OK);
    CHECK(afp_c_stage_load_movie(b, shared) == AFP_STATUS_OK);

    const AfpClipHandle root_a = afp_c_stage_root(a);
    const AfpClipHandle root_b = afp_c_stage_root(b);
    CHECK(root_a != AFP_INVALID_CLIP_HANDLE);
    CHECK(root_b != AFP_INVALID_CLIP_HANDLE);

    int finished = -1;
    CHECK(afp_c_stage_is_finished(a, &finished) == AFP_STATUS_OK);
    CHECK(finished == 0);
    CHECK(afp_c_stage_set_loop_root(a, 0) == AFP_STATUS_OK);
    CHECK(afp_c_stage_reset(a) == AFP_STATUS_OK);

    AfpStepResult result;
    memset(&result, 0xFF, sizeof(result));
    CHECK(afp_c_stage_step_ticks(a, 1, &result) == AFP_STATUS_OK);
    CHECK(result.ticks_advanced == 1u);
    CHECK(result.ticks_dropped == 0u);
    CHECK(result.root_wrapped == 0);
    CHECK(result.root_finished == 0);

    int frame = -1;
    CHECK(afp_c_stage_current_frame(a, root_a, &frame) == AFP_STATUS_OK);
    CHECK(frame == 1);
    CHECK(afp_c_stage_step_ticks(a, 1, &result) == AFP_STATUS_OK);
    CHECK(result.ticks_advanced == 1u);
    CHECK(result.root_finished == 1);
    CHECK(afp_c_stage_is_finished(a, &finished) == AFP_STATUS_OK);
    CHECK(finished == 1);
    CHECK(afp_c_stage_step_ticks(a, 5, &result) == AFP_STATUS_OK);
    CHECK(result.ticks_advanced == 0u);
    CHECK(result.root_finished == 1);

    CHECK(afp_c_stage_current_frame(b, root_b, &frame) == AFP_STATUS_OK);
    CHECK(frame == 0);

    CHECK(afp_c_stage_set_loop_root(a, 1) == AFP_STATUS_OK);
    CHECK(afp_c_stage_is_finished(a, &finished) == AFP_STATUS_OK);
    CHECK(finished == 0);

    CHECK(afp_c_stage_seek_frame_silent(a, root_a, 1) == AFP_STATUS_OK);
    CHECK(afp_c_stage_current_frame(a, root_a, &frame) == AFP_STATUS_OK);
    CHECK(frame == 1);
    CHECK(afp_c_stage_seek_frame_silent(a, AFP_INVALID_CLIP_HANDLE, 0) ==
          AFP_STATUS_INVALID_ARGUMENT);

    CHECK(afp_c_stage_step_ticks(a, -1, &result) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_step_ticks(NULL, 1, &result) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_step_ticks(a, 1, NULL) == AFP_STATUS_OK);
    CHECK(afp_c_stage_is_finished(a, NULL) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_is_finished(NULL, &finished) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_set_loop_root(NULL, 0) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_reset(NULL) == AFP_STATUS_INVALID_ARGUMENT);
    CHECK(afp_c_stage_reset(b) == AFP_STATUS_OK);

    afp_c_stage_destroy(a);
    afp_c_stage_destroy(b);
    afp_c_movie_destroy(shared);
    bytes_free(&movie);
}

static void test_host_callbacks(void) {
    Bytes movie;
    build_callback_movie(&movie);
    AfpMovie* m = NULL;
    CHECK(afp_c_movie_parse(movie.data, movie.size, NULL, 0, &m) == AFP_STATUS_OK);

    HostCounters counters;
    memset(&counters, 0, sizeof(counters));

    AfpHostCallbacks callbacks;
    memset(&callbacks, 0, sizeof(callbacks));
    callbacks.user_data = &counters;
    callbacks.on_log = test_on_log;
    callbacks.on_sound = test_on_sound;
    callbacks.on_event = test_on_event;

    AfpStage* stage = NULL;
    CHECK(afp_c_stage_create(AFP_DIALECT_AP2_LEGACY, &callbacks, &stage) == AFP_STATUS_OK);

    CHECK(afp_c_stage_load_movie(stage, m) == AFP_STATUS_OK);
    CHECK(counters.event_count >= 1);
    CHECK(counters.log_count >= 1);
    CHECK(strcmp(counters.last_event, "trace") == 0);
    CHECK(strcmp(counters.last_payload, "42") == 0);

    afp_c_stage_destroy(stage);
    afp_c_movie_destroy(m);
    bytes_free(&movie);
}

int main(void) {
    test_version();
    test_probe_and_parsers();
    test_stage_control();
    test_shared_movie_and_deterministic_control();
    test_host_callbacks();

    if (g_failures != 0) {
        printf("libafp.c_api: %d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("libafp.c_api: all checks passed (C11, version %s)\n", afp_c_version_string());
    return 0;
}
