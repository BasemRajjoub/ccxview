/* app_gauss.c -- integration-point fields from a .dat: per-point values and
   Gauss point positions, drawn as coloured points.

   The active .dat block is the one named like the selected field whose time
   matches the current .frd increment. Everything here is rebuilt from that
   block; geometry follows the current skin, visibility and displacement. */
#include "app.h"
#include "app_int.h"     /* units_apply */
#include "dat.h"
#include "datip.h"
#include "gauss.h"
#include <math.h>

static struct {
    cv_dat    dat;
    bool      on;
    char      path[1024];
    int       block;          /* active block, -1 none */
    uint32_t* epos;           /* per element: first point in ipv, UINT32_MAX = no data */
    uint16_t* enip;           /* per element: points printed */
    float*    ipv;            /* scalar per point, NaN if missing */
    float*    gpos;           /* 3 per point: undeformed position (NaN if unknown) */
    float*    gdisp;          /* 3 per point */
    float*    gdisp2;         /* 3 per point: between two increments, what the second one adds (G.disp2) */
    uint32_t  n;              /* points */
} P = { .block = -1 };
static uint32_t gen;           /* bumped as the .dat changes: the table cache (gp_table) */

/* the points as last uploaded, kept for the labels (app_label.c) */
static struct { cv_fvec pos, disp, disp2, val; CV_VEC(uint32_t) elem; CV_VEC(uint8_t) ip; } K;
static void keep_clear(void) { K.pos.n = K.disp.n = K.disp2.n = K.val.n = K.elem.n = K.ip.n = 0; }
static void keep_point(const float x[3], const float d[3], const float d2[3], float v, uint32_t e, int k) {
    if (!cv_reserve(K.pos, K.pos.n + 3) || !cv_reserve(K.disp, K.disp.n + 3) || !cv_reserve(K.disp2, K.disp2.n + 3) || !cv_reserve(K.val, K.val.n + 1) ||
        !cv_reserve(K.elem, K.elem.n + 1) || !cv_reserve(K.ip, K.ip.n + 1)) return;
    for (int j = 0; j < 3; j++) { K.pos.a[K.pos.n++] = x[j]; K.disp.a[K.disp.n++] = d[j]; K.disp2.a[K.disp2.n++] = d2[j]; }
    K.val.a[K.val.n++] = v; K.elem.a[K.elem.n++] = e; K.ip.a[K.ip.n++] = (uint8_t)k;
}
gp_points gp_last(void) {
    gp_points g = { K.pos.a, K.disp.a, K.disp2.a, K.val.a, K.elem.a, K.ip.a, (uint32_t)K.val.n };
    return g;
}
/* the points to the renderer, and to the labels when they show them */
static void upload(const float* pos, const float* disp, const float* disp2, const float* val, uint32_t n) {
    cv_render_aux2(CV_AUX_GP, pos, disp, disp2, val, n);
    if (!n) keep_clear();
    if (app_label_on(CV_LABEL_GPVALUE) || app_label_on(CV_LABEL_GPID)) app_label_changed();
}

static void free_arrays(void) {
    free(P.epos); free(P.enip); free(P.ipv); free(P.gpos); free(P.gdisp); free(P.gdisp2);
    P.epos = NULL; P.enip = NULL; P.ipv = NULL; P.gpos = NULL; P.gdisp = NULL; P.gdisp2 = NULL;
    P.n = 0;
    P.block = -1;
}

void gp_clear(void) {
    nrec_clear();
    free_arrays();
    cv_dat_free(&P.dat);
    free(P.dat.msgs.a);
    memset(&P.dat, 0, sizeof P.dat);
    P.on = false;
    P.path[0] = 0;
    upload(NULL, NULL, NULL, NULL, 0);
}

