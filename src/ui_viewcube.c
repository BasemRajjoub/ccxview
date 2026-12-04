/* ui_viewcube.c -- the view cube, drawn in the gizmo's box (ui_bars.c window_axes).
   The cube turns with the camera; the faces turned to us are drawn as 3 x 3 cells
   (viewcube.h), the cell under the mouse lit. A click on a cell returns its region,
   the caller looks from there. Painted straight on the canvas, no GL. */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include <math.h>
#include "ui_int.h"
#include "viewcube.h"

static const struct nk_color face_col = { 205, 210, 220, 235 }, edge_col = { 150, 158, 172, 235 },
                             hot_col = { 255, 190, 70, 255 }, line_col = { 70, 76, 90, 255 };

static void to_arr(v3 v, float a[3]) { a[0] = v.x; a[1] = v.y; a[2] = v.z; }

/* a cell of a face as a quad on the canvas */
static void cell_quad(const float r[3], const float u[3], int face, int i, int j, float cx, float cy, float k,
                      float xy[8]) {
    float u0, u1, v0, v1;
    cv_vc_cell_range(i, &u0, &u1);
    cv_vc_cell_range(j, &v0, &v1);
    const float uu[4] = { u0, u1, u1, u0 }, vv[4] = { v0, v0, v1, v1 };
    for (int c = 0; c < 4; c++) {
        float p[3], sx, sy;
        cv_vc_face_point(face, uu[c], vv[c], p);
        cv_vc_project(r, u, p, &sx, &sy);
        xy[2 * c] = cx + sx * k;
        xy[2 * c + 1] = cy - sy * k;              /* the screen's y goes down */
    }
}

/* Draws the cube in box; the region clicked (not at the end of a drag), else -1 */
int viewcube_draw(struct nk_context* ctx, struct nk_command_buffer* cv, struct nk_rect box, float s, bool dragging) {
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    float r[3], u[3], e[3];
    to_arr(right, r); to_arr(up, u); to_arr(v3_scale(fwd, -1.f), e);
    /* a corner pointing at us spans sqrt(3) of the half-size: k keeps the silhouette in the box */
    float k = box.w * 0.5f / 1.65f, cx = box.x + box.w * 0.5f, cy = box.y + box.h * 0.5f - 4 * s;
    const struct nk_input* in = &ctx->input;
    int hot = dragging ? -1 : cv_vc_hit(r, u, e, (in->mouse.pos.x - cx) / k, -(in->mouse.pos.y - cy) / k);
    if (!nk_input_is_mouse_hovering_rect(in, box)) hot = -1;
    const struct nk_user_font* font = ctx->style.font;
    for (int face = 0; face < 6; face++) {
        if (!cv_vc_face_visible(face, e)) continue;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) {
                float xy[8];
                int reg = cv_vc_cell_region(face, i, j);
                cell_quad(r, u, face, i, j, cx, cy, k, xy);
                struct nk_color c = reg == hot ? hot_col : (i == 1 && j == 1) ? face_col : edge_col;
                nk_fill_polygon(cv, xy, 4, c);
                nk_stroke_polygon(cv, xy, 4, 1.f, line_col);
            }
        /* the face's name in the middle cell, when it is turned enough to read */
        float n[3];
        cv_vc_face_normal(face, n);
        float c3[3], sx, sy;
        cv_vc_face_point(face, 0, 0, c3);
        cv_vc_project(r, u, c3, &sx, &sy);
        const char* name = cv_vc_face_label(face, G.up_z);
        float tw = font->width(font->userdata, font->height, name, (int)strlen(name));
        if (n[0] * e[0] + n[1] * e[1] + n[2] * e[2] > 0.6f)
            nk_draw_text(cv, nk_rect(cx + sx * k - tw * 0.5f, cy - sy * k - font->height * 0.5f, tw + 1, font->height),
                         name, (int)strlen(name), font, nk_rgba(0, 0, 0, 0), nk_rgb(30, 34, 44));
        int mid = cv_vc_cell_region(face, 1, 1);
        char mk[24];
        snprintf(mk, sizeof mk, "#cube %d", mid);          /* for the UI test: where a visible face's middle is */
        uii_test_mark_at(ctx, mk, nk_rect(cx + sx * k - 4, cy - sy * k - 4, 8, 8));
    }
    if (!dragging && hot >= 0 && nk_input_is_mouse_click_in_rect(in, NK_BUTTON_LEFT, box)) return hot;
    return -1;
}
