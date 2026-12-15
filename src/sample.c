/* sample.c -- the built-in samples: the list, their paths, the mesh builder they
   share, and the result as a cv_frd whose fields are computed on demand. */
#include "sample.h"
#include "os.h"
#include <math.h>
#include <stdarg.h>

extern const cv_sample cv_sample_plate, cv_sample_gears, cv_sample_flange, cv_sample_turbine, cv_sample_crush,
                       cv_sample_debond, cv_sample_wing, cv_sample_bridge, cv_sample_lattice;
static const cv_sample* const SAMPLES[] = {
    &cv_sample_gears, &cv_sample_turbine, &cv_sample_flange, &cv_sample_crush, &cv_sample_debond,
    &cv_sample_wing, &cv_sample_bridge, &cv_sample_plate, &cv_sample_lattice,
};

int cv_sample_count(void) { return (int)CV_COUNT(SAMPLES); }
const cv_sample* cv_sample_at(int i) { return i >= 0 && i < cv_sample_count() ? SAMPLES[i] : NULL; }
const cv_sample* cv_sample_find(const char* id) {
    for (int i = 0; i < cv_sample_count(); i++) if (!strcmp(SAMPLES[i]->id, id)) return SAMPLES[i];
    return NULL;
}
int cv_sample_npar(const cv_sample* s) {
    int n = 0;
    while (n < CV_SAMPLE_PARAMS && s->par[n].key) n++;
    return n;
}

/* ---- paths ------------------------------------------------------------------------ */

#define PREFIX "sample:"
bool cv_sample_is(const char* path) { return !strncmp(path, PREFIX, sizeof PREFIX - 1); }

const cv_sample* cv_sample_parse(const char* path, double p[CV_SAMPLE_PARAMS], char* err, size_t n) {
    if (!cv_sample_is(path)) { snprintf(err, n, "not a sample: %s", path); return NULL; }
    char t[CV_SAMPLE_SPEC];
    snprintf(t, sizeof t, "%s", path + sizeof PREFIX - 1);
    char* c = strchr(t, ':');
    if (c) *c++ = 0;
    const cv_sample* s = cv_sample_find(t);
    if (!s) {
        int k = snprintf(err, n, "no sample \"%s\"; there are:", t);
        for (int i = 0; i < cv_sample_count() && k > 0 && (size_t)k < n; i++) k += snprintf(err + k, n - (size_t)k, " %s", SAMPLES[i]->id);
        return NULL;
    }
    int np = cv_sample_npar(s);
    for (int i = 0; i < CV_SAMPLE_PARAMS; i++) p[i] = i < np ? s->par[i].def : 0;
    while (c && *c) {
        char* next = strchr(c, ',');
        if (next) *next++ = 0;
        char* eq = strchr(c, '=');
        char* end = NULL;
        if (eq) *eq++ = 0;
        double v = eq ? strtod(eq, &end) : 0;
        int i = 0;
        while (i < np && strcmp(s->par[i].key, c)) i++;
        if (i == np || !eq || end == eq || *end || v != v) {
            snprintf(err, n, "sample %s: %s \"%s\"", s->id, i == np ? "no parameter" : "no number given for", c);
            return NULL;
        }
        v = CV_MAX(s->par[i].lo, CV_MIN(s->par[i].hi, v));
        p[i] = s->par[i].step == 1 ? floor(v + 0.5) : v;
        c = next;
    }
    return s;
}

void cv_sample_path(const cv_sample* s, const double* p, char* out, size_t n) {
    int k = snprintf(out, n, PREFIX "%s", s->id);
    char sep = ':';
    for (int i = 0; i < cv_sample_npar(s); i++) {
        if (fabs(p[i] - s->par[i].def) < 1e-9 * (1 + fabs(s->par[i].def)) || k < 0 || (size_t)k >= n) continue;
        k += snprintf(out + k, n - (size_t)k, "%c%s=%.6g", sep, s->par[i].key, p[i]);
        sep = ',';
    }
}

/* ---- the builder ------------------------------------------------------------------- */

#define PUSH(v, x) do { if (!cv_push(v, x)) b->oom = true; } while (0)

