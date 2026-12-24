/* app_field.c -- decoded-field cache, colourings, displacement and the current
   step: everything that turns .frd values into what the renderer draws.
   The rest of the field's views live beside it: app_overlay.c (vector arrows,
   clip caps), app_path.c (path plot, history), app_linearize.c (stress
   linearization). */
#include "app_int.h"
#include "app_remote.h"
#include "eclass.h"
#include "prof.h"
#include "symnodes.h"
#include "label.h"
#include "calc.h"
#include "calclib.h"
#include "web.h"
#include "gauss.h"
#include "path.h"
#include "app_fail.h"
#include "app_mesh.h"
#include "elemnodal.h"
#include <math.h>

/* ---- messages -------------------------------------------------------------- */

size_t app_total_msgs(void) {
    return G.frd.msgs.n + G.frd.msgs.dropped + G.msgs.n + G.msgs.dropped;
}

/* ---- decoded field cache ------------------------------------------------------ */

enum { CACHE_BUDGET = 768u << 20 };   /* bytes of decoded values kept around */

void cache_clear(void) {
    app_en_raw_clear();
    for (int i = 0; i < CV_CACHE_N; i++) free(G.cache[i].vals);
    memset(G.cache, 0, sizeof G.cache);
}

const float* cache_get(int step, int field) {
    for (int i = 0; i < CV_CACHE_N; i++)
        if (G.cache[i].vals && G.cache[i].step == step && G.cache[i].field == field) {
            G.cache[i].used = ++G.cache_clock;
            return G.cache[i].vals;
        }
    const cv_field_desc* d = &G.frd.steps[step].fields[field];
    size_t bytes = (size_t)CV_MAX(G.frd.n_nodes, 1) * (size_t)d->ncomp * sizeof(float);
    /* evict least recently used until the new entry fits the budget and a slot */
    for (;;) {
        size_t total = bytes; int used = 0, lru = -1;
        for (int i = 0; i < CV_CACHE_N; i++) {
            if (!G.cache[i].vals) continue;
            total += G.cache[i].bytes; used++;
            if (lru < 0 || G.cache[i].used < G.cache[lru].used) lru = i;
        }
        if ((total <= CACHE_BUDGET && used < CV_CACHE_N) || lru < 0) break;
        free(G.cache[lru].vals);
        memset(&G.cache[lru], 0, sizeof G.cache[lru]);
    }
    int slot = 0;
    while (slot < CV_CACHE_N && G.cache[slot].vals) slot++;
    if (slot == CV_CACHE_N) slot = 0;
    float* v = malloc(bytes);
    if (!v) { cv_msg_add(&G.msgs, 0, false, "out of memory decoding a field"); return NULL; }
    double pt = cv_pnow();
    app_remote_miss_clear();
    field_read(step, d, v, &G.msgs);
    if (app_remote() && app_remote_missed()) { free(v); return NULL; }   /* asked for: not cached blank */
    deck_localize(step, d, v);
    units_apply(d->name, d->ncomp, v, G.frd.n_nodes);
    cv_padd(CV_PF_DECODE, cv_pnow() - pt);
    G.cache[slot] = (cv_cache_entry){ step, field, v, bytes, ++G.cache_clock };
    return v;
}

static bool cache_has(int step, int field) {
    for (int i = 0; i < CV_CACHE_N; i++)
        if (G.cache[i].vals && G.cache[i].step == step && G.cache[i].field == field) return true;
    return false;
}

/* Play, ahead of an increment: decode at most one field it will need (its DISP or the shown
   field), so the frame that enters the increment does not pay every decode at once.
   False: nothing was decoded (all there, or none of them in s). */
bool app_prefetch_fields(int s) {
    if (!G.loaded || app_busy() || s < 0 || s >= G.frd.n_steps) return false;
    int fi;
    if ((fi = find_field(s, "DISP")) >= 0 && !cache_has(s, fi)) { cache_get(s, fi); return true; }
    if (G.has_field && G.field_src == 0 && G.field_name[0] && !app_en_active() && !(G.diff_mode && G.cmp_on) &&
        (fi = find_field(s, G.field_name)) >= 0 && !cache_has(s, fi)) { cache_get(s, fi); return true; }
    return false;
}

/* the contact display's CONTACT block of increment s, ahead of it */
bool app_prefetch_contact(int s) {
    if (!G.loaded || app_busy() || !G.cel_show || s < 0 || s >= G.frd.n_steps) return false;
    int fi = find_field(s, "CONTACT");
    if (fi < 0 || cache_has(s, fi)) return false;
    cache_get(s, fi);
    return true;
}

void field_read(int step, const cv_field_desc* d, float* out, cv_msgs* msgs) {
    if (shell_field(d)) shell_read(step, d, out, msgs);
    else cv_frd_read_field(&G.frd, d, out, msgs);
}

/* the option label ("von Mises", "D1", ...) of component `comp` of a field */
int app_field_options(const cv_field_desc* d, cv_scalar_opt* out, int max) {
    int n = cv_field_options(d, out, max);
    if (G.csys > 0 && cv_cyl_applies(d))
        for (int i = 0; i < n; i++) if (out[i].comp >= 0) {
            char nm[12];
            cv_cyl_comp_name(d, out[i].comp, G.csys - 1, nm);
            snprintf(out[i].label, sizeof out[i].label, "%s", nm);
        }
    return n;
}

/* values of a field turned into the chosen cylindrical system: a copy, or NULL
   when the global values stand (no system chosen, or a scalar field) */
float* to_csys(const cv_field_desc* d, const cv_frd* f, const float* vals) {
    if (G.csys <= 0 || !vals || !cv_cyl_applies(d)) return NULL;
    size_t bytes = (size_t)CV_MAX(f->n_nodes, 1) * (size_t)d->ncomp * sizeof(float);
    float* t = malloc(bytes);
    if (!t) return NULL;
    memcpy(t, vals, bytes);
    cv_cyl_values(d, f->xyz, f->n_nodes, G.csys - 1, G.csys_o, t);
    return t;
}

static const char* opt_label(const cv_field_desc* d, int comp) {
    static cv_scalar_opt opts[CV_MAX_OPTS];
    int n = app_field_options(d, opts, CV_MAX_OPTS);
    for (int i = 0; i < n; i++) if (opts[i].comp == comp) return opts[i].label;
    return "?";
}

/* ---- units: CalculiX has none, the user says which consistent set the model uses
   (G.units, or G.unit_in per quantity) and what each is shown in (G.unit_show). Values
   are converted once, as a field is decoded, so the legend, probe, plots, exports
   and formulas all see the shown units. The shape itself stays in model units. */

