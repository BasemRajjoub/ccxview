/* prof.c -- the optional frame profiler (prof.h). Off unless asked; see docs/build.md. */
#include "prof.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int cv_prof_on;
static double acc[CV_PF_N];
static const char* const names[CV_PF_N] = {
    "total", "anim", "play", "ui", "setup", "labels", "shadow", "depth", "floor", "draw", "snk", "commit",
    "idle", "nav", "pset", "setpos", "disp", "field", "decode", "normals", "shape_blend", "shape_follow",
    "interp_field", "blend_fill", "tchanged", "deckhl", "dbcontact", "cdisp", "cd_build", "cd_draw",
    "cd_search", "cd_proj"
};
static int scenario;
static int frames_limit;
static bool started;
static unsigned long drawn, skips;

void cv_prof_add(int slot, double dt) { if (slot >= 0 && slot < CV_PF_N) acc[slot] += dt; }

void cv_prof_enable(void) { cv_prof_on = 1; }

int cv_prof_scenario_bits(const char* list) {
    int m = 0;
    if (!list) return 0;
    char t[128];
    snprintf(t, sizeof t, "%s", list);
    for (char* w = strtok(t, ", "); w; w = strtok(NULL, ", ")) {
        if (!strcmp(w, "anim")) m |= CV_PF_SC_ANIM;
        else if (!strcmp(w, "play")) m |= CV_PF_SC_PLAY;
        else if (!strcmp(w, "playd")) m |= CV_PF_SC_PLAYD;
        else if (!strcmp(w, "nav")) m |= CV_PF_SC_NAV;
    }
    return m;
}

void cv_prof_scenario(const char* list) { scenario |= cv_prof_scenario_bits(list); }
void cv_prof_set_frames(int n) { frames_limit = n > 0 ? n : 0; }
int  cv_prof_scenario_mask(void) { return scenario; }
int  cv_prof_frame_limit(void) { return frames_limit; }

void cv_prof_init(void) {
    char b[256];
    if (cv_has_env("CCXVIEW_PROF")) cv_prof_on = 1;
    const char* s = cv_getenv("CCXVIEW_PROF_SCENARIO", b, sizeof b);
    if (s) { cv_prof_on = 1; cv_prof_scenario(s); }
    const char* f = cv_getenv("CCXVIEW_PROF_FRAMES", b, sizeof b);
    if (f && atoi(f) > 0) { cv_prof_on = 1; if (!frames_limit) cv_prof_set_frames(atoi(f)); }
}

void cv_prof_start(void) { started = true; }

void cv_prof_skip(void) {
    if (!cv_prof_on) return;
    skips++;
    memset(acc, 0, sizeof acc);             /* the skipped frame's work is not counted in the next line */
}

bool cv_prof_frame(double step_t, int step, double pos) {
    if (!cv_prof_on) return false;
    if (!started) { memset(acc, 0, sizeof acc); skips = 0; return false; }   /* loading/settling frames: not profiled */
    unsigned long n = ++drawn;
    fprintf(stderr, "@PF %lu %.4f skips=%lu stt=%.4f stp=%d st=%g", n, cv_now(), skips, step_t, step, pos);
    for (int k = 0; k < CV_PF_N; k++) fprintf(stderr, " %s=%.3f", names[k], acc[k] * 1e3);
    fprintf(stderr, "\n");
    fflush(stderr);
    memset(acc, 0, sizeof acc);
    skips = 0;
    return frames_limit > 0 && (int)drawn >= frames_limit;
}