uint32_t cv_sb_node(cv_sb* b, double x, double y, double z, const float q[4], int tag) {
    static const float zero[4];
    if (!q) q = zero;
    if (b->oom || !cv_reserve(b->vxyz, b->vxyz.n + 3) || !cv_reserve(b->q, b->q.n + 4) || !cv_reserve(b->tag, b->tag.n + 1)) { b->oom = true; return 0; }
    float* o = b->vxyz.a + b->vxyz.n;
    o[0] = (float)x; o[1] = (float)y; o[2] = (float)z;
    memcpy(b->q.a + b->q.n, q, 4 * sizeof(float));
    b->vxyz.n += 3; b->q.n += 4;
    b->tag.a[b->tag.n++] = (uint16_t)tag;
    return b->n_nodes++;
}

uint32_t cv_sb_elem(cv_sb* b, int type, const uint32_t* c, int mat, int grp) {
    int nn = cv_frd_type_nodes(type);
    if (b->oom || !nn || !cv_reserve(b->conn, b->conn.n + (size_t)nn)) { b->oom = true; return 0; }
    PUSH(b->eoff, (uint32_t)b->conn.n);
    PUSH(b->etype, (uint8_t)type);
    PUSH(b->emat, (uint16_t)mat);
    PUSH(b->egrp, (uint16_t)grp);
    memcpy(b->conn.a + b->conn.n, c, (size_t)nn * sizeof *c);
    b->conn.n += (size_t)nn;
    return (uint32_t)b->etype.n - 1;
}

cv_sb_blk cv_sb_block(cv_sb* b, int nu, int nv, int nw, cv_sb_map map, void* ctx, int tag, int mat, int grp) {
    cv_sb_blk k = { b->n_nodes, (uint32_t)b->etype.n, nu, nv, nw, false };
    for (int l = 0; l <= nw; l++)
        for (int j = 0; j <= nv; j++)
            for (int i = 0; i <= nu; i++) {
                double x[3] = { 0, 0, 0 };
                float q[4] = { 0, 0, 0, 0 };
                map(ctx, (double)i / nu, (double)j / nv, (double)l / nw, x, q);
                cv_sb_node(b, x[0], x[1], x[2], q, tag);
            }
    if (b->oom) return k;
    /* which way round: the middle element's volume */
    {
        int i = nu / 2, j = nv / 2, l = nw / 2;
        const float* a = b->vxyz.a + 3 * (size_t)cv_sb_at(&k, i, j, l);
        const float* f[3] = { b->vxyz.a + 3 * (size_t)cv_sb_at(&k, i + 1, j, l), b->vxyz.a + 3 * (size_t)cv_sb_at(&k, i, j + 1, l), b->vxyz.a + 3 * (size_t)cv_sb_at(&k, i, j, l + 1) };
        double d[3][3];
        for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) d[r][c] = (double)f[r][c] - a[c];
        k.flipped = d[0][0] * (d[1][1] * d[2][2] - d[1][2] * d[2][1]) - d[0][1] * (d[1][0] * d[2][2] - d[1][2] * d[2][0])
                  + d[0][2] * (d[1][0] * d[2][1] - d[1][1] * d[2][0]) < 0;
    }
    for (int l = 0; l < nw; l++)
        for (int j = 0; j < nv; j++)
            for (int i = 0; i < nu; i++) {
                int lo = l + k.flipped, hi = l + !k.flipped;
                uint32_t c[8] = { cv_sb_at(&k, i, j, lo), cv_sb_at(&k, i + 1, j, lo), cv_sb_at(&k, i + 1, j + 1, lo), cv_sb_at(&k, i, j + 1, lo),
                                  cv_sb_at(&k, i, j, hi), cv_sb_at(&k, i + 1, j, hi), cv_sb_at(&k, i + 1, j + 1, hi), cv_sb_at(&k, i, j + 1, hi) };
                cv_sb_elem(b, 1, c, mat, grp);
            }
    return k;
}

static uint64_t cell_key(int64_t x, int64_t y, int64_t z, uint32_t tag) {
    uint64_t h = (uint64_t)x * 0x9E3779B97F4A7C15ull ^ (uint64_t)y * 0xC2B2AE3D27D4EB4Full ^ (uint64_t)z * 0x165667B19E3779F9ull ^ (uint64_t)tag << 40;
    h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull;
    return h ^ h >> 32;
}