/* shown = file * k + off for component comp of field f */
static bool unit_conv(const char* f, int comp, double* k, double* off) {
    int q = cv_field_quantity(f, comp);
    *k = 1; *off = 0;
    return q >= 0 && cv_unit_conv(G.units, cv_sys_temp(G.units), G.unit_in[q], q, G.unit_show[q], k, off);
}

void units_apply(const char* f, int ncomp, float* v, size_t n) {
    double k[CV_MAX_COMP], off[CV_MAX_COMP];
    bool any = false;
    for (int c = 0; c < ncomp && c < CV_MAX_COMP; c++) any |= unit_conv(f, c, &k[c], &off[c]);
    if (!any) return;
    for (size_t i = 0; i < n; i++)
        for (int c = 0; c < ncomp && c < CV_MAX_COMP; c++) v[i * ncomp + c] = (float)(v[i * ncomp + c] * k[c] + off[c]);
}

/* the factor back from shown lengths to the model's: the shape is drawn in those */
float units_len_raw(void) {
    double k, off;
    return cv_unit_conv(G.units, cv_sys_temp(G.units), G.unit_in[CV_Q_LEN], CV_Q_LEN, G.unit_show[CV_Q_LEN], &k, &off) && k > 0
           ? (float)(1 / k) : 1.f;
}

const char* app_unit(const char* field, int comp) {
    int q = field ? cv_field_quantity(field, comp) : -1;
    const cv_unit* u = q >= 0 ? cv_unit_get(q, cv_unit_shown(G.units, cv_sys_temp(G.units), G.unit_in[q], q, G.unit_show[q])) : NULL;
    return u ? u->name : "";
}

void app_units_changed(void) {
    if (!G.loaded) return;
    cache_clear();
    G.hist_key[0] = G.lin_key[0] = 0;
    integ_stale();
    G.range_lock = false;
    app_step_refresh();                   /* decodes again: shape, field, plots */
}

/* the one-line label (probe, plots, exports): "STRESS von Mises [MPa]", and the
   legend's title in lines of its own: the field, the component, the unit. `head` is
   the field as the legend names it (shorter, for .dat blocks); NULL: as `title`. */
static void set_label(const char* title, const char* head, const char* kind, const char* field, int comp) {
    const char* u = field ? app_unit(field, comp) : "";
    snprintf(G.field_label, sizeof G.field_label, "%s%s%s%s%s%s", title, kind[0] ? " " : "", kind,
             u[0] ? " [" : "", u, u[0] ? "]" : "");
    snprintf(G.legend_lines[0], sizeof G.legend_lines[0], "%s", head ? head : title);
    snprintf(G.legend_lines[1], sizeof G.legend_lines[1], "%s", kind);
    snprintf(G.legend_lines[2], sizeof G.legend_lines[2], "%s%s%s", u[0] ? "[" : "", u, u[0] ? "]" : "");
}

int find_field(int step, const char* name) {
    if (step < 0 || step >= G.frd.n_steps) return -1;
    const cv_step* s = &G.frd.steps[step];
    for (int i = 0; i < s->nfields; i++)
        if (strcmp(s->fields[i].name, name) == 0) return i;
    /* FEMaster's harmonic response names: DISPREAL / DISPIMAG stand in for DISP / DISPI
       (its operator is K - w2 M + i w C, so u = real + i imag turns as e^(+iwt) like
       CalculiX's, and the shape at phase wt is real cos wt - imag sin wt: the same
       -DISPI convention. Inferred from linear_harmonic.cpp, not from the .frd itself). */
    const char* alias = !strcmp(name, "DISP") ? "DISPREAL" : !strcmp(name, "DISPI") ? "DISPIMAG" : NULL;
    if (alias)
        for (int i = 0; i < s->nfields; i++)
            if (strcmp(s->fields[i].name, alias) == 0) return i;
    return -1;
}

/* ---- group colours --------------------------------------------------------------- */

/* Group colours: the skin triangles sorted by group (counting sort), drawn as
   one solid-colour run per group -- no per-triangle lookup in the shader. */
static void group_runs(void) {
    const uint16_t* of;
    const float* rgb;
    int ng;
    if (!G.skin.n_tri || !app_face_classes(&of, &ng, &rgb)) {
        cv_render_groups(NULL, 0, NULL, NULL, 0);
        return;
    }
    uint32_t* first = calloc((size_t)ng + 1, sizeof(uint32_t));
    uint32_t* fill = malloc(((size_t)ng + 1) * sizeof(uint32_t));
    uint32_t* tri = malloc(G.skin.n_tri * 3 * sizeof(uint32_t));
    if (!first || !fill || !tri) { free(first); free(fill); free(tri); cv_render_groups(NULL, 0, NULL, NULL, 0); return; }
    for (size_t t = 0; t < G.skin.n_tri; t++) first[of[G.skin.tri_elem[t]] + 1]++;
    for (int g = 0; g < ng; g++) first[g + 1] += first[g];
    memcpy(fill, first, ((size_t)ng + 1) * sizeof(uint32_t));
    for (size_t t = 0; t < G.skin.n_tri; t++) {
        uint32_t k = fill[of[G.skin.tri_elem[t]]]++;
        memcpy(tri + 3 * k, G.skin.tri + 3 * t, 3 * sizeof(uint32_t));
    }
    cv_render_groups(tri, G.skin.n_tri, first, rgb, ng);
    app_look_runs(ng);
    free(first); free(fill); free(tri);
}

/* the group runs, and the see-through ones that follow the colours and the skin */
void refresh_tri_colors(void) {
    group_runs();
    app_see_skin();
    app_see_refresh();
    app_contact_skin();
}

void app_set_faces_mode(int fm) {
    G.faces_mode = fm;
    refresh_tri_colors();
}

void app_group_colors_changed(void) { refresh_tri_colors(); }

void init_group_colors(void) {
    for (int a = 0; a < CV_AXIS_N; a++) {
        free(G.axis_rgb[a]);
        int n = G.groups.axis[a].n;
        G.axis_rgb[a] = malloc((size_t)CV_MAX(n, 1) * 3 * sizeof(float));
        if (!G.axis_rgb[a]) continue;
        for (int i = 0; i < n; i++) cv_palette(i, G.axis_rgb[a] + 3 * i);
    }
}

/* Per-element colouring: every skin triangle expanded to its own three vertices
   carrying the element's value (robust on every driver). Above ELEMTRI_MAX
   triangles that would cost too much memory, so the per-triangle texture path
   (gl_PrimitiveID) takes over. */
enum { ELEMTRI_MAX = CV_OS_WEB ? 1 << 30 : 4000000 };    /* WebGL2 has no gl_PrimitiveID */

