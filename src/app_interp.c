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
#include "prof.h"
#include "steppos.h"
#include <math.h>

static float *bufA, *bufB, *elA, *elB;     /* the scalar of position k and k+1 (nodes), their element means */
static size_t cap_n, cap_e;
static float loA, hiA, loB, hiB;           /* the ranges of the two: the legend slides from one to the other */
static bool have;                          /* bufA / bufB match the shown segment and field */
static bool seg_ready;                     /* the blend of the current segment is set up (app_set_pos + overlays) */
bool app_interp_defer;                     /* set while a segment's app_set_pos runs: overlays wait for app_shape_follow */
static bool sk_set, sk_autos;              /* the deformation state shape_blend was built for */
static float sk_scale, sk_auto;
static int sk_step;
static void shape_key(void) { sk_set = true; sk_autos = G.deform_auto; sk_scale = G.deform_scale; sk_auto = G.auto_scale; sk_step = G.step; }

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
    return (!m1 && !m2) || G.interp_modes;                              /* a mode shape (also against a static step) morphs, if wanted */
}

/* the increment the next position shows */
static int next_step(void) {
    int s; bool z;
    cv_steppos_decode(app_t0_ok(), G.frd.n_steps, app_step_pos() + 1, &s, &z);
    return s;
}

/* the scale a step's DISP is drawn with under auto deformation, as refresh_disp sets it:
   a mode shape by its own peak (~10 % of the model), a static step by auto_scale */
static float step_disp_scale(int s, float peak) {
    if (!G.deform_auto) return G.deform_scale;
    if (G.frd.steps[s].modal) return peak > 0.f ? 0.1f * G.diag / peak : 1.f;
    float sc = G.auto_scale;
    if (sc > 1.f && peak * sc > 0.15f * G.diag) sc = cv_auto_deform(peak, G.diag);
    return sc;
}

/* the shape: G.disp2 = DISP(k+1) * scale(k+1)/scale(k) - DISP(k), weighted by step_t in
   tick_anim, so the blend runs between the two shapes as each is drawn (a static step
   and a mode shape have very different auto scales: raw DISP(k+1) - DISP(k) would be
   blown up by the static step's factor). Manual deformation scale: ratio 1, as before. */
static void shape_blend(void) {
    double pt = cv_pnow();
    int next = next_step();
    shape_key();
    int fi = find_field(next, "DISP");
    const float* v = fi >= 0 ? cache_get(next, fi) : NULL;
    int nc = fi >= 0 ? G.frd.steps[next].fields[fi].ncomp : 0;
    if (!v || nc < 3 || !G.disp) { free(G.disp2); G.disp2 = NULL; cv_render_displacement2(NULL, 0); cv_padd(CV_PF_SHAPE_BLEND, cv_pnow() - pt); return; }
    if (!G.disp2) G.disp2 = malloc((size_t)G.frd.n_nodes * 3 * sizeof(float));
    if (!G.disp2) { cv_render_displacement2(NULL, 0); cv_padd(CV_PF_SHAPE_BLEND, cv_pnow() - pt); return; }
    const float raw = units_len_raw();
    float ratio = 1.f;
    if (G.deform_auto && G.deform_scale > 0.f) {
        float peak = 0.f;
        for (uint32_t i = 0; i < G.frd.n_nodes; i++) {
            float x[3];
            for (int k = 0; k < 3; k++) {
                float d = v[(size_t)i * nc + k];
                x[k] = (d == d && !isinf(d)) ? d * raw : 0.f;
            }
            float m = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
            if (m > peak) peak = m;
        }
        ratio = step_disp_scale(next, peak) / G.deform_scale;
    }
    for (uint32_t i = 0; i < G.frd.n_nodes; i++)
        for (int k = 0; k < 3; k++) {
            float x = v[(size_t)i * nc + k];
            G.disp2[3 * i + k] = ((x == x && !isinf(x)) ? x * raw * ratio : 0.f) - G.disp[3 * i + k];
        }
    cv_render_displacement2(G.disp2, G.frd.n_nodes);
    cv_padd(CV_PF_SHAPE_BLEND, cv_pnow() - pt);
}

/* the deformation scale or auto setting changed while between two increments: build disp2
   again for the new scales (they decide how each end is drawn) */
