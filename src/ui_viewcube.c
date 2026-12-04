/* ui_viewcube.c -- the view cube in the gizmo's box (ui_gizmo.c), drawn in real 3D.
   Its 26 regions are polygons of a chamfered solid (viewcube.h); the ones turned to us
   go to the cube's GL pass (render_vcube.h) as filled triangles, outlines and the six
   words as glyph quads mapped onto their faces, so a word tilts and foreshortens with
   its face. The solid is convex: back faces are simply left out, no depth needed.
   The axes triad beside it is plain Nuklear. Colours: X soft red, Y green, Z blue as
   the axes gizmo has them, edges and corners darker; the region under the mouse lit. */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include <math.h>
#include <string.h>
#include "ui_int.h"
#include "label.h"
#include "render_vcube.h"

/* the cube's place in the gizmo's box: centre and pixels per cube unit; smaller when
   the axes stand out of it (style axes + cube) */
void viewcube_geo(struct nk_rect box, bool both, float* cx, float* cy, float* k) {
    *cx = box.x + box.w * 0.5f;
    *cy = box.y + box.h * 0.5f;
    *k = box.w * (both ? 0.19f : 0.29f);
}

static uint32_t pack(float r, float g, float b, float a) {
    r = fminf(fmaxf(r, 0.f), 1.f); g = fminf(fmaxf(g, 0.f), 1.f); b = fminf(fmaxf(b, 0.f), 1.f); a = fminf(fmaxf(a, 0.f), 1.f);
    return (uint32_t)(r * 255.f + 0.5f) | (uint32_t)(g * 255.f + 0.5f) << 8 | (uint32_t)(b * 255.f + 0.5f) << 16 | (uint32_t)(a * 255.f + 0.5f) << 24;
}

static void to_arr(v3 v, float a[3]) { a[0] = v.x; a[1] = v.y; a[2] = v.z; }

/* the camera's right, up and towards-the-eye as arrays */
static void cam_axes(float r[3], float u[3], float e[3]) {
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    to_arr(right, r); to_arr(up, u); to_arr(v3_scale(fwd, -1.f), e);
}

/* the region under a pixel, -1 outside the cube */
int viewcube_hit(struct nk_rect box, bool both, float x, float y) {
    float r[3], u[3], e[3], cx, cy, k;
    cam_axes(r, u, e);
    viewcube_geo(box, both, &cx, &cy, &k);
    return cv_vc_hit(r, u, e, (x - cx) / k, -(y - cy) / k);
}

static const float AXIS_RGB[3][3] = { { 0.95f, 0.65f, 0.65f }, { 0.69f, 0.87f, 0.65f }, { 0.65f, 0.77f, 0.97f } };   /* the gizmo's axis colours, softened */

/* a region's colour: a face its axis's tint; an edge the two tints, a corner the three, darker */
static void region_rgb(int reg, float rgb[3]) {
    int c[3] = { reg / 9 - 1, (reg / 3) % 3 - 1, reg % 3 - 1 }, n = 0;
    rgb[0] = rgb[1] = rgb[2] = 0;
    for (int a = 0; a < 3; a++) if (c[a]) { n++; for (int k = 0; k < 3; k++) rgb[k] += AXIS_RGB[a][k]; }
    float dark = n == 1 ? 1.f : n == 2 ? 0.8f : 0.68f;
    for (int k = 0; k < 3; k++) rgb[k] = rgb[k] / (float)n * dark;
}

static void fill(const float (*xy)[2], int n, const cv_label_metrics* m, uint32_t col) {
    cv_vcube_vtx v[6];
    for (int i = 0; i < n - 2; i++) {
        int idx[3] = { 0, i + 1, i + 2 };
        for (int j = 0; j < 3; j++) v[3 * i + j] = (cv_vcube_vtx){ xy[idx[j]][0], xy[idx[j]][1], m->white_u, m->white_v, col };
    }
    cv_vcube_add(v, 3 * (n - 2));
}

static void line(float x0, float y0, float x1, float y1, float w, const cv_label_metrics* m, uint32_t col) {
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-3f) return;
    float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
    const float q[4][2] = { { x0 + nx, y0 + ny }, { x1 + nx, y1 + ny }, { x1 - nx, y1 - ny }, { x0 - nx, y0 - ny } };
    fill(q, 4, m, col);
}

/* a face's word as glyph quads on the face, turned with it */
static void face_word(const cv_label_metrics* m, int face, const float r[3], const float u[3], float cx, float cy, float k, uint32_t col) {
    const char* name = cv_vc_face_label(face, G.up_z);
    float W = cv_label_width(m, name), H = m->height, Wmax = W;
    for (int f = 0; f < 6; f++) Wmax = fmaxf(Wmax, cv_label_width(m, cv_vc_face_label(f, G.up_z)));
    float sc = fminf(1.62f / Wmax, 1.2f / H);         /* one size for all six: the widest word fits its face */
    float pen = -W * 0.5f, mid = 0.56f * H;           /* the words' middle: a little below the line's centre */
    for (const char* c = name; *c; c++) {
        const cv_label_glyph* g = &m->g[*c - m->first];
        if (g->x1 > g->x0 && g->y1 > g->y0) {
            const float a[4] = { sc * (pen + g->x0), sc * (pen + g->x1), sc * (pen + g->x1), sc * (pen + g->x0) };
            const float b[4] = { sc * (mid - g->y0), sc * (mid - g->y0), sc * (mid - g->y1), sc * (mid - g->y1) };
            const float uu[4] = { g->u0, g->u1, g->u1, g->u0 }, vv[4] = { g->v0, g->v0, g->v1, g->v1 };
            cv_vcube_vtx q[4];
            for (int i = 0; i < 4; i++) {
                float p[3], sx, sy;
                cv_vc_label_point(face, G.up_z, a[i], b[i], p);
                cv_vc_project(r, u, p, &sx, &sy);
                q[i] = (cv_vcube_vtx){ cx + sx * k, cy - sy * k, uu[i], vv[i], col };
            }
            const cv_vcube_vtx t[6] = { q[0], q[1], q[2], q[0], q[2], q[3] };
            cv_vcube_add(t, 6);
        }
        pen += g->xadvance;
    }
}

