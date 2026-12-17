/* app_clip.c -- the clip plane through nodes: along the current axis through one, or
   through three (any direction, with the centre of the circle they make marked).
   Kept by file node ids, so the plane comes back with the model's view file. The
   plane goes through the nodes where they are drawn when it is set (the deformation
   as shown): the view cuts the drawn shape, so through the node one sees (issue #64:
   placed at the undeformed point, it missed the node by its displacement). */
#include "app_int.h"
#include "cap.h"
#include "clipplane.h"
#include <stdio.h>

static bool node_xyz(uint32_t id, double p[3]) {
    uint32_t i = cv_frd_node_index(&G.frd, id);
    if (!G.loaded || i == UINT32_MAX) return false;
    float q[3];
    app_node_drawn(i, q);
    for (int k = 0; k < 3; k++) p[k] = q[k];
    return true;
}

static void note(const char* t) { snprintf(G.note, sizeof G.note, "%s", t); G.note_t = cv_now(); }

bool app_clip_node(uint32_t id) {
    double p[3], lo[3] = { G.bmin.x, G.bmin.y, G.bmin.z }, hi[3] = { G.bmax.x, G.bmax.y, G.bmax.z };
    if (!node_xyz(id, p)) { note("clip: that node is not in the model"); return false; }
    G.clip_free = false;
    int k = G.clip_axis % 3;
    /* exact, not held to 0..1: a node drawn displaced beyond the model's box is still met */
    G.clip_pos = hi[k] > lo[k] ? (float)((p[k] - lo[k]) / (hi[k] - lo[k])) : (float)cv_clip_share(p, k, lo, hi);
    G.clip_on = true;
    return true;
}

/* the plane of the three ids, into G.clip_*; false (and no change) when it has none */
static bool plane_of(const uint32_t ids[3], bool say) {
    double p[3][3], n[3], d, c[3], r;
    for (int j = 0; j < 3; j++)
        if (!node_xyz(ids[j], p[j])) { if (say) note("clip: a node is not in the model"); return false; }
    if (!cv_clip_plane3(p[0], p[1], p[2], n, &d, c, &r)) { if (say) note("clip: the three nodes lie in a line"); return false; }
    for (int k = 0; k < 3; k++) { G.clip_fn[k] = (float)n[k]; G.clip_c[k] = (float)c[k]; G.clip_ids[k] = ids[k]; }
    G.clip_fd = (float)d; G.clip_r = (float)r;
    return true;
}

bool app_clip_three(const uint32_t ids[3]) {
    if (!plane_of(ids, true)) return false;
    G.clip_free = true; G.clip_on = true; G.clip_arm = 0;
    return true;
}

void app_clip_refresh(void) {
    if (!G.clip_free) return;
    uint32_t ids[3] = { G.clip_ids[0], G.clip_ids[1], G.clip_ids[2] };
    if (!plane_of(ids, false)) G.clip_free = false;      /* a model without them: back to the axis */
}

/* ---- the plane the view cuts at now -------------------------------------------------- */

bool app_clip_plane(float n[3], float* d) {
    n[0] = n[1] = n[2] = 0.f; *d = 0.f;
    if (G.flight && G.fly_clip == CV_EYE_CUT) {     /* flying: the eye cuts, the axis plane waits */
        v3 eye, fwd, right, up;
        cam_basis(&G.cam, &eye, &fwd, &right, &up);
        const float e[3] = { eye.x, eye.y, eye.z }, f[3] = { fwd.x, fwd.y, fwd.z };
        cv_cap_eye_plane(e, f, G.fly_clip_depth * G.diag, n, d);
        return true;
    }
    if (!G.clip_on) return false;
    float sgn = G.clip_flip ? -1.f : 1.f;
    if (G.clip_free) {                               /* through three nodes: any normal, the offset kept */
        for (int k = 0; k < 3; k++) n[k] = sgn * G.clip_fn[k];
        *d = sgn * G.clip_fd;
        return true;
    }
    const float lo[3] = { G.bmin.x, G.bmin.y, G.bmin.z }, hi[3] = { G.bmax.x, G.bmax.y, G.bmax.z };
    int k = G.clip_axis % 3;                         /* normal along an axis, through clip_pos of the model box */
    n[k] = sgn;
    *d = sgn * (lo[k] + (hi[k] - lo[k]) * G.clip_pos);
    return true;
}

/* ---- picking by click --------------------------------------------------------------- */

static uint32_t picked[3];

/* while picking: the node under the cursor (UINT32_MAX none), shown before the click */
static struct { float x, y; bool on, dirty; double t; uint32_t node; } hov = { .node = UINT32_MAX };

