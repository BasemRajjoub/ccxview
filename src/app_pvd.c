/* app_pvd.c -- "Export all steps for ParaView" as a job of the main loop: one increment (or
   a few within a frame's time budget) per frame, so the window keeps drawing, shows a
   progress box and can cancel. The writer is export_vtu.c's cv_pvd_*; no threads. */
#include "app_int.h"
#include "app_remote.h"
#include "export_vtu.h"
#include "web.h"

static cv_pvd g_pvd;
static bool g_run;
static bool g_hold;                      /* tests: stand still so the box can be looked at */
static char g_full[1100];                /* the .pvd to be */

static void say(void) {
    G.note_t = cv_now();
    cv_msg_add(&G.msgs, 0, false, G.note);
}

bool app_pvd_running(void) { return g_run; }
void app_pvd_hold(bool on) { g_hold = on; }

bool app_pvd_progress(int* done, int* total, const char** file) {
    if (!g_run) return false;
    *done = g_pvd.done; *total = g_pvd.total; *file = g_pvd.file[0] ? g_pvd.file : g_pvd.name;
    return true;
}

/* the browser build hands each increment's files on at once: they would fill its memory */
static void parts(void) {
    char dir[sizeof g_full];
    snprintf(dir, sizeof dir, "%.*s", (int)strlen(g_full) - 4, g_full);   /* <name>.pvd: the folder <name> */
    CV_EXPORT_PART(dir);
}

/* one increment; false: done, or a served model's field could not be read (then nothing is kept) */
static bool step_on(void) {
    app_remote_miss_clear();
    if (g_pvd.done >= g_pvd.total || !cv_pvd_step(&g_pvd, &G.frd, G.vis)) return false;
    if (app_remote_missed()) {
        cv_pvd_abort(&g_pvd);
        g_run = false;
        snprintf(G.note, sizeof G.note, "export failed: a field could not be read");
        say();
        return false;
    }
    parts();
    return true;
}

static void finish(void) {
    uint64_t bytes = g_pvd.bytes;
    int n = cv_pvd_finish(&g_pvd);
    g_run = false;
    if (n >= 0) snprintf(G.note, sizeof G.note, "saved %s (%d increments, %.1f MB)", g_full, n, (double)bytes / 1048576.0);
    else snprintf(G.note, sizeof G.note, "could not write %s", g_full);
    say();
    if (n >= 0) CV_EXPORTED_BESIDE(g_full);
}

/* each frame: write increments until about 30 ms are used */
void app_pvd_tick(void) {
    if (!g_run || g_hold) return;
    double t0 = cv_now();
    do {
        if (!step_on()) { if (g_run) finish(); return; }
    } while (cv_now() - t0 < 0.03);
    app_wake();
}

void app_pvd_cancel(void) {
    if (!g_run) return;
    cv_pvd_abort(&g_pvd);                /* what was written goes: no half a series left behind */
    g_run = false;
    snprintf(G.note, sizeof G.note, "export cancelled");
    say();
}

/* headless: all of it now */
void app_pvd_finish_now(void) {
    while (g_run)
        if (!step_on() && g_run) finish();
}

/* <model>_paraview/ and <model>_paraview.pvd beside the model: all nodal fields of each
   increment, visible elements only */
bool app_export_pvd(void) {
    if (!G.loaded || g_run) return false;
    char dir[1024], name[256];
    snprintf(dir, sizeof dir, "%s", G.path);
    char* sep = cv_last_sep(dir);
    snprintf(name, sizeof name, "%s", sep ? sep + 1 : dir);
    if (sep) *sep = 0; else snprintf(dir, sizeof dir, ".");
    char* dot = strrchr(name, '.');
    if (dot) *dot = 0;
    size_t k = strlen(name);
    snprintf(name + k, sizeof name - k, "_paraview");
    snprintf(g_full, sizeof g_full, "%s%c%s.pvd", dir, cv_path_sep(), name);
    if (!cv_pvd_begin(&g_pvd, dir, name, &G.frd)) {
        snprintf(G.note, sizeof G.note, "could not write %s", g_full);
        say();
        return false;
    }
    g_run = true;
    app_wake();
    return true;
}
