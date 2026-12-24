/* app_remote.c -- see app_remote.h. */
#include "app_int.h"
#include "app_remote.h"
#include "frdblob.h"
#include "web.h"

enum { MAX_HELD = 16 };

typedef struct { int model; size_t nodes, slots; } remote;

static struct {
    struct { int model; uint32_t id; float* v; size_t n; } held[MAX_HELD];   /* came inside a blob */
    uint32_t failed[MAX_HELD];
    int      nheld, nfailed, age;
    bool     missed;
    const uint32_t* rows;
    uint32_t nrows;
    float*   series;                          /* the rows' values in every increment of sname */
    char     sname[16];
    bool     sfailed;
} R;

static void say(const char* why) {
    for (size_t i = 0; i < G.msgs.n; i++) if (!strcmp(G.msgs.a[i].text, why)) return;
    cv_msg_add(&G.msgs, 0, false, why);
    G.show_msgs = true;
}

/* the first view's fields, until it is drawn */
static void drop_held(int model) {
    int n = 0;
    for (int i = 0; i < R.nheld; i++) {
        if (model < 0 || R.held[i].model == model) free(R.held[i].v);
        else R.held[n++] = R.held[i];
    }
    R.nheld = n;
}

/* the rows' values of field d, out of one answer that holds every increment's */
static bool row_values(int model, const cv_field_desc* d, float* out, char* why, size_t whyn) {
    size_t at = 0, total = 0;
    bool found = false;
    for (int s = 0; s < G.frd.n_steps; s++)
        for (int i = 0; i < G.frd.steps[s].nfields; i++) {
            const cv_field_desc* e = &G.frd.steps[s].fields[i];
            if (e->elnod || strcmp(e->name, d->name)) continue;
            if (e == d) { at = total; found = true; }
            total += (size_t)e->ncomp * R.nrows;
        }
    if (!found) return false;
    if (R.sfailed) { snprintf(why, whyn, "the history could not be read"); return false; }
    if (!R.series || strcmp(R.sname, d->name)) {
        char what[1024];
        int k = snprintf(what, sizeof what, "%d/series.%s", model, d->name);
        for (uint32_t j = 0; j < R.nrows; j++) k += snprintf(what + k, sizeof what - (size_t)k, ".%u", R.rows[j]);
        free(R.series);
        R.series = malloc(total * sizeof *R.series);
        snprintf(R.sname, sizeof R.sname, "%s", d->name);
        bool ok = R.series != NULL;
#if CV_OS_WEB
        ok = ok && cv_web_read(what, 0, R.series, total * sizeof *R.series, why, whyn);
#endif
        if (!ok) { free(R.series); R.series = NULL; R.sfailed = true; return false; }
    }
    for (uint32_t j = 0; j < R.nrows; j++)
        memcpy(out + (size_t)R.rows[j] * d->ncomp, R.series + at + (size_t)j * d->ncomp, (size_t)d->ncomp * sizeof *out);
    return true;
}

static void gen(void* user, const cv_field_desc* d, float* out) {
    const remote* m = user;
    const uint32_t id = (uint32_t)d->data_off;
    const size_t n = (d->elnod ? m->slots : m->nodes) * (size_t)d->ncomp;
    for (int i = 0; i < R.nheld; i++)
        if (R.held[i].model == m->model && R.held[i].id == id && R.held[i].n == n) {
            memcpy(out, R.held[i].v, n * sizeof *out);
            return;
        }
    const uint32_t key = id * 2u + (uint32_t)m->model;
    for (int i = 0; i < R.nfailed; i++)       /* not again each frame: the page waits on a read */
        if (R.failed[i] == key) { R.missed = true; return; }
    char why[200] = "a field of this model cannot be read here";
    if (R.nrows && !d->elnod && m->model == 0) {
        if (row_values(m->model, d, out, why, sizeof why)) return;
    } else {
#if CV_OS_WEB
        char what[32];
        snprintf(what, sizeof what, "%d/%u", m->model, id);
        if (cv_web_read(what, 0, out, n * sizeof *out, why, sizeof why)) return;
        for (size_t i = 0; i < n; i++) out[i] = NAN;   /* a part may have arrived */
#endif
    }
    R.missed = true;
    if (R.nfailed < MAX_HELD) R.failed[R.nfailed++] = key;
    say(why);
}

bool app_remote(const cv_frd* f) { return f->gen == gen; }

typedef struct { int model; bool ok; } inline_to;

static void inline_vals(void* user, uint32_t id, const float* vals, size_t n) {
    const inline_to* to = user;
    float* v = R.nheld < MAX_HELD ? malloc(CV_MAX(n, 1) * sizeof *v) : NULL;
    if (!v) return;                            /* it is read like the others then */
    memcpy(v, vals, n * sizeof *v);
    R.held[R.nheld].model = to->model; R.held[R.nheld].id = id; R.held[R.nheld].v = v; R.held[R.nheld].n = n;
    R.nheld++;
}

bool app_remote_load(cv_frd* f, int model, const char* data, size_t size, char* err, size_t errn) {
    drop_held(model);
    R.nfailed = 0;
    inline_to to = { model, true };
    if (!cv_frdblob_load(f, data, size, inline_vals, &to, err, errn)) return false;
    remote* m = malloc(sizeof *m);
    if (!m) { snprintf(err, errn, "out of memory"); cv_frd_free(f); return false; }
    *m = (remote){ model, f->n_nodes, cv_frd_slots(f) };
    f->gen = gen; f->gen_free = free; f->gen_user = m;
    return true;
}

void app_remote_rows(const uint32_t* nodes, uint32_t n) {
    free(R.series);
    R.series = NULL;
    R.sfailed = false;
    R.rows = nodes;
    R.nrows = n <= 64 ? n : 0;
}
void app_remote_miss_clear(void) { R.missed = false; }
bool app_remote_missed(void) { return R.missed; }
void app_remote_step_changed(void) { R.nfailed = 0; }

void app_remote_poll(void) {
    if (!R.nheld || app_busy()) { R.age = 0; return; }
    if (++R.age > 2) drop_held(-1);
}