bool cv_sb_weld(cv_sb* b, double tol) {
    if (b->oom) return false;
    uint32_t n = b->n_nodes;
    if (!n || !(tol > 0)) return true;
    size_t cap = 1;
    while (cap < (size_t)n * 2) cap *= 2;
    uint32_t* head = malloc(cap * sizeof *head);          /* cell -> the last kept node in it */
    uint32_t* next = malloc((size_t)n * sizeof *next);
    uint32_t* to = malloc((size_t)n * sizeof *to);
    if (!head || !next || !to) { free(head); free(next); free(to); b->oom = true; return false; }
    memset(head, 0xFF, cap * sizeof *head);
    double cell = 4 * tol, tol2 = tol * tol;
    uint32_t w = 0;
    for (uint32_t i = 0; i < n; i++) {
        const float* p = b->vxyz.a + 3 * (size_t)i;
        uint16_t tag = b->tag.a[i];
        int64_t lo[3], hi[3];                              /* the cells within tol: mostly one */
        for (int k = 0; k < 3; k++) { lo[k] = (int64_t)floor((p[k] - tol) / cell); hi[k] = (int64_t)floor((p[k] + tol) / cell); }
        uint32_t hit = UINT32_MAX;
        for (int64_t x = lo[0]; x <= hi[0] && hit == UINT32_MAX; x++)
            for (int64_t y = lo[1]; y <= hi[1] && hit == UINT32_MAX; y++)
                for (int64_t z = lo[2]; z <= hi[2] && hit == UINT32_MAX; z++)
                    for (uint32_t m = head[cell_key(x, y, z, tag) & (cap - 1)]; m != UINT32_MAX; m = next[m]) {
                        const float* r = b->vxyz.a + 3 * (size_t)m;
                        double dx = r[0] - p[0], dy = r[1] - p[1], dz = r[2] - p[2];
                        if (b->tag.a[m] == tag && dx * dx + dy * dy + dz * dz <= tol2) { hit = m; break; }
                    }
        if (hit != UINT32_MAX) { to[i] = hit; continue; }
        memmove(b->vxyz.a + 3 * (size_t)w, p, 3 * sizeof(float));
        memmove(b->q.a + 4 * (size_t)w, b->q.a + 4 * (size_t)i, 4 * sizeof(float));
        b->tag.a[w] = tag;
        const float* r = b->vxyz.a + 3 * (size_t)w;
        size_t h = cell_key((int64_t)floor(r[0] / cell), (int64_t)floor(r[1] / cell), (int64_t)floor(r[2] / cell), tag) & (cap - 1);
        next[w] = head[h]; head[h] = w;
        to[i] = w++;
    }
    b->n_nodes = w;
    b->vxyz.n = 3 * (size_t)w; b->q.n = 4 * (size_t)w; b->tag.n = w;
    for (size_t i = 0; i < b->conn.n; i++) b->conn.a[i] = to[b->conn.a[i]];
    for (size_t s = 0; s < b->sets.n; s++)
        if (b->sets.a[s].kind == 0) for (size_t i = 0; i < b->sets.a[s].ids.n; i++) b->sets.a[s].ids.a[i] = to[b->sets.a[s].ids.a[i]];
    free(head); free(next); free(to);
    return true;
}

static cv_sb_set* set_get(cv_sb* b, const char* name, int kind) {
    for (size_t i = 0; i < b->sets.n; i++) if (b->sets.a[i].kind == kind && !strcmp(b->sets.a[i].name, name)) return &b->sets.a[i];
    cv_sb_set s = { .kind = kind };
    snprintf(s.name, sizeof s.name, "%s", name);
    if (!cv_push(b->sets, s)) { b->oom = true; return NULL; }
    return &b->sets.a[b->sets.n - 1];
}
void cv_sb_nset(cv_sb* b, const char* name, uint32_t node) {
    cv_sb_set* s = set_get(b, name, 0);
    if (s) PUSH(s->ids, node);
}
void cv_sb_elset(cv_sb* b, const char* name, uint32_t e0, uint32_t n) {
    cv_sb_set* s = set_get(b, name, 1);
    for (uint32_t i = 0; s && i < n; i++) PUSH(s->ids, e0 + i);
}
void cv_sb_surface_elem(cv_sb* b, const char* name, uint32_t e, int face) {
    cv_sb_set* s = set_get(b, name, 2);
    if (s) { PUSH(s->ids, e); PUSH(s->face, (uint8_t)face); }
}

