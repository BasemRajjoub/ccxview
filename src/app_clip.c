/* app_clip.c -- the clip plane through nodes: along the current axis through one, or
   through three (any direction, with the centre of the circle they make marked).
   Kept by file node ids, so the plane comes back with the model's view file. Planes
   are in the undeformed coordinates, as the axis plane's position is. */
#include "app.h"
#include "clipplane.h"
#include <stdio.h>

static bool node_xyz(uint32_t id, double p[3]) {
    uint32_t i = cv_frd_node_index(&G.frd, id);
    if (!G.loaded || i == UINT32_MAX) return false;
    for (int k = 0; k < 3; k++) p[k] = G.frd.xyz[3 * (size_t)i + k];
    return true;
}

static void note(const char* t) { snprintf(G.note, sizeof G.note, "%s", t); G.note_t = cv_now(); }

bool app_clip_node(uint32_t id) {
    double p[3], lo[3] = { G.bmin.x, G.bmin.y, G.bmin.z }, hi[3] = { G.bmax.x, G.bmax.y, G.bmax.z };
    if (!node_xyz(id, p)) { note("clip: that node is not in the model"); return false; }
    G.clip_free = false;
    G.clip_pos = (float)cv_clip_share(p, G.clip_axis % 3, lo, hi);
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

/* ---- picking by click --------------------------------------------------------------- */

static uint32_t picked[3];

void app_clip_arm(int slot) { G.clip_arm = slot >= 1 && slot <= 4 ? slot : 0; }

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

void app_clip_marker(void) {
    static float key[5] = { -1 };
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