void refresh_tri_values(void) {
    if (app_en_active()) {                     /* a value for every node of every element: its own streams */
        app_en_apply();                        /* the shown elements may have changed */
        cv_render_tri_values(NULL, 0);
        app_en_streams();
        return;
    }
    cv_render_aux(CV_AUX_SHELLP, NULL, NULL, NULL, 0);
    cv_render_aux(CV_AUX_SHELLN, NULL, NULL, NULL, 0);
    bool nrec = app_nrec_active();
    if (nrec) nrec_apply();                    /* the averaging again: the shown elements or the threshold changed */
    bool want = (G.elem_mode && G.field_src != 1) || nrec;
    if (!want || !G.has_field || !G.skin.n_tri) { cv_render_tri_values(NULL, 0); cv_render_aux(CV_AUX_ELEMTRI, NULL, NULL, NULL, 0); return; }
    if (G.skin.n_tri <= ELEMTRI_MAX) {
        size_t nv = G.skin.n_tri * 3;
        float* pos = malloc(nv * 3 * sizeof(float));
        float* disp = G.disp ? malloc(nv * 3 * sizeof(float)) : NULL;
        float* disp2 = G.disp && G.disp2 ? malloc(nv * 3 * sizeof(float)) : NULL;     /* between two increments */
        float* val = malloc(nv * sizeof(float));
        if (pos && val && (disp || !G.disp) && (disp2 || !G.disp2 || !G.disp)) {
            for (size_t t = 0; t < G.skin.n_tri; t++) {
                uint32_t e = G.skin.tri_elem[t];
                CV_ASSERT(e < G.frd.n_elems);
                for (int k = 0; k < 3; k++) {
                    uint32_t n = G.skin.tri[3 * t + k];
                    CV_ASSERT(n < G.frd.n_nodes);
                    memcpy(pos + (3 * t + k) * 3, G.frd.xyz + 3 * n, 3 * sizeof(float));
                    if (disp) memcpy(disp + (3 * t + k) * 3, G.disp + 3 * n, 3 * sizeof(float));
                    if (disp2) memcpy(disp2 + (3 * t + k) * 3, G.disp2 + 3 * n, 3 * sizeof(float));
                    val[3 * t + k] = nrec ? nrec_value(e, n) : G.elem_val[e];
                }
            }
            cv_render_aux2(CV_AUX_ELEMTRI, pos, disp, disp2, val, (uint32_t)nv);
            cv_render_tri_values(NULL, 0);
            free(pos); free(disp); free(disp2); free(val);
            return;
        }
        free(pos); free(disp); free(disp2); free(val);      /* out of memory: the texture path below */
    }
    cv_render_aux(CV_AUX_ELEMTRI, NULL, NULL, NULL, 0);
    float* t = realloc(G.tri_val, G.skin.n_tri * sizeof(float));
    if (!t) { cv_render_tri_values(NULL, 0); return; }
    G.tri_val = t;
    for (size_t i = 0; i < G.skin.n_tri; i++) {
        uint32_t e = G.skin.tri_elem[i];
        CV_ASSERT(e < G.frd.n_elems);
        t[i] = nrec ? nrec_value(e, G.skin.tri[3 * i]) : G.elem_val[e];     /* one value per triangle here: its first corner's */
    }
    cv_render_tri_values(t, G.skin.n_tri);
}

/* the two extreme values as balls: at their node, or the element's centre */
static bool extreme_pos(uint32_t at, float p[3], float d[3], float d2[3]) {
    if (at == UINT32_MAX || G.field_src == 1) return false;
    if (!G.elem_mode) {
        memcpy(p, G.frd.xyz + 3 * at, 3 * sizeof(float));
        if (G.disp) memcpy(d, G.disp + 3 * at, 3 * sizeof(float)); else d[0] = d[1] = d[2] = 0;
        if (G.disp2) memcpy(d2, G.disp2 + 3 * at, 3 * sizeof(float)); else d2[0] = d2[1] = d2[2] = 0;
        return true;
    }
    uint32_t b = G.frd.eoff[at], n = G.frd.eoff[at + 1] - b;
    if (!n) return false;
    p[0] = p[1] = p[2] = d[0] = d[1] = d[2] = d2[0] = d2[1] = d2[2] = 0;
    for (uint32_t j = b; j < b + n; j++)
        for (int k = 0; k < 3; k++) {
            p[k] += G.frd.xyz[3 * G.frd.conn[j] + k] / n;
            if (G.disp) d[k] += G.disp[3 * G.frd.conn[j] + k] / n;
            if (G.disp2) d2[k] += G.disp2[3 * G.frd.conn[j] + k] / n;
        }
    return true;
}

/* the minmax_n smallest, then the largest, as balls */
void refresh_markers(void) {
    uint32_t cap = 2 * G.ext_n, n = 0;
    float* pos = malloc(CV_MAX(cap, 1) * 3 * sizeof *pos);
    float* disp = malloc(CV_MAX(cap, 1) * 6 * sizeof *disp);     /* DISP, then disp2 */
    float* disp2 = disp ? disp + 3 * (size_t)CV_MAX(cap, 1) : NULL;
    float* val = malloc(CV_MAX(cap, 1) * sizeof *val);
    const float* v = G.elem_mode ? G.elem_val : G.scalar;
    if (pos && disp && val && G.has_field && v)
        for (uint32_t i = 0; i < cap; i++) {
            uint32_t at = i < G.ext_n ? G.ext_lo[i] : G.ext_hi[i - G.ext_n];
            if (extreme_pos(at, pos + 3 * n, disp + 3 * n, disp2 + 3 * n)) val[n++] = v[at];
        }
    cv_render_aux2(CV_AUX_MARK, n ? pos : NULL, disp, G.disp2 ? disp2 : NULL, val, n);
    free(pos); free(disp); free(val);
}

/* the minmax_n extremes among the shown values (the range's subset) */
static void refresh_extremes(const float* v, const uint32_t* ids, size_t n) {
    uint32_t k = (uint32_t)CV_MAX(1, CV_MIN(G.minmax_n, 100));
    uint32_t* lo = realloc(G.ext_lo, k * sizeof *lo);
    if (lo) G.ext_lo = lo;
    uint32_t* hi = realloc(G.ext_hi, k * sizeof *hi);
    if (hi) G.ext_hi = hi;
    G.ext_n = 0;
    if (!lo || !hi || G.field_src == 1) return;   /* Gauss point fields: no balls */
    uint32_t* sub = NULL;
    if (G.elem_mode && G.vis) {                     /* hidden elements are out of the range */
        sub = malloc(CV_MAX(n, 1) * sizeof *sub);
        if (!sub) return;
        size_t m = 0;
        for (size_t j = 0; j < n; j++) { uint32_t i = ids ? ids[j] : (uint32_t)j; if (G.vis[i]) sub[m++] = i; }
        ids = sub; n = m;
    }
    G.ext_n = cv_label_extremes(v, ids, (uint32_t)n, k, G.ext_lo, G.ext_hi);
    free(sub);
}