void gp_set(cv_dat* d, const char* path) {
    gp_clear();
    if (!d) return;
    P.dat = *d;
    memset(d, 0, sizeof *d);
    P.on = P.dat.n > 0;
    snprintf(P.path, sizeof P.path, "%s", path ? path : "");
    gen++;
    for (size_t i = 0; i < P.dat.msgs.n; i++) cv_msg_add(&G.msgs, P.dat.msgs.a[i].where, false, P.dat.msgs.a[i].text);
    for (int i = 0; i < P.dat.n; i++) {          /* where its fields are, once a name */
        const cv_dat_block* b = &P.dat.b[i];
        bool seen = b->is_coord;
        for (int k = 0; k < i && !seen; k++) seen = !P.dat.b[k].is_coord && !strcmp(P.dat.b[k].name, b->name);
        if (seen) continue;
        char t[200];                             /* kept to one line of the messages */
        if (snprintf(t, sizeof t, "%s (.dat): integration point values - Fields > %s (.dat), or the Inspector's "
                                  "integration points group", b->name, b->name) > 119)
            snprintf(t, sizeof t, "%s (.dat): point values in Fields and the Inspector", b->name);
        cv_msg_add(&G.msgs, 0, false, t);
    }
}

void gp_localize(void) { if (P.on) { deck_localize_dat(&P.dat, &G.frd); gen++; } }

bool gp_loaded(void) { return P.on; }
const char* gp_path(void) { return P.path; }

static bool time_match(float a, float b) { return fabsf(a - b) <= 1e-5f * CV_MAX(1.f, fabsf(b)); }

static float step_time(void) {
    return (G.frd.n_steps > 0 && G.step < G.frd.n_steps) ? G.frd.steps[G.step].time : 0.f;
}

/* distinct field names printed at the current increment */
int gp_fields(const char** names, int max) {
    int n = 0;
    float t = step_time();
    for (int i = 0; i < P.dat.n && n < max; i++) {
        const cv_dat_block* b = &P.dat.b[i];
        if (b->is_coord || !time_match(b->time, t)) continue;
        bool dup = false;
        for (int k = 0; k < n; k++) dup |= strcmp(names[k], b->name) == 0;
        if (!dup) names[n++] = b->name;
    }
    return n;
}

/* A field descriptor so the usual component / magnitude / von Mises options apply. */
bool gp_desc(const char* name, cv_field_desc* d) {
    for (int i = 0; i < P.dat.n; i++) {
        const cv_dat_block* b = &P.dat.b[i];
        if (b->is_coord || strcmp(b->name, name) != 0) continue;
        memset(d, 0, sizeof *d);
        snprintf(d->name, sizeof d->name, "%s", b->name);
        d->ncomp = CV_MIN(b->ncomp, CV_MAX_COMP);
        for (int c = 0; c < d->ncomp; c++) snprintf(d->comp[c], sizeof d->comp[c], "%s", b->comp[c]);
        return true;
    }
    return false;
}

static int find_block(const char* name, bool coord) {
    float t = step_time();
    for (int i = 0; i < P.dat.n; i++) {
        const cv_dat_block* b = &P.dat.b[i];
        if (b->is_coord != coord || !time_match(b->time, t)) continue;
        if (coord || strcmp(b->name, name) == 0) return i;
    }
    return -1;
}

static void elem_point(uint32_t e, const double xi[3], float pos[3], float disp[3], float disp2[3]) {
    const int t = G.frd.etype[e];
    const uint32_t b = G.frd.eoff[e], nn = G.frd.eoff[e + 1] - b;
    double N[20];
    pos[0] = pos[1] = pos[2] = NAN;
    disp[0] = disp[1] = disp[2] = disp2[0] = disp2[1] = disp2[2] = 0;
    if (nn > 20 || !cv_shape(t, (int)nn, xi, N)) return;
    double x[3] = { 0, 0, 0 }, d[3] = { 0, 0, 0 }, d2[3] = { 0, 0, 0 };
    for (uint32_t i = 0; i < nn; i++) {
        uint32_t nd = G.frd.conn[b + (uint32_t)cv_frd_node_pos(t, (int)nn, (int)i)];
        for (int k = 0; k < 3; k++) {
            x[k] += N[i] * G.frd.xyz[3 * nd + k];
            if (G.disp) d[k] += N[i] * G.disp[3 * nd + k];
            if (G.disp2) d2[k] += N[i] * G.disp2[3 * nd + k];
        }
    }
    for (int k = 0; k < 3; k++) { pos[k] = (float)x[k]; disp[k] = (float)d[k]; disp2[k] = (float)d2[k]; }
}