/* a small triad beside the cube: X, Y, Z turned with the view, in the axes gizmo's colours */
static void triad(struct nk_context* ctx, struct nk_command_buffer* cv, struct nk_rect box, float s, const float r[3], const float u[3], const float e[3], float alpha) {
    static const struct nk_color col[3] = { { 230, 80, 80, 255 }, { 110, 200, 90, 255 }, { 80, 140, 240, 255 } };
    static const char* const names[3] = { "X", "Y", "Z" };
    const struct nk_user_font* font = ctx->style.font;
    float ox = box.x + box.w * 0.19f, oy = box.y + box.h * 0.80f, L = box.w * 0.095f;
    int order[3] = { 0, 1, 2 };
    for (int i = 1; i < 3; i++)
        for (int j = i; j > 0 && e[order[j]] < e[order[j - 1]]; j--) { int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
    for (int i = 0; i < 3; i++) {                     /* the far ones first */
        int a = order[i];
        float x = ox + r[a] * L, y = oy - u[a] * L;
        struct nk_color c = col[a];
        c.a = (nk_byte)(255.f * alpha);
        nk_stroke_line(cv, ox, oy, x, y, 2.f * s, c);
        float tw = font->width(font->userdata, font->height, names[a], 1);
        nk_draw_text(cv, nk_rect(x + (x >= ox ? 2 * s : -tw - 2 * s), y - font->height * 0.5f, tw + 1, font->height),
                     names[a], 1, font, nk_rgba(0, 0, 0, 0), nk_rgba(c.r, c.g, c.b, c.a));
    }
}

/* Draws the cube into the GL batch (box: the gizmo's; hot: the region lit, or -1; alpha:
   its opacity; both: smaller, with the axes standing out of it). */
void viewcube_draw(struct nk_context* ctx, struct nk_command_buffer* cv, struct nk_rect box, float s, float alpha, bool both, int hot) {
    float r[3], u[3], e[3], cx, cy, k;
    cam_axes(r, u, e);
    viewcube_geo(box, both, &cx, &cy, &k);
    const cv_label_metrics* m = vcube_font(0.4f * k);
    if (!m) return;
    static const float L[3] = { 0.3f, 0.5f, 0.81f };       /* the light, in right / up / towards-us */
    float outline[CV_VC_REGIONS][4][2];
    int on[CV_VC_REGIONS], pn[CV_VC_REGIONS] = {0};
    for (int reg = 0; reg < CV_VC_REGIONS; reg++) {
        on[reg] = cv_vc_region_kind(reg) && cv_vc_region_visible(reg, e);
        if (!on[reg]) continue;
        float v[4][3] = { { 0 } }, d[3];
        int n = cv_vc_region_poly(reg, v);
        pn[reg] = n;
        for (int i = 0; i < n && i < 4; i++) {
            float sx, sy;
            cv_vc_project(r, u, v[i], &sx, &sy);
            outline[reg][i][0] = cx + sx * k; outline[reg][i][1] = cy - sy * k;
        }
        cv_vc_region_dir(reg, d);
        float lit = fmaxf(0.f, (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]) * L[0] + (d[0] * u[0] + d[1] * u[1] + d[2] * u[2]) * L[1]
                                 + (d[0] * e[0] + d[1] * e[1] + d[2] * e[2]) * L[2]);
        float f = 0.8f + 0.2f * lit, rgb[3];
        region_rgb(reg, rgb);
        if (reg == hot) { rgb[0] = 1.f; rgb[1] = 0.78f; rgb[2] = 0.32f; f = 1.f; }
        fill((const float(*)[2])outline[reg], n, m, pack(rgb[0] * f, rgb[1] * f, rgb[2] * f, reg == hot ? fminf(1.f, alpha + 0.25f) : alpha));
    }
    const uint32_t ink = pack(0.12f, 0.14f, 0.19f, fminf(1.f, alpha + 0.3f)), edge = pack(0.22f, 0.25f, 0.32f, fminf(1.f, alpha + 0.2f));
    for (int reg = 0; reg < CV_VC_REGIONS; reg++) {
        if (!on[reg]) continue;
        for (int i = 0; i < pn[reg]; i++) {
            int j = (i + 1) % pn[reg];
            line(outline[reg][i][0], outline[reg][i][1], outline[reg][j][0], outline[reg][j][1], 1.1f * s, m, edge);
        }
    }
    for (int face = 0; face < 6; face++) {
        float n[3];
        cv_vc_face_normal(face, n);
        float nd = n[0] * e[0] + n[1] * e[1] + n[2] * e[2];
        if (nd <= 1e-4f) continue;
        face_word(m, face, r, u, cx, cy, k, ink);
        float sx, sy;                                  /* for the UI test: where a visible face's middle is */
        cv_vc_project(r, u, n, &sx, &sy);
        char mk[24];
        snprintf(mk, sizeof mk, "#cube %d", cv_vc_region((int)n[0], (int)n[1], (int)n[2]));
        uii_test_mark_at(ctx, mk, nk_rect(cx + sx * k - 4, cy - sy * k - 4, 8, 8));
    }
    if (G.gizmo_cube_axes && !both) triad(ctx, cv, box, s, r, u, e, alpha);
}