void cv_sb_nset_face(cv_sb* b, const char* name, const cv_sb_blk* k, int face) {
    int lo[3] = { 0, 0, 0 }, hi[3] = { k->nu, k->nv, k->nw }, a = face / 2;
    if (face & 1) lo[a] = hi[a]; else hi[a] = lo[a];
    for (int l = lo[2]; l <= hi[2]; l++) for (int j = lo[1]; j <= hi[1]; j++) for (int i = lo[0]; i <= hi[0]; i++)
        cv_sb_nset(b, name, cv_sb_at(k, i, j, l));
}
void cv_sb_surface(cv_sb* b, const char* name, const cv_sb_blk* k, int face) {
    /* S1 1234 (bottom), S2 5678 (top), S3 1562 (v min), S4 2673 (u max), S5 3784 (v max), S6 4851 (u min) */
    static const uint8_t ccx[6] = { 6, 4, 3, 5, 1, 2 };
    int s = ccx[face], lo[3] = { 0, 0, 0 }, hi[3] = { k->nu, k->nv, k->nw }, a = face / 2;
    if (k->flipped && face >= CV_SB_WMIN) s = 3 - s;
    if (face & 1) lo[a] = hi[a] - 1; else hi[a] = lo[a] + 1;
    for (int l = lo[2]; l < hi[2]; l++) for (int j = lo[1]; j < hi[1]; j++) for (int i = lo[0]; i < hi[0]; i++)
        cv_sb_surface_elem(b, name, cv_sb_elem_at(k, i, j, l), s);
}

int cv_sb_step(cv_sb* b, int step, int inc, double time, int mode) {
    cv_step s = { .step = step, .inc = inc, .time = (float)time, .modal = mode > 0, .mode = mode, .ictype = mode > 0 ? 2 : 0 };
    PUSH(b->steps, s);
    return (int)b->steps.n - 1;
}

void cv_sb_field(cv_sb* b, const char* name, const char* comps) {
    if (b->oom || !b->steps.n) return;
    int si = (int)b->steps.n - 1;
    cv_step* s = &b->steps.a[si];
    cv_field_desc* f = realloc(s->fields, (size_t)(s->nfields + 1) * sizeof *f);
    if (!f) { b->oom = true; return; }
    s->fields = f;
    f += s->nfields;
    memset(f, 0, sizeof *f);
    snprintf(f->name, sizeof f->name, "%s", name);
    while (*comps && f->ncomp < CV_MAX_COMP) {
        size_t l = strcspn(comps, " ");
        snprintf(f->comp[f->ncomp++], sizeof f->comp[0], "%.*s", (int)l, comps);
        comps += l; comps += strspn(comps, " ");
    }
    f->fmt = 2;
    f->data_off = (uint64_t)si << 16 | (uint64_t)s->nfields;        /* what gen() reads back */
    s->nfields++;
}

void cv_sb_deck(cv_sb* b, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0 || !cv_reserve(b->deck, b->deck.n + (size_t)n + 1)) { b->oom = true; return; }
    va_start(ap, fmt);
    vsnprintf(b->deck.a + b->deck.n, (size_t)n + 1, fmt, ap);
    va_end(ap);
    b->deck.n += (size_t)n;
}

/* ---- maths -------------------------------------------------------------------------- */