/* ---- geometry ------------------------------------------------------------------- */

void gp_refresh_geometry(void) {
    if (!P.on || P.block < 0 || !P.epos) {
        upload(NULL, NULL, NULL, NULL, 0);
        return;
    }
    /* per-point displacement follows the current increment */
    for (uint32_t e = 0; e < G.frd.n_elems; e++) {
        if (P.epos[e] == UINT32_MAX) continue;
        for (int k = 0; k < P.enip[e]; k++) {
            uint32_t i = P.epos[e] + (uint32_t)k;
            double xi[3];
            float x[3], d[3], d2[3];
            if (!cv_ip_param(G.frd.etype[e], P.enip[e], k, xi)) continue;
            elem_point(e, xi, x, d, d2);
            memcpy(P.gdisp + 3 * i, d, sizeof d);
            memcpy(P.gdisp2 + 3 * i, d2, sizeof d2);
        }
    }
    /* Gauss points of visible elements */
    CV_VEC(float) gp = {0}, gd = {0}, gd2 = {0}, gv = {0};
    keep_clear();
    for (uint32_t e = 0; e < G.frd.n_elems; e++) {
        if (P.epos[e] == UINT32_MAX || (G.vis && !G.vis[e])) continue;
        for (int k = 0; k < P.enip[e]; k++) {
            uint32_t i = P.epos[e] + (uint32_t)k;
            if (P.gpos[3 * i] != P.gpos[3 * i]) continue;       /* no position */
            for (int j = 0; j < 3; j++) { cv_push(gp, P.gpos[3 * i + j]); cv_push(gd, P.gdisp[3 * i + j]); cv_push(gd2, P.gdisp2[3 * i + j]); }
            cv_push(gv, P.ipv[i]);
            keep_point(P.gpos + 3 * i, P.gdisp + 3 * i, P.gdisp2 + 3 * i, P.ipv[i], e, k);
        }
    }
    upload(gp.a, gd.a, G.disp2 ? gd2.a : NULL, gv.a, (uint32_t)gv.n);
    cv_free_vec(gp); cv_free_vec(gd); cv_free_vec(gd2); cv_free_vec(gv);
}

/* ---- nodal fields -----------------------------------------------------------------
   Without a .dat the layer still works: every visible solid element gets its usual
   integration points, and the value there is the element's nodal field interpolated
   with its shape functions.
   An invariant (von Mises, a principal value, a magnitude) is taken of the
   interpolated components, not interpolated itself: it is no linear function of
   them. Through a shell in bending the stress runs from +s over 0 to -s, and von
   Mises at the nodes reads s, 0, s; interpolating that gives s/3 at a point 0.577
   of the way out, where the stress, and so von Mises, is 0.577 s. */

static int default_nip(int t) {
    switch (t) {
        case 1: case 4: return 8;      /* C3D8 / C3D20R */
        case 3: return 1;              /* C3D4 */
        case 6: return 4;              /* C3D10 */
        case 2: return 2;              /* C3D6 */
        case 5: return 9;              /* C3D15 */
        case 7: return 1;              /* 3-node triangle */
        case 8: return 3;              /* 6-node triangle */
        case 9: case 10: return 4;     /* 4/8-node quad, 2x2 */
        default: return 0;
    }
}