/* The legend's range and the min / max markers cover what is drawn: the nodes
   of the visible elements (skin.pt), or the visible elements in per-element
   mode. Hidden groups and the crop box change the range on purpose. Gauss
   point fields range over every point of the .dat block. */
/* the field on screen is CONTACT's STATUS: categories, not amounts */
static bool status_field(void) {
    return G.field_src == 0 && G.has_field && G.comp == CV_COMP_STATUS && !strcmp(G.field_name, "CONTACT");
}

/* a field whose 0 is no middle: COPEN (overclosure a few microns, gaps of a millimetre: a
   range made symmetric gives the overclosure and 0 one colour) and the status */
static bool one_sided(void) {
    if (G.field_src != 0 || strcmp(G.field_name, "CONTACT")) return false;
    int fi = find_field(G.step, "CONTACT");
    const cv_field_desc* d = fi >= 0 ? &G.frd.steps[G.step].fields[fi] : NULL;
    return G.comp == CV_COMP_STATUS || (d && G.comp >= 0 && G.comp < d->ncomp && !strcmp(d->comp[G.comp], "COPEN"));
}

const char* app_field_category(double v) {
    return status_field() ? app_cdisp_status_name(v) : NULL;
}

void app_refresh_range(void) {
    if (!G.has_field) return;
    const float* v = G.elem_mode ? G.elem_val : G.scalar;
    size_t n = G.elem_mode ? G.frd.n_elems : G.frd.n_nodes;
    const uint32_t* ids = NULL;             /* the subset actually shown, when not everything */
    const bool en = app_en_active();        /* element-nodal: both faces' values of every slot; the extremes' elements */
    if (en) {
        app_en_apply();
        app_en_values(&v, &n);
    } else if (G.field_src == 1) {
        if (app_nrec_active()) nrec_values(&v, &n); else gp_values(&v, &n);
    } else if (!G.elem_mode && G.skin.n_pt) {
        ids = G.skin.pt; n = G.skin.n_pt;
    }
    G.data_min = INFINITY; G.data_max = -INFINITY;
    G.min_at = G.max_at = UINT32_MAX;
    G.nan_count = 0;
    for (size_t k = 0; k < n; k++) {
        uint32_t i = ids ? ids[k] : (uint32_t)k;
        if (G.elem_mode && G.field_src != 1 && !en && G.vis && !G.vis[i]) continue;
        float x = v[i];
        if (x != x) { G.nan_count++; continue; }
        if (isinf(x)) continue;
        if (x < G.data_min) { G.data_min = x; G.min_at = i; }
        if (x > G.data_max) { G.data_max = x; G.max_at = i; }
    }
    if (!en && !G.elem_mode && G.field_src == 0 && G.scalar) {     /* the mass and reference nodes shown: in no element, in no skin */
        size_t ns;
        const uint32_t* sn = deck_range_nodes(&ns);
        if (ns) cv_sym_fold(v, G.frd.n_nodes, sn, ns, &G.data_min, &G.data_max, &G.min_at, &G.max_at);
    }
    if (G.min_at == UINT32_MAX) { G.data_min = 0; G.data_max = 1; }   /* nothing but NaN */
    if (en) {                                /* the elements the extremes are in (the view goes to an element) */
        if (G.min_at != UINT32_MAX) G.min_at = app_en_elem_of(G.min_at);
        if (G.max_at != UINT32_MAX) G.max_at = app_en_elem_of(G.max_at);
        G.ext_n = 0;
    } else refresh_extremes(v, ids, n);
    CV_ASSERT(G.min_at == UINT32_MAX || G.min_at < (en ? G.frd.n_elems : G.field_src == 1 ? n : G.elem_mode ? G.frd.n_elems : G.frd.n_nodes));
    CV_ASSERT(G.data_min <= G.data_max);
    refresh_markers();
    if (app_label_on(CV_LABEL_MINMAX)) app_label_changed();
    if (!G.range_lock) {
        G.rmin = G.data_min; G.rmax = G.data_max;
        if (G.center_zero && !one_sided()) cv_center_zero(&G.rmin, &G.rmax);
    }
}

/* smooth steps: the legend over both increments being blended, as a range of the data is set */
void app_range_union(float lo, float hi) {
    if (G.range_lock) return;
    G.rmin = lo; G.rmax = hi;
    if (G.center_zero && !one_sided()) cv_center_zero(&G.rmin, &G.rmax);
}

/* the .dat field's legend: "Mises (Gauss)", or recovered at the nodes "Mises (Avg: 75%)" / "(not averaged)" as Abaqus */
static void dat_label(void) {
    cv_field_desc d;
    char kind[96], head[64];
    const char* o = gp_desc(G.field_name, &d) ? opt_label(&d, G.comp) : "?";
    if (!app_nrec_active()) snprintf(kind, sizeof kind, "%s (Gauss)", o);
    else if (G.avg_pct <= 0) snprintf(kind, sizeof kind, "%s (not averaged)", o);
    else snprintf(kind, sizeof kind, "%s (Avg: %d%%)", o, (int)(G.avg_pct + 0.5f));
    snprintf(head, sizeof head, "%s", G.field_name);
    char* cut = strstr(head, " (");             /* "stresses (elem, integ.pnt.,sxx,...)": stresses */
    if (cut) *cut = 0;
    set_label(G.field_name, head, kind, G.field_name, G.comp);
}

/* the side or the averaging of an element-nodal result changed: the faces, the legend, the range */
void app_en_changed(void) {
    if (!G.loaded || !app_en_active()) return;
    app_select(G.field_name, G.comp);                  /* the label says which side and averaging */
}

/* the threshold or the averaging across materials changed: the faces, the legend and its range */
void app_nrec_changed(void) {
    if (!app_nrec_active()) return;
    dat_label();
    refresh_tri_values();
    app_refresh_range();
}

static void refresh_field_dat(void) {
    G.has_field = gp_refresh();
    cv_render_scalar(NULL, 0);                  /* no nodal values: nodes/edges go plain */
    nrec_compute();                             /* frees its values when the mode is off */
    if (G.has_field) {
        dat_label();
        if (app_nrec_active()) refresh_tri_values();    /* before the range: it applies the averaging */
        app_refresh_range();
    } else {
        char t[96];
        snprintf(t, sizeof t, "%s (not in this increment)", G.field_name);
        set_label(t, NULL, "", NULL, 0);
    }
    refresh_tri_values();
}

/* ---- comparison file ------------------------------------------------------------- */

void app_compare_close(void) {
    if (G.cmp_on) { cv_frd_free(&G.cmp); free(G.cmp.msgs.a); memset(&G.cmp.msgs, 0, sizeof G.cmp.msgs); cv_map_close(&G.cmp_map); }
    deck_compare_close();
    G.cmp_on = false; G.diff_mode = false; G.cmp_path[0] = 0;
}