static void app_shape_follow(void);
void app_interp_shape_sync(void) {
    if (!G.loaded || !(G.step_t > 0.f) || !app_interp_on()) return;
    if (sk_set && sk_autos == G.deform_auto && sk_scale == G.deform_scale && sk_auto == G.auto_scale && sk_step == G.step) return;
    shape_blend();
    { double t = cv_pnow(); app_shape_follow(); cv_padd(CV_PF_SHAPE_FOLLOW, cv_pnow() - t); }
    view_bounds();
    G.field_gen++;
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
    double t0 = cv_pnow();
    cv_interp_blend(bufA, bufB, G.step_t, G.scalar, G.frd.n_nodes);
    if (G.elem_val) cv_elem_mean(&G.frd, G.scalar, G.elem_val);
    app_refresh_range();                        /* the extremes and their markers of what is shown */
    float t = G.step_t;
    app_range_union(loA + t * (loB - loA), hiA + t * (hiB - hiA));   /* unless locked */
    cv_padd(CV_PF_BLEND_FILL, cv_pnow() - t0);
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
    double t0 = cv_pnow();
    if (have) {
        if (fill) blend_fill();
        cv_render_scalar(G.scalar, G.frd.n_nodes);
        if (G.elem_mode) refresh_tri_values();
        if (deck_sym_colored()) deck_refresh_symbols();      /* the symbols' colours glide with the field */
    }
    view_bounds();
    G.field_gen++;
    cv_padd(CV_PF_TCHANGED, cv_pnow() - t0);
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
    double tp = cv_pnow();
    int cnt = app_step_count(), pos; float t;
    if (cnt < 1) return;
    cv_interp_split(p, cnt, &pos, &t);
    if (!app_interp_on() || t <= 0.f || !app_interp_seg_ok(pos)) {
        if (t > 0.f) pos = cv_interp_nearest(p, cnt);       /* no blending here: the nearest increment */
        if (pos != app_step_pos() || G.step_t > 0.f || seg_ready) { seg_ready = false; app_set_pos(pos); }
        cv_padd(CV_PF_PSET, cv_pnow() - tp);
        return;
    }
    if (G.step_t > 0.f && pos == app_step_pos() && seg_ready) { G.step_t = t; t_changed(true); cv_padd(CV_PF_PSET, cv_pnow() - tp); return; }
    seg_ready = false;
    double ts = cv_pnow();
    app_interp_defer = true;
    app_set_pos(pos);                           /* the full refresh of the lower increment; step_t is 0 */
    app_interp_defer = false;
    cv_padd(CV_PF_SETPOS, cv_pnow() - ts);
    G.step_t = t;
    shape_blend();
    double tf = cv_pnow();
    app_shape_follow();                         /* what sits on the shape: on the blend, not on increment k */
    cv_padd(CV_PF_SHAPE_FOLLOW, cv_pnow() - tf);
    double ti = cv_pnow();
    app_interp_field();                         /* blends G.scalar at t; shown by t_changed */
    cv_padd(CV_PF_INTERP_FIELD, cv_pnow() - ti);
    t_changed(false);
    seg_ready = true;
    cv_padd(CV_PF_PSET, cv_pnow() - tp);
}

/* While Play runs: decode, one field a frame, what the coming increments will need (the
   next increment's CONTACT block, then the DISP and shown field of the one after it: a
   segment entering increment k blends to k + 1, so their decode would all land in the
   frame that crosses the boundary otherwise). */
static void prefetch_ahead(void) {
    if (!G.loaded || app_busy()) return;
    int cnt = app_step_count();
    if (cnt < 2) return;
    int p0 = app_step_pos(), s1 = -1, s2 = -1; bool z;
    cv_steppos_decode(app_t0_ok(), G.frd.n_steps, (p0 + 1) % cnt, &s1, &z);
    cv_steppos_decode(app_t0_ok(), G.frd.n_steps, (p0 + 2) % cnt, &s2, &z);
    if (s1 >= 0 && app_prefetch_contact(s1)) return;
    if (s2 >= 0 && app_prefetch_fields(s2)) return;
    if (s2 == s1 && s1 >= 0) app_prefetch_fields(s1);
}

/* Play, smooth: time moves p on; a frame that took long just lands further on (nothing
   queues). The position is continuous (not quantised to interp_n sub-steps, which stay
   the bar's ticks and the every-step export's frames), so the blend moves at the
   display's own rate. With "Play every frame" the sub-steps are visited one at a time,
   however slow the model: the playback takes longer instead of jumping. */
void app_interp_play(double now) {
    static double p, shown = -1, target = -1, last;
    if (G.last_tick == 0) { G.last_tick = now; p = app_interp_pos(); shown = target = p; return; }
    double dt = now - G.last_tick;
    G.last_tick = now;
    if (fabs(app_interp_pos() - shown) > 1e-6) p = app_interp_pos();       /* moved by hand meanwhile */
    int cnt = app_step_count();
    int done;
    prefetch_ahead();
    if (G.play_all_frames) {
        double slot = G.interp_sec / CV_MAX(G.interp_n, 1);
        if (now - last < slot) return;
        last = now;
        dt = slot;
        p = cv_interp_play(p, dt, G.interp_sec, cnt, G.play_mode, &G.play_dir, &done);
        double q = cv_interp_quant(CV_MIN(p, (double)(cnt - 1)), G.interp_n);
        if (fabs(q - target) < 1e-9) {
            if (done && fabs(target - (cnt - 1)) < 1e-9) G.playing = false;      /* once: the end is on screen */
            return;
        }
        app_interp_set(q);
        target = q;
        shown = app_interp_pos();
        if (done && q >= cnt - 1 - 1e-9) G.playing = false;
        return;
    }
    p = cv_interp_play(p, dt, G.interp_sec, cnt, G.play_mode, &G.play_dir, &done);
    double q = CV_MIN(p, (double)(cnt - 1));
    if (fabs(q - target) < 1e-9) {
        if (done && fabs(target - (cnt - 1)) < 1e-9) G.playing = false;
        return;
    }
    app_interp_set(q);
    target = q;
    shown = app_interp_pos();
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