void gp_build_nodal(void) {
    if (!G.loaded || !G.show_gp) { upload(NULL, NULL, NULL, NULL, 0); return; }
    const uint32_t E = G.frd.n_elems;
    size_t total = 0;
    for (uint32_t e = 0; e < E; e++) if (!G.vis || G.vis[e]) total += (size_t)default_nip(G.frd.etype[e]);
    bool one = total > 8000000;          /* huge models: one point per element keeps it drawable */
    CV_VEC(float) gp = {0}, gd = {0}, gd2 = {0}, gv = {0};
    keep_clear();
    const bool val = G.has_field && G.scalar;
    /* the field's components, when the scalar shown is an invariant of them */
    const float* comp = NULL;
    int nc = 0;
    if (val && !G.at_t0 && G.field_src == 0 && G.comp < 0 && !(G.diff_mode && G.cmp_on)) {
        int fi = find_field(G.step, G.field_name);
        if (fi >= 0) { nc = G.frd.steps[G.step].fields[fi].ncomp; comp = nc > 1 && nc <= CV_MAX_COMP ? cache_get(G.step, fi) : NULL; }
    }
    for (uint32_t e = 0; e < E; e++) {
        if (G.vis && !G.vis[e]) continue;
        const int t = G.frd.etype[e];
        int nip = one ? 1 : default_nip(t);
        if (!nip) continue;
        const uint32_t b = G.frd.eoff[e], nn = G.frd.eoff[e + 1] - b;
        for (int k = 0; k < nip; k++) {
            double xi[3], N[20];
            if (!cv_ip_param(t, nip, k, xi) || nn > 20 || !cv_shape(t, (int)nn, xi, N)) continue;
            double x[3] = { 0, 0, 0 }, d[3] = { 0, 0, 0 }, d2[3] = { 0, 0, 0 }, v = 0, c[CV_MAX_COMP] = { 0 };
            for (uint32_t i = 0; i < nn; i++) {
                uint32_t nd = G.frd.conn[b + (uint32_t)cv_frd_node_pos(t, (int)nn, (int)i)];
                for (int j = 0; j < 3; j++) {
                    x[j] += N[i] * G.frd.xyz[3 * nd + j];
                    if (G.disp) d[j] += N[i] * G.disp[3 * nd + j];
                    if (G.disp2) d2[j] += N[i] * G.disp2[3 * nd + j];
                }
                if (comp) for (int j = 0; j < nc; j++) c[j] += N[i] * comp[(size_t)nd * nc + j];
                else if (val) v += N[i] * G.scalar[nd];
            }
            if (comp) {
                float cf[CV_MAX_COMP], out;
                for (int j = 0; j < nc; j++) cf[j] = (float)c[j];
                cv_field_scalar(cf, nc, 1, G.comp, &out);
                v = out;
            }
            if (!cv_reserve(gp, gp.n + 3) || !cv_reserve(gd, gd.n + 3) || !cv_reserve(gd2, gd2.n + 3) || !cv_push(gv, val ? (float)v : NAN)) goto done;
            for (int j = 0; j < 3; j++) { gp.a[gp.n++] = (float)x[j]; gd.a[gd.n++] = (float)d[j]; gd2.a[gd2.n++] = (float)d2[j]; }
            keep_point(gp.a + gp.n - 3, gd.a + gd.n - 3, gd2.a + gd2.n - 3, gv.a[gv.n - 1], e, k);
        }
    }
done:
    upload(gp.a, gd.a, G.disp2 ? gd2.a : NULL, gv.a, (uint32_t)gv.n);
    cv_free_vec(gp); cv_free_vec(gd); cv_free_vec(gd2); cv_free_vec(gv);
}

/* ---- values -------------------------------------------------------------------- */