double cv_s_smooth(double a, double b, double x) {
    double t = b > a ? (x - a) / (b - a) : x >= b;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return t * t * (3 - 2 * t);
}
double cv_s_noise(double x, double y, double z) {
    return (sin(6.1 * x + 1.3 * sin(4.3 * y + 0.7)) + sin(5.3 * y + 1.7 * sin(3.9 * z + 2.1)) + sin(5.7 * z + 1.1 * sin(4.7 * x + 4.4))) / 3;
}
void cv_s_uniaxial(double s, const double d[3], float o[6]) {
    double l2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (!(l2 > 0)) return;
    s /= l2;
    o[0] += (float)(s * d[0] * d[0]); o[1] += (float)(s * d[1] * d[1]); o[2] += (float)(s * d[2] * d[2]);
    o[3] += (float)(s * d[0] * d[1]); o[4] += (float)(s * d[1] * d[2]); o[5] += (float)(s * d[2] * d[0]);
}

/* ---- the fields, on demand ------------------------------------------------------------ */

typedef struct { const cv_sb* b; int step, field; uint32_t i0, i1; float* out; } eval_job;
static void eval_run(void* p) {
    eval_job* j = p;
    j->b->s->eval(j->b, j->step, j->field, j->i0, j->i1, j->out);
}

static void gen_field(void* user, const cv_field_desc* d, float* out) {
    enum { NT = 8 };
    const cv_sb* b = user;
    uint32_t n = b->n_nodes;
    eval_job j[NT];
    cv_thread th[NT];
    bool on[NT] = { false };
    int nt = n < 20000 ? 1 : NT;
    for (int t = 0; t < nt; t++) j[t] = (eval_job){ b, (int)(d->data_off >> 16), (int)(d->data_off & 0xFFFF),
                                                    (uint32_t)((uint64_t)n * (uint64_t)t / (uint64_t)nt), (uint32_t)((uint64_t)n * (uint64_t)(t + 1) / (uint64_t)nt), out };
    for (int t = 1; t < nt; t++) on[t] = cv_thread_start(&th[t], eval_run, &j[t]);
    eval_run(&j[0]);
    for (int t = 1; t < nt; t++) if (on[t]) cv_thread_join(&th[t]); else eval_run(&j[t]);
}

static void sb_free(void* p) {
    cv_sb* b = p;
    if (!b) return;
    if (b->user) { if (b->s->free_user) b->s->free_user(b->user); else free(b->user); }
    cv_free_vec(b->vxyz); cv_free_vec(b->q); cv_free_vec(b->tag);
    cv_free_vec(b->etype); cv_free_vec(b->emat); cv_free_vec(b->egrp); cv_free_vec(b->eoff); cv_free_vec(b->conn);
    for (size_t i = 0; i < b->steps.n; i++) free(b->steps.a[i].fields);
    cv_free_vec(b->steps);
    for (size_t i = 0; i < b->sets.n; i++) { cv_free_vec(b->sets.a[i].ids); cv_free_vec(b->sets.a[i].face); }
    cv_free_vec(b->sets);
    cv_free_vec(b->deck);
    free(b);
}

/* ---- building ---------------------------------------------------------------------------- */

static uint32_t* iota1(uint32_t n) {                   /* 1 .. n */
    uint32_t* a = malloc((size_t)CV_MAX(n, 1) * sizeof *a);
    for (uint32_t i = 0; a && i < n; i++) a[i] = i + 1;
    return a;
}

/* the sets and surfaces, then the sample's own text, as a deck */
static bool deck_make(cv_sb* b, cv_inp* d) {
    CV_VEC(char) own;
    memcpy(&own, &b->deck, sizeof own);
    memset(&b->deck, 0, sizeof b->deck);
    cv_sb_deck(b, "*HEADING\nccxview sample: %s (synthetic results, not a solution)\n", b->s->name);
    for (size_t i = 0; i < b->sets.n; i++) {
        const cv_sb_set* s = &b->sets.a[i];
        cv_sb_deck(b, s->kind == 0 ? "*NSET, NSET=%s\n" : s->kind == 1 ? "*ELSET, ELSET=%s\n" : "*SURFACE, NAME=%s\n", s->name);
        for (size_t j = 0; j < s->ids.n; j++) {
            char t[40];                                 /* (not cv_sb_deck: a set may be a million long) */
            int l = s->kind == 2 ? snprintf(t, sizeof t, "%u, S%d\n", s->ids.a[j] + 1, s->face.a[j])
                                 : snprintf(t, sizeof t, "%u,%s", s->ids.a[j] + 1, j % 12 == 11 || j + 1 == s->ids.n ? "\n" : " ");
            if (!cv_reserve(b->deck, b->deck.n + (size_t)l + 1)) { b->oom = true; break; }
            memcpy(b->deck.a + b->deck.n, t, (size_t)l);
            b->deck.n += (size_t)l;
        }
    }
    if (own.n && cv_reserve(b->deck, b->deck.n + own.n)) { memcpy(b->deck.a + b->deck.n, own.a, own.n); b->deck.n += own.n; }
    else if (own.n) b->oom = true;
    cv_free_vec(own);
    bool ok = !b->oom && cv_inp_parse(d, b->deck.a, b->deck.n, NULL, NULL);
    cv_free_vec(b->deck);
    return ok;
}

