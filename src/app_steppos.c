/* app_steppos.c -- the step bar's positions with the optional t = 0 (steppos.h):
   the UI, keys, play and the step export move by position, the rest by increment. */
#include "app_int.h"
#include "app_remote.h"
#include "steppos.h"

/* static runs only: a mode shape or a steady-state response has no unloaded "before" */
bool app_t0_ok(void) {
    if (!G.loaded || G.frd.n_steps < 1) return false;
    const cv_step* st = &G.frd.steps[0];
    bool harm = false;
    for (int f = 0; f < st->nfields; f++) if (!strcmp(st->fields[f].name, "DISPI")) harm = true;
    return cv_steppos_has_t0(G.t0_frame || G.t0_session, st->modal, harm);
}

int app_step_count(void) { return cv_steppos_count(app_t0_ok(), G.frd.n_steps); }

int app_step_pos(void) { return cv_steppos_of(app_t0_ok(), G.at_t0, G.step); }

void app_set_pos(int pos) {
    int s; bool z;
    cv_steppos_decode(app_t0_ok(), G.frd.n_steps, pos, &s, &z);
    app_set_step_t0(s, z);
}

/* between two increments (smooth steps) "back" goes to the one just before, not the one before that */
void app_play_toggle(void) {
    if (!G.playing && app_remote_refuse("play")) return;
    G.playing = !G.playing;
    G.last_tick = 0;
    if (G.playing && G.play_mode == 2 && app_step_count() > 1 && app_step_pos() == app_step_count() - 1) app_set_pos(0);
}

void app_step_by(int d) { app_set_pos(app_step_pos() + d + (G.step_t > 0 && d < 0 ? 1 : 0)); }

/* the setting was switched (or a model loaded): leave t = 0 when it is gone */
void app_t0_changed(void) {
    G.t0_session = false;                  /* the setting decides from here on */
    if (!G.loaded) { G.at_t0 = false; return; }
    if (G.at_t0 || G.t0_frame) app_set_step_t0(G.step, G.at_t0);
}