bool gp_refresh(void) {
    free_arrays();
    if (!P.on) { gp_refresh_geometry(); return false; }
    int bi = find_block(G.field_name, false);
    if (bi < 0 || !G.elem_val) { gp_refresh_geometry(); return false; }
    const cv_dat_block* b = &P.dat.b[bi];
    const uint32_t E = G.frd.n_elems;
    P.epos = malloc((size_t)CV_MAX(E, 1) * sizeof *P.epos);
    P.enip = calloc(CV_MAX(E, 1), sizeof *P.enip);
    float* rec = malloc((size_t)CV_MAX(b->n, 1) * sizeof(float));
    if (!P.epos || !P.enip || !rec) { free(rec); free_arrays(); return false; }

    cv_field_scalar(b->vals, b->ncomp, b->n, G.comp, rec);
    units_apply(G.field_name, 1, rec, b->n);   /* a block's components share one quantity */
    size_t unknown = 0;
    for (uint32_t r = 0; r < b->n; r++) {
        uint32_t e = cv_frd_elem_index(&G.frd, b->elem[r]);
        if (e == UINT32_MAX) { unknown++; continue; }
        if (b->ip[r] > P.enip[e]) P.enip[e] = b->ip[r];
    }
    uint32_t n = 0;
    for (uint32_t e = 0; e < E; e++) {
        P.epos[e] = P.enip[e] ? n : UINT32_MAX;
        n += P.enip[e];
    }
    P.n = n;
    P.ipv = malloc((size_t)CV_MAX(n, 1) * sizeof(float));
    P.gpos = malloc((size_t)CV_MAX(n, 1) * 3 * sizeof(float));
    P.gdisp = calloc((size_t)CV_MAX(n, 1) * 3, sizeof(float));
    P.gdisp2 = calloc((size_t)CV_MAX(n, 1) * 3, sizeof(float));
    if (!P.ipv || !P.gpos || !P.gdisp || !P.gdisp2) { free(rec); free_arrays(); return false; }
    for (uint32_t i = 0; i < n; i++) P.ipv[i] = NAN;
    for (uint32_t i = 0; i < 3 * n; i++) P.gpos[i] = NAN;
    for (uint32_t r = 0; r < b->n; r++) {
        uint32_t e = cv_frd_elem_index(&G.frd, b->elem[r]);
        if (e != UINT32_MAX) P.ipv[P.epos[e] + b->ip[r] - 1] = rec[r];
    }
    free(rec);
    if (unknown) {
        char msg[120];
        snprintf(msg, sizeof msg, "%s: %zu records for elements not in the .frd (ignored)", b->name, unknown);
        cv_msg_add(&G.msgs, 0, false, msg);
    }

    /* element means (the probe's fallback) */
    for (uint32_t e = 0; e < E; e++) {
        double s = 0; int k = 0;
        if (P.epos[e] != UINT32_MAX)
            for (int j = 0; j < P.enip[e]; j++) {
                float v = P.ipv[P.epos[e] + (uint32_t)j];
                if (v == v) { s += v; k++; }
            }
        G.elem_val[e] = k ? (float)(s / k) : NAN;
    }

    /* positions: printed COORD wins, else computed from the element shape */
    int cb_i = find_block(NULL, true);
    for (uint32_t e = 0; e < E; e++) {
        if (P.epos[e] == UINT32_MAX) continue;
        for (int k = 0; k < P.enip[e]; k++) {
            double xi[3];
            float x[3], d[3], d2[3];
            if (!cv_ip_param(G.frd.etype[e], P.enip[e], k, xi)) continue;
            elem_point(e, xi, x, d, d2);
            memcpy(P.gpos + 3 * (P.epos[e] + (uint32_t)k), x, sizeof x);
        }
    }
    if (cb_i >= 0) {
        const cv_dat_block* c = &P.dat.b[cb_i];
        for (uint32_t r = 0; r < c->n && c->ncomp >= 3; r++) {
            uint32_t e = cv_frd_elem_index(&G.frd, c->elem[r]);
            if (e == UINT32_MAX || P.epos[e] == UINT32_MAX || c->ip[r] > P.enip[e]) continue;
            memcpy(P.gpos + 3 * (P.epos[e] + c->ip[r] - 1), c->vals + (size_t)r * c->ncomp, 3 * sizeof(float));
        }
    }
    P.block = bi;
    gp_refresh_geometry();
    return true;
}

