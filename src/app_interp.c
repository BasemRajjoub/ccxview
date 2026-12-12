/* app_interp.c -- smooth steps: the step bar and Play between two increments (interp.h).
   The shape rides on the second displacement the shader already has: G.disp is increment k
   (as always), G.disp2 = DISP(k+1) - DISP(k) and G.step_t is its weight, so the GPU draws
   DISP(k) + t (DISP(k+1) - DISP(k)) and nothing is decoded or uploaded per frame for it.
   The shown scalar is blended on the CPU from two buffers kept while t moves within one
   segment; the legend covers both increments so the colours do not flicker. What is not
   blended (vectors, tensors, trajectories, contact, labels, probe values) stays on increment k. */
#include "app_int.h"
#include "symnodes.h"
#include "interp.h"
#include "steppos.h"
#include <math.h>

static float *bufA, *bufB, *elA, *elB;     /* the scalar of position k and k+1 (nodes), their element means */
static size_t cap_n, cap_e;
static float loA, hiA, loB, hiB;           /* the ranges of the two: the legend slides from one to the other */
static bool have;                          /* bufA / bufB match the shown segment and field */

bool app_interp_on(void) { return G.loaded && G.smooth_steps && G.interp_n >= 2 && app_step_count() >= 2; }

double app_interp_pos(void) { return app_step_pos() + (double)G.step_t; }

static bool step_harmonic(int s) { return find_field(s, "DISPI") >= 0; }   /* a steady-state response */

bool app_interp_seg_ok(int pos) {
    int cnt = app_step_count();
    if (pos < 0 || pos + 1 >= cnt) return false;
    int s1, s2; bool z1, z2;
    cv_steppos_decode(app_t0_ok(), G.frd.n_steps, pos, &s1, &z1);
    cv_steppos_decode(app_t0_ok(), G.frd.n_steps, pos + 1, &s2, &z2);
    if (step_harmonic(s1) || step_harmonic(s2)) return false;           /* real and imaginary parts: never */
    bool m1 = !z1 && G.frd.steps[s1].modal, m2 = !z2 && G.frd.steps[s2].modal;
    if (m1 != m2) return false;                                         /* a static increment and a mode shape */
    return !m1 || G.interp_modes;                                       /* two mode shapes: a morph, if wanted */
}

/* the increment the next position shows */
static int next_step(void) {
    int s; bool z;
    cv_steppos_decode(app_t0_ok(), G.frd.n_steps, app_step_pos() + 1, &s, &z);
    return s;
}

/* the shape: G.disp2 = DISP(k+1) - DISP(k), weighted by step_t in tick_anim */
static void shape_blend(void) {
    int fi = find_field(next_step(), "DISP");
    const float* v = fi >= 0 ? cache_get(next_step(), fi) : NULL;
    int nc = fi >= 0 ? G.frd.steps[next_step()].fields[fi].ncomp : 0;
    if (!v || nc < 3 || !G.disp) { free(G.disp2); G.disp2 = NULL; cv_render_displacement2(NULL, 0); return; }
    if (!G.disp2) G.disp2 = malloc((size_t)G.frd.n_nodes * 3 * sizeof(float));
    if (!G.disp2) { cv_render_displacement2(NULL, 0); return; }
    const float raw = units_len_raw();
    for (uint32_t i = 0; i < G.frd.n_nodes; i++)
        for (int k = 0; k < 3; k++) {
            float x = v[(size_t)i * nc + k];
            G.disp2[3 * i + k] = ((x == x && !isinf(x)) ? x * raw : 0.f) - G.disp[3 * i + k];
        }
    cv_render_displacement2(G.disp2, G.frd.n_nodes);
}

/* the scalar of the shown field in increment `step`, the way refresh_field makes it; false: cannot */
static bool scalar_of(int step, float* out) {
    int f0 = find_field(G.step, G.field_name), f1 = find_field(step, G.field_name);
    if (f0 < 0 || f1 < 0) return false;
    const cv_field_desc *d0 = &G.frd.steps[G.step].fields[f0], *d = &G.frd.steps[step].fields[f1];
    if (d->ncomp != d0->ncomp || d->elnod || G.comp == CV_COMP_STATUS) return false;
    const float* vals = cache_get(step, f1);
    if (!vals) return false;
    float* tv = G.comp >= 0 ? to_csys(d, &G.frd, vals) : NULL;
    cv_field_scalar(tv ? tv : vals, d->ncomp, G.frd.n_nodes, G.comp, out);
    free(tv);
    return true;
}

static bool grow(void) {
    if (cap_n >= G.frd.n_nodes && cap_e >= G.frd.n_elems && bufA) return true;
    free(bufA); free(bufB); free(elA); free(elB);
    cap_n = G.frd.n_nodes; cap_e = G.frd.n_elems;
    bufA = malloc(CV_MAX(cap_n, 1) * sizeof(float)); bufB = malloc(CV_MAX(cap_n, 1) * sizeof(float));
    elA = malloc(CV_MAX(cap_e, 1) * sizeof(float)); elB = malloc(CV_MAX(cap_e, 1) * sizeof(float));
    return bufA && bufB && elA && elB;
}

/* G.scalar (and the element means) at the shown t, from the two buffers. The legend's range slides
   from increment k's to k+1's with t, so the colours glide with no jump at either end. */
static void blend_fill(void) {
    cv_interp_blend(bufA, bufB, G.step_t, G.scalar, G.frd.n_nodes);
    if (G.elem_val) cv_elem_mean(&G.frd, G.scalar, G.elem_val);
    app_refresh_range();                        /* the extremes and their markers of what is shown */
    float t = G.step_t;
    app_range_union(loA + t * (loB - loA), hiA + t * (hiB - hiA));   /* unless locked */
}