static bool widen(const uint16_t* a, uint32_t n, uint32_t** out) {
    uint32_t* o = malloc((size_t)CV_MAX(n, 1) * sizeof *o);
    for (uint32_t i = 0; o && i < n; i++) o[i] = a[i];
    *out = o;
    return o != NULL;
}

bool cv_sample_build(const char* path, cv_frd* f, cv_inp* d, char* err, size_t n) {
    memset(f, 0, sizeof *f);
    memset(d, 0, sizeof *d);
    double p[CV_SAMPLE_PARAMS];
    const cv_sample* s = cv_sample_parse(path, p, err, n);
    if (!s) return false;
    if (!s->build) { snprintf(err, n, "sample %s: not made yet", s->id); return false; }
    cv_sb* b = calloc(1, sizeof *b);
    if (!b) { snprintf(err, n, "out of memory"); return false; }
    b->s = s;
    memcpy(b->p, p, sizeof b->p);
    bool ok = s->build(b) && !b->oom && b->n_nodes && b->etype.n && deck_make(b, d);
    uint32_t ne = (uint32_t)b->etype.n;
    ok = ok && cv_push(b->eoff, (uint32_t)b->conn.n)
        && (f->node_id = iota1(b->n_nodes)) && (f->elem_id = iota1(ne))
        && widen(b->emat.a, ne, &f->emat) && widen(b->egrp.a, ne, &f->egrp);
    if (!ok) {
        if (b->err[0]) snprintf(err, n, "sample %s: %s", s->id, b->err);
        else snprintf(err, n, "sample %s: out of memory", s->id);
        free(f->node_id); free(f->elem_id); free(f->emat); free(f->egrp);
        memset(f, 0, sizeof *f);
        cv_inp_free(d); free(d->msgs.a); memset(d, 0, sizeof *d);
        sb_free(b);
        return false;
    }
    cv_free_vec(b->emat); cv_free_vec(b->egrp);
    f->n_nodes = b->n_nodes; f->n_elems = ne;
    f->xyz = b->vxyz.a;       memset(&b->vxyz, 0, sizeof b->vxyz);
    f->etype = b->etype.a;    memset(&b->etype, 0, sizeof b->etype);
    f->eoff = b->eoff.a;      memset(&b->eoff, 0, sizeof b->eoff);
    f->conn = b->conn.a;      memset(&b->conn, 0, sizeof b->conn);
    f->steps = b->steps.a; f->n_steps = (int)b->steps.n; memset(&b->steps, 0, sizeof b->steps);
    b->xyz = f->xyz;
    for (size_t i = 0; i < b->sets.n; i++) { cv_free_vec(b->sets.a[i].ids); cv_free_vec(b->sets.a[i].face); }
    cv_free_vec(b->sets);
    f->gen = gen_field; f->gen_free = sb_free; f->gen_user = b;
    snprintf(f->head.heading, sizeof f->head.heading, "%s: synthetic results, not a solution", s->name);
    snprintf(f->head.pgm, sizeof f->head.pgm, "ccxview sample");
    if (!cv_frd_build_maps(f, NULL, NULL)) {
        cv_frd_free(f);
        cv_inp_free(d); free(d->msgs.a); memset(d, 0, sizeof *d);
        snprintf(err, n, "sample %s: out of memory", s->id);
        return false;
    }
    return true;
}
