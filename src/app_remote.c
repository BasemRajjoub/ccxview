/* app_remote.c -- see app_remote.h. */
#include "app_int.h"
#include "app_remote.h"
#include "frdblob.h"
#include "web.h"

enum { MAX_PENDING = 8, MAX_HELD = 16 };

static struct {
    struct { uint32_t id; float* v; size_t n; } held[MAX_HELD];   /* arrived, not yet taken */
    uint32_t pend[MAX_PENDING], failed[MAX_HELD];
    int      nheld, npend, nfailed;
    bool     missed, dirty, t0;
    int      step;                            /* deferred increment + 1, 0 none */
} R;

static int held(uint32_t id) {
    for (int i = 0; i < R.nheld; i++) if (R.held[i].id == id) return i;
    return -1;
}

static void drop_held(void) {
    for (int i = 0; i < R.nheld; i++) free(R.held[i].v);
    R.nheld = 0;
}

static bool in(const uint32_t* a, int n, uint32_t id) {
    for (int i = 0; i < n; i++) if (a[i] == id) return true;
    return false;
}

static void gen(void* user, const cv_field_desc* d, float* out) {
    const uint32_t id = (uint32_t)d->data_off;
    const int i = held(id);
    if (i >= 0 && R.held[i].n == cv_frdblob_floats(&G.frd, d)) memcpy(out, R.held[i].v, R.held[i].n * sizeof *out);
    else app_remote_want(id);
}

bool app_remote(void) { return G.frd.gen == gen; }

void app_remote_arrived(uint32_t id, float* vals, size_t nfloats) {
    for (int i = 0; i < R.npend; i++)
        if (R.pend[i] == id) { R.pend[i] = R.pend[--R.npend]; R.dirty = true; break; }
    if (R.nheld < MAX_HELD && held(id) < 0) {
        R.held[R.nheld].id = id; R.held[R.nheld].v = vals; R.held[R.nheld].n = nfloats;
        R.nheld++;
    } else free(vals);
}

/* values that came inside the blob: held like arrived ones, but nothing to refresh for */
static void inline_vals(void* user, uint32_t id, const float* vals, size_t n) {
    float* v = malloc(CV_MAX(n, 1) * sizeof *v);
    if (!v) return;
    memcpy(v, vals, n * sizeof *v);
    app_remote_arrived(id, v, n);
}

bool app_remote_load(cv_frd* f, const char* data, size_t size, char* err, size_t errn) {
    drop_held();
    memset(&R, 0, sizeof R);
    if (!cv_frdblob_load(f, data, size, inline_vals, NULL, err, errn)) return false;
    f->gen = gen;
    return true;
}

void app_remote_miss_clear(void) { R.missed = false; }
bool app_remote_missed(void) { return R.missed; }

bool app_remote_want(uint32_t id) {
    if (held(id) >= 0) return true;
    R.missed = true;
    if (in(R.pend, R.npend, id) || in(R.failed, R.nfailed, id)) return false;
    if (R.npend == MAX_PENDING) { app_remote_refuse("this needs many increments at once"); return false; }
    R.pend[R.npend++] = id;
#if CV_OS_WEB
    cv_web_want(id);
#endif
    return false;
}

void app_remote_defer(int step, bool t_zero) { R.step = step + 1; R.t0 = t_zero; }
void app_remote_step_changed(void) { R.nfailed = 0; }

void app_remote_failed(uint32_t id, const char* why) {
    for (int i = 0; i < R.npend; i++)
        if (R.pend[i] == id) { R.pend[i] = R.pend[--R.npend]; break; }
    if (R.nfailed < MAX_HELD) R.failed[R.nfailed++] = id;
    R.step = 0;
    cv_msg_add(&G.msgs, 0, false, why);
    G.show_msgs = true;
}

void app_remote_poll(void) {
    if (!app_remote() || app_busy() || R.npend) return;
    if (R.dirty) {
        R.dirty = false;
        const int step = R.step ? R.step - 1 : G.step;
        const bool t0 = R.step ? R.t0 : G.at_t0;
        R.step = 0;
        app_set_step_t0(step, t0);
    }
    if (!R.npend) drop_held();                /* what the refresh used is in the caches */
}

bool app_remote_refuse(const char* what) {
    if (!app_remote()) return false;
    char t[300];
    snprintf(t, sizeof t, "%s: not in the tab for a model this large; use the native ccxview", what);
    for (size_t i = 0; i < G.msgs.n; i++) if (!strcmp(G.msgs.a[i].text, t)) { G.show_msgs = true; return true; }
    cv_msg_add(&G.msgs, 0, false, t);
    G.show_msgs = true;
    return true;
}