bool app_interp_field(void) {
    have = false;
    if (!G.has_field || !G.scalar || G.field_src != 0 || app_en_active() || (G.diff_mode && G.cmp_on)) return false;
    if (!grow()) return false;
    memcpy(bufA, G.scalar, G.frd.n_nodes * sizeof(float));      /* increment k, as refresh_field made it (t = 0: zeros) */
    if (!scalar_of(next_step(), bufB)) return false;
    bool ok;
    if (G.elem_mode && G.elem_val) {            /* the legend of an element-mean view covers the means */
        cv_elem_mean(&G.frd, bufA, elA); cv_elem_mean(&G.frd, bufB, elB);
        ok = cv_interp_range(elA, elA, NULL, G.frd.n_elems, &loA, &hiA) && cv_interp_range(elB, elB, NULL, G.frd.n_elems, &loB, &hiB);
    } else {
        const bool sub = !G.elem_mode && G.skin.n_pt;
        const uint32_t* ids = sub ? G.skin.pt : NULL;
        size_t n = sub ? G.skin.n_pt : G.frd.n_nodes;
        ok = cv_interp_range(bufA, bufA, ids, n, &loA, &hiA) && cv_interp_range(bufB, bufB, ids, n, &loB, &hiB);
    }
    if (!ok) return false;
    if (!G.elem_mode) {                         /* the mass and reference nodes shown count in both ends' ranges */
        size_t ns;
        const uint32_t* sn = deck_range_nodes(&ns);
        cv_sym_fold(bufA, G.frd.n_nodes, sn, ns, &loA, &hiA, NULL, NULL);
        cv_sym_fold(bufB, G.frd.n_nodes, sn, ns, &loB, &hiB, NULL, NULL);
    }
    have = true;
    blend_fill();
    return true;
}

/* t moved within the segment already set up: blend again and show it */
static void t_changed(bool fill) {
    if (have) {
        if (fill) blend_fill();
        cv_render_scalar(G.scalar, G.frd.n_nodes);
        if (G.elem_mode) refresh_tri_values();
        if (deck_sym_colored()) deck_refresh_symbols();      /* the symbols' colours glide with the field */
    }
    view_bounds();
    G.field_gen++;
}

/* The overlays were built with app_set_pos, before G.disp2 existed: once per segment they are
   built again with it, and the GPU moves them with t as it does the mesh. */
static void app_shape_follow(void) {
    refresh_tri_values();                       /* per-element faces, element-nodal faces */
    refresh_markers();                          /* the min / max balls */
    deck_refresh_highlight();                   /* loads, supports, discrete elements, links, highlights, selection, contact */
    app_shape_overlays_refresh();
}

void app_interp_set(double p) {
    int cnt = app_step_count(), pos; float t;
    if (cnt < 1) return;
    cv_interp_split(p, cnt, &pos, &t);
    if (!app_interp_on() || t <= 0.f || !app_interp_seg_ok(pos)) {
        if (t > 0.f) pos = cv_interp_nearest(p, cnt);       /* no blending here: the nearest increment */
        if (pos != app_step_pos() || G.step_t > 0.f) app_set_pos(pos);
        return;
    }
    if (G.step_t > 0.f && pos == app_step_pos() && have) { G.step_t = t; t_changed(true); return; }
    app_set_pos(pos);                           /* the full refresh of the lower increment; step_t is 0 */
    G.step_t = t;
    shape_blend();
    app_shape_follow();                         /* what sits on the shape: on the blend, not on increment k */
    app_interp_field();                         /* blends G.scalar at t; shown by t_changed */
    t_changed(false);
}

/* Play, smooth: time moves p on; a frame that took long just lands further on (nothing queues),
   and the next change waits as long again as the last one took, as the discrete Play does */
void app_interp_play(double now) {
    static double p, shown = -1, target = -1, last, cost;
    if (G.last_tick == 0) { G.last_tick = now; p = app_interp_pos(); shown = target = p; return; }
    double dt = now - G.last_tick;
    G.last_tick = now;
    if (fabs(app_interp_pos() - shown) > 1e-6) p = app_interp_pos();       /* moved by hand meanwhile */
    int cnt = app_step_count();
    int done;
    /* every frame: one sub-step per tick, however long the last one took; no skipping, the clock just slows */
    bool all = G.play_all_frames;
    if (all) {
        double slot = G.interp_sec / CV_MAX(G.interp_n, 1);
        if (now - last < slot) return;
        last = now;
        dt = slot;
    }
    p = cv_interp_play(p, dt, G.interp_sec, cnt, G.play_mode, &G.play_dir, &done);
    double q = cv_interp_quant(CV_MIN(p, (double)(cnt - 1)), G.interp_n);
    if (fabs(q - target) < 1e-9 || (!all && now - last < 2.0 * cost)) {
        if (done && fabs(target - (cnt - 1)) < 1e-9) G.playing = false;      /* once: the end is on screen */
        return;
    }
    last = now;
    app_interp_set(q);
    target = q;
    shown = app_interp_pos();
    cost = CV_MIN(cv_now() - now, 1.0);
    if (done && q >= cnt - 1 - 1e-9) G.playing = false;
}

/* the numbers are the ones of the "n/N" the step bar shows (the list's order, not the solver's increment) */
void app_interp_info(char* out, size_t n) {
    out[0] = 0;
    if (G.step_t <= 0.f) return;
    int s2 = next_step(), pct = (int)(G.step_t * 100.f + 0.5f);
    if (G.at_t0) snprintf(out, n, "t=0 -> inc %d, %d%%", s2 + 1, pct);
    else snprintf(out, n, "inc %d -> %d, %d%%", G.step + 1, s2 + 1, pct);
}
