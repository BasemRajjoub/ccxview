/* app_describe.c -- --describe: what the window shows, as text on stdout, then quit. For
   scripts and agents that would otherwise open a picture to see whether the model is in
   view, how far it is deformed and how its colours spread. Lines "note: ..." are what a
   look at the picture would object to. */
#include "app_int.h"
#include <math.h>

enum { BARS = 10 };

static const char* on(bool b) { return b ? "on" : "off"; }

/* where the drawn skin lies in the free view, 0..1 from its top left corner, and the share of its nodes outside */
static bool in_view(float lo[2], float hi[2], double* out) {
    float m[16], mv[16], pr[16], s = G.deform ? G.deform_scale * G.anim_factor : 0.f, s2 = G.deform ? G.deform_scale * G.anim_factor2 : 0.f;
    size_t n = 0, off = 0;
    cam_matrices(m, mv, pr);
    lo[0] = lo[1] = INFINITY; hi[0] = hi[1] = -INFINITY;
    for (size_t i = 0; i < G.skin.n_pt; i++) {
        size_t v = G.skin.pt[i];
        float p[3], c[4];
        for (int k = 0; k < 3; k++)
            p[k] = G.frd.xyz[3 * v + k] + (G.disp ? s * G.disp[3 * v + k] : 0.f) + (G.disp2 ? s2 * G.disp2[3 * v + k] : 0.f);
        for (int k = 0; k < 4; k++) c[k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
        n++;
        if (!(c[3] > 0)) { off++; continue; }
        float q[2] = { 0.5f + 0.5f * c[0] / c[3], 0.5f - 0.5f * c[1] / c[3] };
        off += q[0] < 0 || q[0] > 1 || q[1] < 0 || q[1] > 1;
        for (int k = 0; k < 2; k++) { lo[k] = fminf(lo[k], q[k]); hi[k] = fmaxf(hi[k], q[k]); }
    }
    *out = n ? (double)off / (double)n : 0;
    return n > off;
}

static void colours(void) {
    size_t bar[BARS] = { 0 }, none = 0, above = 0, below = 0, n = G.skin.n_pt;
    float a = INFINITY, b = -INFINITY, w = G.rmax - G.rmin;
    for (size_t i = 0; i < n; i++) {
        float v = G.scalar[G.skin.pt[i]];
        if (v != v) { none++; continue; }
        a = fminf(a, v); b = fmaxf(b, v);
        if (v > G.rmax) above++;
        if (v < G.rmin) below++;
        int k = w > 0 ? (int)((v - G.rmin) / w * BARS) : 0;
        bar[CV_MAX(0, CV_MIN(k, BARS - 1))]++;
    }
    size_t with = n - none, top = 0;
    printf("legend: %g .. %g%s\n", G.rmin, G.rmax, G.range_lock ? " (locked)" : "");
    if (!with) { printf("note: no shown node has a value\n"); return; }
    printf("values on the surface: %g .. %g\n", a, b);
    printf("colours, %% of the surface's nodes from the legend's low to its high end:");
    for (int k = 0; k < BARS; k++) { printf(" %.0f", 100.0 * (double)bar[k] / (double)with); if (bar[k] > bar[top]) top = (size_t)k; }
    printf("\n");
    if (bar[top] > with * 9 / 10 && b > a) printf("note: %.0f %% of the surface is in one tenth of the legend: it reads as one colour\n", 100.0 * (double)bar[top] / (double)with);
    if (none) printf("note: %zu of %zu surface nodes have no value\n", none, n);
    if (above || below) printf("note: %zu surface nodes above and %zu below the legend\n", above, below);
}

void app_describe(void) {
    if (!G.loaded) { printf("nothing is open\n"); fflush(stdout); return; }
    const cv_step* st = G.frd.n_steps ? &G.frd.steps[G.step] : NULL;
    printf("model: %s, %u nodes, %u elements, %zu surface triangles, size %g\n", cv_basename(G.path), G.frd.n_nodes, G.frd.n_elems, G.skin.n_tri, G.diag);
    if (st) printf("position: %d of %d, step %d, value %g%s%s\n", G.step + 1, G.frd.n_steps, st->step, st->time, G.at_t0 ? ", t = 0" : "", G.playing ? ", playing" : "");
    else printf("position: no results\n");
    printf("field: %s\n", G.has_field ? G.field_label : "none");
    if (G.has_field && G.scalar && G.field_src != 1) colours();

    float s = G.deform ? G.deform_scale * G.anim_factor : 0.f, peak = 0;
    for (uint32_t i = 0; G.disp && i < G.frd.n_nodes; i++) {
        const float* d = G.disp + 3 * (size_t)i;
        peak = fmaxf(peak, sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
    }
    printf("deformation: %s, scale %g, largest displacement %g, drawn %.1f %% of the model's size\n", on(G.deform), G.deform_scale, peak, G.diag > 0 ? 100.f * fabsf(s) * peak / G.diag : 0.f);
    if (fabsf(s) > 20.f) printf("note: exaggerated %g times: parts in contact can be drawn through each other\n", fabsf(s));

    float lo[2], hi[2];
    double out;
    if (in_view(lo, hi, &out)) {
        printf("in view: x %.2f .. %.2f, y %.2f .. %.2f of %d x %d (0,0 top left)\n", lo[0], hi[0], lo[1], hi[1], G.vp_w, G.vp_h);
        if (out > 0.001) printf("note: %.0f %% of the surface's nodes are outside the view\n", CV_MAX(100 * out, 1.0));
        if (fmaxf(hi[0] - lo[0], hi[1] - lo[1]) < 0.25f) printf("note: the model is small in the view\n");
    } else printf("note: the model is not in the view\n");
    printf("drawn: faces %s, edges %s%s, outline %s, supports %s, loads %s, links %s, contact %s, vectors %s, nodes %s, clip %s, render view %s\n",
           on(G.show_faces), on(G.show_edges), G.show_edges && G.edges_auto && G.show_faces && G.edges_dense ? " (hidden: too dense)" : "", on(G.show_outline),
           on(G.show_bc), on(G.show_loads), on(G.show_links), on(G.cel_show), on(G.show_vec), on(G.show_nodes), on(G.clip_on), on(G.render_view));
    printf("messages: %zu\n", app_total_msgs());
    for (size_t i = 0; i < G.frd.msgs.n; i++) printf("  %s\n", G.frd.msgs.a[i].text);
    for (size_t i = 0; i < G.msgs.n; i++) printf("  %s\n", G.msgs.a[i].text);
    fflush(stdout);
}