bool app_compare_open(const char* path) {
    if (app_remote_refuse("compare")) return false;
    app_compare_close();
    if (!G.loaded) return false;
    if (!cv_map_open(&G.cmp_map, path)) { cv_msg_add(&G.msgs, 0, false, "compare: cannot open the file"); return false; }
    if (!cv_frd_parse(&G.cmp, G.cmp_map.data, G.cmp_map.size)) { cv_map_close(&G.cmp_map); cv_msg_add(&G.msgs, 0, false, "compare: out of memory"); return false; }
    bool same = G.cmp.n_nodes == G.frd.n_nodes &&
                memcmp(G.cmp.node_id, G.frd.node_id, (size_t)G.frd.n_nodes * sizeof(uint32_t)) == 0;
    if (!same) {
        cv_frd_free(&G.cmp); free(G.cmp.msgs.a); memset(&G.cmp.msgs, 0, sizeof G.cmp.msgs); cv_map_close(&G.cmp_map);
        cv_msg_add(&G.msgs, 0, false, "compare: the other file has different nodes; both runs need the same mesh");
        return false;
    }
    snprintf(G.cmp_path, sizeof G.cmp_path, "%s", path);
    deck_compare_open(path);
    G.cmp_on = true;
    G.diff_mode = true;
    refresh_field();
    return true;
}

/* ---- field / displacement refresh ----------------------------------------------- */

/* Gauss points: real values for a .dat field, interpolated nodal values otherwise */
void refresh_gauss(void) {
    if (G.field_src == 1) gp_refresh_geometry();
    else gp_build_nodal();
}

void app_gauss_changed(void) { refresh_gauss(); }

/* A - B: the same field and component of the comparison file at the same step
   index, subtracted node by node. Decoded on demand, not cached: a comparison
   is occasional. */
static bool subtract_compare(const cv_field_desc* d) {
    if (!G.diff_mode || !G.cmp_on || G.cmp.n_steps == 0) return false;
    int st = CV_MIN(G.step, G.cmp.n_steps - 1), bi = -1;
    for (int i = 0; i < G.cmp.steps[st].nfields; i++) if (!strcmp(G.cmp.steps[st].fields[i].name, d->name)) bi = i;
    if (bi < 0) return false;
    const cv_field_desc* db = &G.cmp.steps[st].fields[bi];
    float* vb = malloc((size_t)CV_MAX(G.cmp.n_nodes, 1) * (size_t)db->ncomp * sizeof(float));
    float* sb = malloc((size_t)CV_MAX(G.cmp.n_nodes, 1) * sizeof(float));
    if (!vb || !sb) { free(vb); free(sb); return false; }
    cv_frd_read_field(&G.cmp, db, vb, NULL);
    deck_compare_localize(&G.cmp, st, db, vb);
    units_apply(db->name, db->ncomp, vb, G.cmp.n_nodes);
    if (G.csys > 0 && G.comp >= 0 && cv_cyl_applies(db)) cv_cyl_values(db, G.cmp.xyz, G.cmp.n_nodes, G.csys - 1, G.csys_o, vb);
    cv_field_scalar(vb, db->ncomp, G.cmp.n_nodes, G.comp, sb);
    for (uint32_t i = 0; i < G.frd.n_nodes; i++) G.scalar[i] -= sb[i];
    free(vb); free(sb);
    return true;
}

/* ---- calculated field: a formula over the .frd fields (calc.h) -------------------- */

static const float* calc_get(void* ud, int step, int field) { return cache_get(step, field); }

/* the formula's values at every node of this step; false with the label saying why not */
static bool refresh_field_calc(void) {
    char t[96];
    snprintf(t, sizeof t, "= %s", G.calc_expr);
    if (!G.calc || !G.scalar || !G.elem_val) { set_label(t, NULL, "", NULL, 0); return false; }
    if (!cv_calc_eval(G.calc, &G.frd, G.step, calc_get, NULL, NULL, 0, G.scalar)) {
        const char* m = cv_calc_missing(G.calc);
        char why[64];
        if (m[0]) snprintf(why, sizeof why, "(%s not in this step)", m);
        else snprintf(why, sizeof why, "(out of memory)");
        set_label(t, NULL, why, NULL, 0);
        return false;
    }
    cv_elem_mean(&G.frd, G.scalar, G.elem_val);
    set_label(t, NULL, "", NULL, 0);
    return true;
}

bool app_calc_set(const char* expr) {
    if (!G.loaded) {                     /* kept for the next file */
        snprintf(G.calc_expr, sizeof G.calc_expr, "%s", expr);
        return false;
    }
    cv_calc* c = cv_calc_compile(&G.frd, expr, G.calc_err, sizeof G.calc_err);
    if (!c) return false;
    cv_calc_free(G.calc);
    G.calc = c;
    if (expr != G.calc_expr) snprintf(G.calc_expr, sizeof G.calc_expr, "%s", expr);
    G.field_src = 2;
    G.field_name[0] = 0;
    G.comp = 0;
    G.range_lock = false;
    refresh_field();
    return true;
}

/* ---- the formula library (calclib.h): a text file, loaded on first use ----------------- */

static cv_calclib g_lib;
static bool       g_lib_loaded;
static char       g_lib_path[1024];

static void lib_persist(void) {
    if (g_lib_path[0] && !cv_calclib_save(&g_lib, g_lib_path)) cv_msg_add(&G.msgs, 0, false, "formulas: could not write the library file");
}

const cv_calclib* app_formulas(void) {
    if (g_lib_loaded) return &g_lib;
    g_lib_loaded = true;
    if (O.formula_lib) snprintf(g_lib_path, sizeof g_lib_path, "%s", O.formula_lib);
    else cv_calclib_default_path(g_lib_path, sizeof g_lib_path);
    int bad = 0;
    if (g_lib_path[0] && !cv_calclib_load(&g_lib, g_lib_path, &bad)) cv_msg_add(&G.msgs, 0, false, "formulas: the library file could not be read");
    if (bad) {
        char m[160];
        snprintf(m, sizeof m, "formulas: %d invalid line%s in %s skipped", bad, bad == 1 ? "" : "s", g_lib_path);
        cv_msg_add(&G.msgs, 0, false, m);
    }
    return &g_lib;
}

bool app_formula_save(const char* name, const char* expr) {
    app_formulas();
    if (!cv_calclib_set(&g_lib, name, expr)) return false;
    lib_persist();
    return true;
}

void app_formula_delete(int i) {
    app_formulas();
    cv_calclib_remove(&g_lib, i);
    lib_persist();
}

