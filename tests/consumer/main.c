#include "libafp/c_api.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    if (strcmp(afp_c_version_string(), "0.1.0") != 0) {
        fprintf(stderr, "consumer_c: version string mismatch\n");
        return 1;
    }
    int major = -1;
    int minor = -1;
    int patch = -1;
    afp_c_version_numbers(&major, &minor, &patch);
    if (major != 0 || minor != 1 || patch != 0) {
        fprintf(stderr, "consumer_c: version numbers mismatch\n");
        return 1;
    }

    AfpStage* stage = NULL;
    if (afp_c_stage_create(AFP_DIALECT_AP2_MODERN, NULL, &stage) != AFP_STATUS_OK) {
        fprintf(stderr, "consumer_c: stage create failed\n");
        return 1;
    }
    if (afp_c_stage_root(stage) != AFP_INVALID_CLIP_HANDLE) {
        fprintf(stderr, "consumer_c: unloaded stage must have no root\n");
        afp_c_stage_destroy(stage);
        return 1;
    }

    AfpStepResult step;
    if (afp_c_stage_step_ticks(stage, 0, &step) != AFP_STATUS_NOT_LOADED) {
        fprintf(stderr, "consumer_c: step_ticks on unloaded stage mismatch\n");
        afp_c_stage_destroy(stage);
        return 1;
    }
    int finished = -1;
    if (afp_c_stage_is_finished(stage, &finished) != AFP_STATUS_OK || finished != 0) {
        fprintf(stderr, "consumer_c: is_finished mismatch\n");
        afp_c_stage_destroy(stage);
        return 1;
    }
    if (afp_c_stage_set_loop_root(stage, 0) != AFP_STATUS_OK) {
        fprintf(stderr, "consumer_c: set_loop_root failed\n");
        afp_c_stage_destroy(stage);
        return 1;
    }
    if (afp_c_stage_reset(stage) != AFP_STATUS_NOT_LOADED) {
        fprintf(stderr, "consumer_c: reset on unloaded stage mismatch\n");
        afp_c_stage_destroy(stage);
        return 1;
    }
    if (afp_c_stage_seek_frame_silent(stage, AFP_INVALID_CLIP_HANDLE, 0) !=
        AFP_STATUS_INVALID_ARGUMENT) {
        fprintf(stderr, "consumer_c: seek_frame_silent handle validation mismatch\n");
        afp_c_stage_destroy(stage);
        return 1;
    }
    AfpMovie* movie = NULL;
    if (afp_c_movie_load_ap2(NULL, 0, NULL, 0, AFP_DIALECT_AP2_MODERN, &movie) !=
            AFP_STATUS_INVALID_ARGUMENT ||
        movie != NULL) {
        fprintf(stderr, "consumer_c: movie_load validation mismatch\n");
        afp_c_stage_destroy(stage);
        return 1;
    }
    afp_c_stage_destroy(stage);

    printf("consumer_c OK (libafp %s)\n", afp_c_version_string());
    return 0;
}
