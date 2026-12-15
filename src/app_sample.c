/* app_sample.c -- the built-in samples in the program (sample.h): opened by their path,
   sample:gears:z1=20, through the same loader as a file (app_load.c); G.sample_spec holds
   that path while one is on screen, and G.path a plain name ("gears.sample") that
   exports and titles are named after. No sidecar, not in the recent files. */
#include "app_int.h"
#include "sample.h"

void app_sample_open(const cv_sample* s, const double* p) {
    char path[CV_SAMPLE_SPEC];
    if (!s || !s->build) return;
    double def[CV_SAMPLE_PARAMS];
    for (int i = 0; !p && i < CV_SAMPLE_PARAMS; i++) def[i] = s->par[i].def;
    cv_sample_path(s, p ? p : def, path, sizeof path);
    app_open(path);
}

/* worker thread: the model a sample path names, as if read from a .frd and its .inp */
bool app_sample_load(cv_job* j) {
    if (!cv_sample_build(j->path, &j->frd_out, &j->deck, j->err, sizeof j->err)) return false;
    snprintf(j->deck_path, sizeof j->deck_path, "%s", j->path);
    j->has_deck = j->ok = true;
    return true;
}

/* The contact overlay (G.cel_show) would cover a sample's colours: it starts hidden there and
   comes back with the next file. Switched on by hand it stays on. */
static bool contact_hid, from_sample;

static void contact_hide(bool was_on) {
    if (was_on || !G.cel_show) return;
    G.cel_show = false;
    contact_hid = true;
}

bool app_sample_contact_saved(void) { return G.cel_show || contact_hid; }

/* apply_load: remember what it is */
void app_sample_set(const char* path) {
    bool was_on = from_sample && G.cel_show;
    if (contact_hid) G.cel_show = true;
    contact_hid = false;
    double p[CV_SAMPLE_PARAMS];
    char err[200];
    const cv_sample* s = cv_sample_is(path) ? cv_sample_parse(path, p, err, sizeof err) : NULL;
    from_sample = false;
    G.sample_spec[0] = 0;
    if (!s) return;
    from_sample = true;
    contact_hide(was_on);
    snprintf(G.sample_spec, sizeof G.sample_spec, "%s", path);
    snprintf(G.path, sizeof G.path, "%s.sample", s->id);
}

const cv_sample* app_sample_shown(double* p) {
    char err[200];
    return G.sample_spec[0] ? cv_sample_parse(G.sample_spec, p, err, sizeof err) : NULL;
}

/* what a sample opens on: its field and component, its last increment or the first and playing.
   The command line (--field, --step ...) comes after and wins. */
void app_sample_start(void) {
    double p[CV_SAMPLE_PARAMS];
    const cv_sample* s = app_sample_shown(p);
    if (!s || !G.frd.n_steps) return;
    bool quiet = O.shot_path || O.ui_test || O.export_anim;
    G.step = s->play && !quiet ? 0 : G.frd.n_steps - 1;
    const cv_step* st = &G.frd.steps[G.step];
    for (int i = 0; s->field && i < st->nfields; i++) {
        if (strcmp(st->fields[i].name, s->field)) continue;
        cv_scalar_opt o[CV_MAX_OPTS];
        int n = cv_field_options(&st->fields[i], o, CV_MAX_OPTS);
        snprintf(G.field_name, sizeof G.field_name, "%s", s->field);
        G.comp = o[0].comp;
        for (int k = 0; s->comp && k < n; k++) if (!strcmp(o[k].label, s->comp)) G.comp = o[k].comp;
        break;
    }
    G.playing = s->play && !quiet && G.frd.n_steps > 1;
}

/* drawn as deformed, not exaggerated */
bool app_sample_true_scale(void) {
    double p[CV_SAMPLE_PARAMS];
    const cv_sample* s = app_sample_shown(p);
    return s && s->true_scale;
}