void app_formulas_import(const char* path) {
    app_formulas();
    char m[1200];
    int bad = 0, dup = 0, first = 0;
    FILE* f = cv_fopen(path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        char* t = sz >= 0 && sz < (1 << 22) ? malloc((size_t)sz + 1) : NULL;
        if (t) {
            t[fread(t, 1, (size_t)sz, f)] = 0;
            int add = cv_calclib_merge(&g_lib, t, &dup, &bad, &first);
            snprintf(m, sizeof m, "formulas: %d imported from %s, %d already there", add, path, dup);
            cv_msg_add(&G.msgs, 0, false, m);
            if (bad) {
                snprintf(m, sizeof m, "formulas: %d invalid line%s skipped (the first is line %d)", bad, bad == 1 ? "" : "s", first);
                cv_msg_add(&G.msgs, 0, false, m);
            }
            if (add) lib_persist();
            snprintf(G.note, sizeof G.note, "%d formulas imported", add);
            G.note_t = cv_now();
            free(t);
        } else cv_msg_add(&G.msgs, 0, false, "formulas: the file is too large");
        fclose(f);
    } else {
        snprintf(m, sizeof m, "formulas: cannot read %s", path);
        cv_msg_add(&G.msgs, 0, false, m);
    }
}

void app_formulas_export(void) {
    app_formulas();
    char base[1024], path[1100];
    snprintf(base, sizeof base, "%s", G.loaded ? G.path : g_lib_path);
    char* dot = strrchr(base, '.');
    char* sep = cv_last_sep(base);
    if (dot && (!sep || dot > sep)) *dot = 0;
    snprintf(path, sizeof path, "%s_formulas.txt", base);
    bool ok = cv_calclib_save(&g_lib, path);
    snprintf(G.note, sizeof G.note, ok ? "saved %s" : "could not write %s", path);
    G.note_t = cv_now();
    cv_msg_add(&G.msgs, 0, false, G.note);
    if (ok) CV_EXPORTED(path);
}

/* ---- failure criteria over the stresses (app_fail.c) ---------------------------------- */

static bool refresh_field_fail(void) {
    char t[64], why[128], kind[64];
    snprintf(t, sizeof t, "Failure %s", cv_fc_title(G.fail_crit));
    bool ok = fail_eval_field(why, sizeof why);
    snprintf(kind, sizeof kind, "%s%s", fail_out_name(G.fail_out), G.fail_out == CV_FO_ANGLE ? " [deg]" : "");
    if (!ok) { set_label(t, NULL, why, NULL, 0); return false; }
    if (why[0]) {                                     /* shown, but some materials are left out */
        char k2[200];
        snprintf(k2, sizeof k2, "%s %s", kind, why);
        set_label(t, NULL, kind, NULL, 0);
        snprintf(G.field_label, sizeof G.field_label, "%s %s", t, k2);
        snprintf(G.legend_lines[2], sizeof G.legend_lines[2], "%s", why);
    } else set_label(t, NULL, kind, NULL, 0);
    return true;
}

void app_fail_set(int crit, int out) {
    G.fail_crit = CV_MAX(0, CV_MIN(crit, CV_FC_N - 1));
    G.fail_out = CV_MAX(0, CV_MIN(out, CV_FO_N - 1));
    G.field_src = 3;
    G.field_name[0] = 0;
    G.comp = 0;
    G.range_lock = false;
    refresh_field();
}

/* ---- mesh quality (app_mesh.c) ------------------------------------------------------- */

static bool refresh_field_mesh(void) {
    char why[64], kind[64];
    const char* u = mesh_unit(G.mesh_q);
    bool ok = mesh_eval_field(why, sizeof why);
    snprintf(kind, sizeof kind, "%s", ok ? cv_mq(G.mesh_q)->name : why);
    set_label("Mesh", NULL, kind, NULL, 0);
    if (ok && u[0]) {
        snprintf(G.field_label, sizeof G.field_label, "Mesh %s [%s]", kind, u);
        snprintf(G.legend_lines[2], sizeof G.legend_lines[2], "[%s]", u);
    }
    const char* note = mesh_note();                  /* what was measured: the .inp's shells, or a hint */
    if (ok && note[0]) {
        size_t o = strlen(G.legend_lines[2]);
        snprintf(G.legend_lines[2] + o, sizeof G.legend_lines[2] - o, "%s%s", o ? " " : "", note);
    }
    return ok;
}

void app_mesh_set(int q) {
    G.mesh_q = CV_MAX(0, CV_MIN(q, CV_MQ_N - 1));
    G.field_src = 4;
    G.field_name[0] = 0;
    G.comp = 0;
    G.range_lock = false;
    G.elem_mode = true;                              /* a property of the element: flat */
    refresh_field();
}

int app_field_comps(uint32_t node, char names[][12], float* vals, int max) {
    if (!G.loaded || G.field_src != 0 || node >= G.frd.n_nodes) return 0;
    int fi = find_field(G.step, G.field_name);
    const float* v = fi >= 0 ? cache_get(G.step, fi) : NULL;
    if (!v) return 0;
    const cv_field_desc* d = &G.frd.steps[G.step].fields[fi];
    int n = CV_MIN(d->ncomp, max);
    for (int c = 0; c < n; c++) { memcpy(names[c], d->comp[c], 12); vals[c] = v[(size_t)node * d->ncomp + c]; }
    return n;
}

/* an element-nodal entry (Stress, Shell stress, or a field of the kind): the labels; the values are app_enodal.c's.
   Nothing per node exists, so G.scalar says so with NaN and what needs nodal values shows nothing. */
static bool refresh_field_en(int fi) {
    const cv_step* st = &G.frd.steps[G.step];
    const cv_field_desc* d = &st->fields[fi];
    char t[64], kind[96];
    bool ok = app_en_compute(G.step, fi);
    if (G.scalar) for (uint32_t i = 0; i < G.frd.n_nodes; i++) G.scalar[i] = NAN;
    if (!ok) {
        snprintf(t, sizeof t, "%s (cannot be shown)", cv_en_title(st, fi));
        set_label(t, NULL, "", NULL, 0);
        return false;
    }
    snprintf(kind, sizeof kind, "%s", opt_label(d, G.comp));
    if (app_en_has_shells() && G.en_side != CV_EN_BOTH) {
        size_t o = strlen(kind);
        snprintf(kind + o, sizeof kind - o, " (%s)", G.en_side == CV_EN_TOP ? "top" : "bottom");
    }
    if (G.en_avg != CV_EN_AVG_NONE && deck_get()) {
        size_t o = strlen(kind);
        snprintf(kind + o, sizeof kind - o, " (avg %s)", G.en_avg == CV_EN_AVG_SCALAR ? "scalars" : "components");
    }
    const char* title = cv_en_title(st, fi);
    set_label(title, NULL, kind, d->name, G.comp);
    return true;
}