void app_clip_arm(int slot) { G.clip_arm = slot >= 1 && slot <= 4 ? slot : 0; hov.node = UINT32_MAX; hov.dirty = true; }

void app_clip_hover(float px, float py, bool over_view) {
    if (!G.clip_arm) return;
    hov.x = px; hov.y = py; hov.on = over_view; hov.dirty = true;
}

bool app_clip_pick(uint32_t node) {
    if (!G.clip_arm || node >= G.frd.n_nodes) return false;
    uint32_t id = G.frd.node_id[node];
    if (G.clip_arm == 1) { app_clip_node(id); G.clip_arm = 0; return true; }
    picked[G.clip_arm - 2] = id;
    if (G.clip_arm < 4) { G.clip_arm++; return true; }
    G.clip_arm = 0;
    app_clip_three(picked);
    return true;
}

/* ---- the centre's cross ------------------------------------------------------------- */

/* the nodes picked for the plane so far and the one under the cursor; a pick costs a
   pass over the skin, so at most every 40 ms however fast the mouse moves */
static void picked_dots(void) {
    static uint64_t key[8];
    if (!G.clip_arm) hov.node = UINT32_MAX;
    else if (hov.dirty && cv_now() - hov.t > 0.04) {
        hov.dirty = false; hov.t = cv_now();
        cv_pick pk; float o[3], d[3];
        hov.node = hov.on && app_pick(hov.x, hov.y, &pk, o, d) ? pk.node : UINT32_MAX;
    }
    if (hov.dirty) app_wake();                       /* come back for it */
    int n = G.clip_arm >= 3 ? G.clip_arm - 2 : 0;   /* picked so far */
    uint64_t k[8] = { G.loaded, (uint64_t)G.clip_arm, hov.node, n > 0 ? picked[0] : 0, n > 1 ? picked[1] : 0,
                      (uintptr_t)G.disp, G.field_gen, (uint64_t)(G.anim_factor * 1e6f) };
    if (!memcmp(k, key, sizeof k)) return;
    memcpy(key, k, sizeof k);
    float pos[9]; uint32_t m = 0;
    for (int j = 0; G.loaded && j < n + 1; j++) {
        uint32_t i = j < n ? cv_frd_node_index(&G.frd, picked[j]) : hov.node;
        if (i == UINT32_MAX || i >= G.frd.n_nodes) continue;
        app_node_drawn(i, pos + 3 * m++);
    }
    cv_render_aux(CV_AUX_CLIPPT, m ? pos : NULL, NULL, NULL, m);
}

void app_clip_marker(void) {
    static float key[5] = { -1 };
    picked_dots();
    bool on = G.loaded && G.clip_on && G.clip_free;
    float k[5] = { on ? 1.f : 0.f, on ? G.clip_c[0] : 0.f, on ? G.clip_c[1] : 0.f, on ? G.clip_c[2] : 0.f, G.diag };
    if (!memcmp(k, key, sizeof k)) return;
    memcpy(key, k, sizeof k);
    if (!on) { cv_render_aux(CV_AUX_CLIPMK, NULL, NULL, NULL, 0); return; }
    float h = 0.03f * G.diag, pos[18];
    for (int a = 0; a < 3; a++)
        for (int e = 0; e < 2; e++)
            for (int j = 0; j < 3; j++) pos[a * 6 + e * 3 + j] = G.clip_c[j] + (j == a ? (e ? h : -h) : 0.f);
    cv_render_aux(CV_AUX_CLIPMK, pos, NULL, NULL, 6);
}

size_t app_clip_text(char* out, size_t n) {
    if (!G.clip_free) {
        static const char* ax = "XYZ";
        int k = G.clip_axis % 3;
        const float lo[3] = { G.bmin.x, G.bmin.y, G.bmin.z }, hi[3] = { G.bmax.x, G.bmax.y, G.bmax.z };
        return (size_t)snprintf(out, n, "clip plane %c = %g\n", ax[k], lo[k] + (hi[k] - lo[k]) * G.clip_pos);
    }
    return (size_t)snprintf(out, n, "clip plane through nodes %u, %u, %u\nnormal %g, %g, %g  (n . p = %g)\n"
                                    "circle centre %g, %g, %g  radius %g\n",
                            G.clip_ids[0], G.clip_ids[1], G.clip_ids[2], G.clip_fn[0], G.clip_fn[1], G.clip_fn[2], G.clip_fd,
                            G.clip_c[0], G.clip_c[1], G.clip_c[2], G.clip_r);
}