void gp_values(const float** v, size_t* n) {
    *v = P.ipv;
    *n = P.ipv ? P.n : 0;
}

/* nearest integration point of element e to a (deformed-space) hit point */
bool gp_probe(uint32_t e, const float hit[3], float scale, int* ip, float* value) {
    if (!P.epos || e >= G.frd.n_elems || P.epos[e] == UINT32_MAX) return false;
    float best = INFINITY;
    for (int k = 0; k < P.enip[e]; k++) {
        uint32_t i = P.epos[e] + (uint32_t)k;
        float d2 = 0;
        for (int j = 0; j < 3; j++) {
            float x = P.gpos[3 * i + j] + P.gdisp[3 * i + j] * scale - hit[j];
            d2 += x * x;
        }
        if (d2 < best) { best = d2; *ip = k + 1; *value = P.ipv[i]; }
    }
    return best < INFINITY;
}

/* sibling .dat of a .frd path, if it exists: "model.frd" -> "model.dat" */
bool gp_sibling(const char* frd_path, char* out, size_t n) {
    return deck_sibling(frd_path, ".dat", out, n);
}

/* ---- the Inspector's table ------------------------------------------------------ */

/* the field the table shows: the one on the model when it is a .dat one, else the first */
static int table_block(void) {
    int b = G.field_src == 1 ? find_block(G.field_name, false) : -1;
    const char* nm[1];
    return b >= 0 ? b : gp_fields(nm, 1) ? find_block(nm[0], false) : -1;
}

/* element e's rows at this increment, in the units shown; its block, NULL none.
   The scan through the block is kept per element. */
const cv_dat_block* gp_table(uint32_t e, cv_datip* t) {
    static struct { uint32_t gen, elem; int block; cv_datip t; } C = { .block = -1 };
    t->n = 0;
    int bi = P.on && e < G.frd.n_elems ? table_block() : -1;
    if (bi < 0) return NULL;
    const cv_dat_block* b = &P.dat.b[bi];
    if (C.gen != gen || C.block != bi || C.elem != G.frd.elem_id[e]) {
        cv_datip_rows(b, G.frd.elem_id[e], &C.t);
        C.gen = gen; C.block = bi; C.elem = G.frd.elem_id[e];
    }
    *t = C.t;
    for (int r = 0; r < t->n; r++) units_apply(b->name, t->ncomp, t->v[r], 1);
    cv_datip_mises(t);
    return t->n ? b : NULL;
}

/* the point of element e printed in the .dat nearest a (deformed-space) hit, whatever
   field is shown: 1-based, 0 none */
int gp_nearest(uint32_t e, const float hit[3], float scale) {
    cv_datip t;
    if (!gp_table(e, &t)) return 0;
    float p[3 * CV_DATIP_MAX];
    for (int r = 0; r < t.n; r++) {
        double xi[3];
        float x[3] = { NAN, NAN, NAN }, d[3] = { 0, 0, 0 }, d2[3];
        if (cv_ip_param(G.frd.etype[e], t.ip[t.n - 1], t.ip[r] - 1, xi)) elem_point(e, xi, x, d, d2);
        for (int k = 0; k < 3; k++) p[3 * r + k] = x[k] + d[k] * scale;
    }
    int r = cv_datip_nearest(p, t.n, hit);
    return r < 0 ? 0 : t.ip[r];
}

const cv_dat_block* gp_block(void) { return P.on && P.block >= 0 ? &P.dat.b[P.block] : NULL; }