/* What is drawn on top of the mesh at the nodes' places and carries the displacement with it
   (G.disp, G.disp2). Rebuilt once the shape is set: a step, and again when smooth steps move to
   another segment (app_interp.c), where the glyphs' own disp2 then follows t on the GPU. */
void app_shape_overlays_refresh(void) {
    refresh_gauss();
    refresh_vectors();
    refresh_tensors();
    refresh_traj();
    refresh_lin();
    refresh_path();
    app_label_changed();
}

void refresh_field(void) {
    app_en_stop();
    if (G.field_src == 1) { refresh_field_dat(); return; }
    int fi = G.field_src >= 2 ? -1 : find_field(G.step, G.field_name);
    if (fi >= 0 && G.field_src == 0) {                 /* a field folded into Stress: the entry's head shows */
        int h = app_en_head(&G.frd.steps[G.step], fi);
        if (h != fi) { fi = h; snprintf(G.field_name, sizeof G.field_name, "%s", G.frd.steps[G.step].fields[fi].name); }
    }
    G.has_field = (G.field_src == 2 && refresh_field_calc()) || (G.field_src == 3 && refresh_field_fail())
               || (G.field_src == 4 && refresh_field_mesh());
    const bool en = fi >= 0 && G.en_on && G.frd.steps[G.step].fields[fi].elnod;
    if (en) {
        G.has_field = refresh_field_en(fi);
    } else if (fi >= 0) {
        const cv_field_desc* d = &G.frd.steps[G.step].fields[fi];
        const float* vals = cache_get(G.step, fi);
        if (vals && G.scalar && G.elem_val) {
            CV_ASSERT(d->ncomp >= 1 && d->ncomp <= CV_MAX_COMP);
            CV_ASSERT(G.comp < d->ncomp);
            float* tv = G.comp >= 0 ? to_csys(d, &G.frd, vals) : NULL;   /* invariants need no turning */
            cv_field_scalar(tv ? tv : vals, d->ncomp, G.frd.n_nodes, G.comp, G.scalar);
            free(tv);
            if (G.comp == CV_COMP_STATUS && !strcmp(d->name, "CONTACT") && !app_cdisp_status_field(G.scalar))
                for (uint32_t i = 0; i < G.frd.n_nodes; i++) G.scalar[i] = NAN;
            bool diff = subtract_compare(d);
            cv_elem_mean(&G.frd, G.scalar, G.elem_val);
            G.has_field = true;
            char t[64];
            snprintf(t, sizeof t, "%s%s", diff ? "A-B " : "", d->name);
            set_label(t, NULL, opt_label(d, G.comp), d->name, G.comp);
            if (strcmp(cv_field_title(d->name), d->name)) {       /* STRPOS: the legend says top / bottom */
                snprintf(G.field_label, sizeof G.field_label, "%s%s%s", cv_field_title(d->name), strlen(opt_label(d, G.comp)) ? " " : "", opt_label(d, G.comp));
                snprintf(G.legend_lines[0], sizeof G.legend_lines[0], "%s", cv_field_title(d->name));
            }
        }
    }
    if (!G.has_field) {
        if (G.field_src >= 2 || en) {}    /* the label says why */
        else if (G.field_name[0]) {
            char t[96];
            snprintf(t, sizeof t, "%s (not in this step)", G.field_name);
            set_label(t, NULL, "", NULL, 0);
        } else set_label("", NULL, "", NULL, 0);
        cv_render_scalar(NULL, 0);
        refresh_markers();
    } else {
        app_refresh_range();                        /* t = 0 keeps increment 1's range, then shows nothing yet */
        if (G.at_t0 && !en && G.field_src != 4) {
            for (uint32_t i = 0; i < G.frd.n_nodes; i++) if (G.scalar[i] == G.scalar[i]) G.scalar[i] = 0.f;
            if (G.elem_val) for (uint32_t e = 0; e < G.frd.n_elems; e++) if (G.elem_val[e] == G.elem_val[e]) G.elem_val[e] = 0.f;
        }
        if (G.step_t > 0 && !en) { double t = cv_pnow(); app_interp_field(); cv_padd(CV_PF_INTERP_FIELD, cv_pnow() - t); }   /* between two increments: the field blended */
        if (en) cv_render_scalar(NULL, 0);          /* no nodal values: nodes and edges go plain */
        else cv_render_scalar(G.scalar, G.frd.n_nodes);
    }
    G.field_gen++;
    if (!app_interp_defer) {                  /* a smooth segment rebuilds these once, with the blend (app_shape_follow) */
        refresh_tri_values();
        app_shape_overlays_refresh();
    }
    if (deck_loaded()) deck_refresh_symbols();   /* masses and spiders take the field's colours */
    refresh_hist();
    refresh_integ();
    app_sel_field_changed();               /* the extremes over the selection, in this field */
    app_label_changed();                  /* values and the field they show */
}

/* The imaginary part of a steady-state response: G.disp2 = -DISPI, so the shape at
   phase wt is DISP cos wt + disp2 sin wt. */
static void refresh_disp2(void) {
    int fi = find_field(G.step, "DISPI");
    const float* v = fi >= 0 ? cache_get(G.step, fi) : NULL;
    G.harmonic = false;
    const float raw = units_len_raw();
    if (!v || !G.disp || G.frd.steps[G.step].fields[fi].ncomp < 3) {
        free(G.disp2); G.disp2 = NULL;
        cv_render_displacement2(NULL, 0);
        return;
    }
    int nc = G.frd.steps[G.step].fields[fi].ncomp;
    if (!G.disp2) G.disp2 = malloc((size_t)G.frd.n_nodes * 3 * sizeof(float));
    if (!G.disp2) { cv_render_displacement2(NULL, 0); return; }
    for (uint32_t i = 0; i < G.frd.n_nodes; i++)
        for (int k = 0; k < 3; k++) {
            float x = v[(size_t)i * nc + k];
            G.disp2[3 * i + k] = (x == x && !isinf(x)) ? -x * raw : 0.f;
        }
    cv_render_displacement2(G.disp2, G.frd.n_nodes);
    G.harmonic = true;
}

static void refresh_disp(void) {
    G.field_gen++; G.disp_gen++;
    int fi = find_field(G.step, "DISP");
    const float* v = fi >= 0 ? cache_get(G.step, fi) : NULL;
    if (!v || G.frd.steps[G.step].fields[fi].ncomp < 3) {
        free(G.disp); G.disp = NULL;
        cv_render_displacement(NULL, 0);
        refresh_disp2();
        app_rep_refresh();
        return;
    }
    int nc = G.frd.steps[G.step].fields[fi].ncomp;
    const float raw = units_len_raw();   /* the shape in model units, whatever DISP is shown in */
    if (!G.disp) G.disp = malloc((size_t)G.frd.n_nodes * 3 * sizeof(float));
    if (!G.disp) { cv_render_displacement(NULL, 0); return; }
    for (uint32_t i = 0; i < G.frd.n_nodes; i++)
        for (int k = 0; k < 3; k++) {
            float x = v[(size_t)i * nc + k];
            G.disp[3 * i + k] = (x == x && !isinf(x) && !G.at_t0) ? x * raw : 0.f;   /* no data = no motion */
        }
    cv_render_displacement(G.disp, G.frd.n_nodes);
    refresh_disp2();
    app_rep_refresh();
    /* A mode shape's amplitude is arbitrary (CalculiX mass-normalises it), so in
       auto mode each modal increment is scaled on its own to ~10% of the model;
       every other increment keeps the one true-scale factor. */
    if (G.deform_auto) {
        if (G.frd.steps[G.step].modal) {
            float peak = 0;
            for (uint32_t i = 0; i < G.frd.n_nodes; i++) {
                const float* d = G.disp + 3 * i;
                float m = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (m > peak) peak = m;
            }
            G.deform_scale = peak > 0 ? 0.1f * G.diag / peak : 1.f;
        } else {
            /* The auto scale comes from the last step's DISP (the one decoded at load). A run whose
               last increment moved less than an earlier one (a nut turned back to its start, an
               unloading) would blow the earlier one up: once an increment shows more than the
               target, the scale comes down to it, and stays (never below 1) */
            if (G.auto_scale > 1.f) {
                float peak = 0;
                for (uint32_t i = 0; i < G.frd.n_nodes; i++) {
                    const float* d = G.disp + 3 * i;
                    float m = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
                    if (m > peak) peak = m;
                }
                peak = sqrtf(peak);
                if (peak * G.auto_scale > 0.15f * G.diag) G.auto_scale = cv_auto_deform(peak, G.diag);
            }
            G.deform_scale = G.auto_scale;
        }
    }
}


/* a served model: the increment is entered once its shape and shown field are here */
static bool step_ready(int s) {
    if (!app_remote()) return true;
    if (s != G.step) app_remote_step_changed();
    const char* name[2] = { "DISP", G.field_src == 0 ? G.field_name : "" };
    bool ready = true;
    for (int k = 0; k < 2; k++) {
        const int fi = name[k][0] ? find_field(s, name[k]) : -1;
        if (fi < 0 || cache_has(s, fi)) continue;
        const cv_field_desc* d = &G.frd.steps[s].fields[fi];
        if (!shell_field(d) && !(d->elnod && s == G.step)) ready &= app_remote_want((uint32_t)d->data_off);
    }
    return ready;
}

/* t_zero: show the unloaded state of increment s's run (zero displacement, zero field) */
void app_set_step_t0(int s, bool t_zero) {
    if (!G.loaded || G.frd.n_steps == 0) return;
    if (s < 0) s = 0;
    if (s >= G.frd.n_steps) s = G.frd.n_steps - 1;
    if (!step_ready(s)) { app_remote_defer(s, t_zero); return; }
    G.step = s;
    G.step_t = 0.f;                       /* a real position; app_interp_set puts the fraction back */
    G.at_t0 = t_zero && app_t0_ok();
    { double t = cv_pnow(); refresh_disp(); cv_padd(CV_PF_DISP, cv_pnow() - t); }
    if (!app_interp_defer) deck_refresh_highlight();             /* highlights move with the shape (deferred: app_shape_follow) */
    view_bounds();                       /* depth range follows the moving shape */
    { double t = cv_pnow(); refresh_field(); cv_padd(CV_PF_FIELD, cv_pnow() - t); }
    G.probe_on = false;
}

/* an increment, leaving t = 0 (a click on a plot, find, history); a refresh of the same one keeps it */
void app_set_step(int s) { app_set_step_t0(s, false); }
void app_step_refresh(void) { app_set_step_t0(G.step, G.at_t0); }

void app_select_src(const char* field, int comp, int src) {
    G.field_src = src;
    if (src == 1) G.show_gp = true;             /* a .dat field only lives on the points */
    app_select(field, comp);
}

void app_select(const char* field, int comp) {
    if (G.field_src >= 2 && field[0]) G.field_src = 0;   /* a named field is a .frd one; "" keeps the formula */
    char f[sizeof G.field_name];                        /* field may be G.field_name itself */
    snprintf(f, sizeof f, "%s", field);
    memcpy(G.field_name, f, sizeof f);
    G.comp = comp;
    G.range_lock = false;
    refresh_field();
    app_cdisp_field_chosen(G.field_name, G.comp);   /* a CONTACT component colours the contact display too */
}

/* ---- a field the user chose: it shows on the faces at once (#26) ----------------- */

void app_faces_show_field(void) {
    if (G.faces_mode != FM_FIELD) app_set_faces_mode(FM_FIELD);
}

void app_pick_field(const char* field, int comp, int src) { app_select_src(field, comp, src); app_faces_show_field(); }
bool app_pick_calc(const char* expr) {
    if (!app_calc_set(expr)) return false;
    app_faces_show_field();
    return true;
}
void app_pick_fail(int crit, int out) { app_fail_set(crit, out); app_faces_show_field(); }
void app_pick_mesh(int q) { app_mesh_set(q); app_faces_show_field(); }

void app_set_elem_mode(bool on) {
    G.elem_mode = on;
    refresh_field();
}

void app_colormap(int cm) {
    G.cmap = cm;
    cv_render_colormap(cm, G.legend_reverse, G.legend_grey);
}

void app_cmap_rgb(float t, float rgb[3]) {
    cv_colormap_rgb(G.cmap, G.legend_reverse ? 1.f - t : t, rgb);
    if (G.legend_grey) rgb[0] = rgb[1] = rgb[2] = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
}

void app_legend_fmt(char* out, size_t n, double v) {
    if (v != v) { snprintf(out, n, "-"); return; }
    const char* cat = fabs(v - floor(v + 0.5)) < 1e-3 ? app_field_category(v) : NULL;
    if (cat) { snprintf(out, n, "%s", cat); return; }
    if (G.legend_fmt == 1) {                 /* fixed decimals, unless the range is too small to show any: scientific then */
        double big = CV_MAX(fabs(G.rmin), fabs(G.rmax));
        if (big > 0 && big < pow(10.0, 1 - G.legend_decimals)) snprintf(out, n, "%.*e", G.legend_decimals, v);
        else snprintf(out, n, "%.*f", G.legend_decimals, v);
        return;
    }
    if (G.legend_fmt == 2) { snprintf(out, n, "%.*e", G.legend_decimals, v); return; }
    double a = fabs(v);
    if (a != 0 && (a < 1e-3 || a >= 1e5)) snprintf(out, n, "%.3e", v);
    else snprintf(out, n, "%.4g", v);
}
