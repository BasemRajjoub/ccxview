/* ui_gizmo_btn.c -- the small buttons round the view cube and the balls (ui_gizmo.c):
   turn the view 90 degrees left / right, roll it 90 degrees either way, Home, and the
   grip the gizmo is moved by (a drag on the cube itself turns the model). Faint until
   the mouse is over the gizmo. Icons are drawn with Nuklear's primitives. */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include <math.h>
#include "ui_int.h"

static const char* const NAMES[GB_N] = { "turn left", "turn right", "roll left", "roll right", "home", "grip" };

/* the arrows belong to the cube styles; Home and the grip to the cube and the balls */
bool gizmo_btn_on(int style, int b) {
    if (b <= GB_ROLL_CW) return style == CV_GIZMO_CUBE || style == CV_GIZMO_BOTH;
    return style == CV_GIZMO_CUBE || style == CV_GIZMO_BOTH || style == CV_GIZMO_BALLS;
}

struct nk_rect gizmo_btn_rect(struct nk_rect box, float s, int b) {
    static const float P[GB_N][2] = { { 0.065f, 0.5f }, { 0.935f, 0.5f }, { 0.11f, 0.11f }, { 0.89f, 0.11f }, { 0.89f, 0.9f }, { 0.075f, 0.925f } };
    float bs = fmaxf(15.f * s, box.w * 0.12f);
    return nk_rect(box.x + P[b][0] * box.w - bs * 0.5f, box.y + P[b][1] * box.h - bs * 0.5f, bs, bs);
}

int gizmo_btn_at(struct nk_rect box, float s, int style, float x, float y) {
    for (int b = 0; b < GB_N; b++) {
        struct nk_rect r = gizmo_btn_rect(box, s, b);
        if (gizmo_btn_on(style, b) && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) return b;
    }
    return -1;
}

/* an arrow round a quarter-turn and more; dir +1 clockwise on the screen (y down), -1 the other way */
static void roll_icon(struct nk_command_buffer* cv, struct nk_rect r, int dir, float w, struct nk_color c) {
    float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f, R = r.w * 0.32f, th0 = dir > 0 ? -2.7f : -0.44f, sweep = 4.0f;
    float pts[2 * 14];
    int n = 14;
    for (int i = 0; i < n; i++) {
        float th = th0 + dir * sweep * (float)i / (float)(n - 1);
        pts[2 * i] = cx + R * cosf(th); pts[2 * i + 1] = cy + R * sinf(th);
    }
    nk_stroke_polyline(cv, pts, n, w, c);
    float th = th0 + dir * sweep, tx = -dir * sinf(th), ty = dir * cosf(th), px = cx + R * cosf(th), py = cy + R * sinf(th), h = r.w * 0.2f;
    nk_fill_triangle(cv, px + tx * h * 1.4f, py + ty * h * 1.4f, px - ty * h, py + tx * h, px + ty * h, py - tx * h, c);
}

static void home_icon(struct nk_command_buffer* cv, struct nk_rect r, struct nk_color c) {
    float cx = r.x + r.w * 0.5f, t = r.y + r.h * 0.12f, m = r.y + r.h * 0.46f, b = r.y + r.h * 0.86f, h = r.w * 0.24f;
    nk_fill_triangle(cv, cx, t, cx - h * 1.6f, m, cx + h * 1.6f, m, c);              /* the roof */
    nk_fill_rect(cv, nk_rect(cx - h * 1.1f, m, h * 2.2f, b - m), 0, c);               /* the walls */
    nk_fill_rect(cv, nk_rect(cx - h * 0.28f, m + (b - m) * 0.4f, h * 0.56f, (b - m) * 0.6f), 0, nk_rgba(c.r / 3, c.g / 3, c.b / 3, c.a));   /* the door */
}

void gizmo_btn_draw(struct nk_context* ctx, struct nk_command_buffer* cv, struct nk_rect box, float s, int style, float alpha) {
    const struct nk_input* in = &ctx->input;
    bool over = nk_input_is_mouse_hovering_rect(in, box);
    struct nk_color ink = uii_on_bg();
    for (int b = 0; b < GB_N; b++) {
        if (!gizmo_btn_on(style, b)) continue;
        struct nk_rect r = gizmo_btn_rect(box, s, b);
        bool hot = nk_input_is_mouse_hovering_rect(in, r);
        struct nk_color c = ink;
        c.a = (nk_byte)(255.f * alpha * (hot ? 1.f : over ? 0.8f : 0.35f));
        if (hot) nk_fill_circle(cv, nk_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2), nk_rgba(ink.r, ink.g, ink.b, 40));
        float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f, h = r.w * 0.3f;
        switch (b) {
        case GB_TURN_L: nk_fill_triangle(cv, cx - h, cy, cx + h * 0.7f, cy - h * 1.2f, cx + h * 0.7f, cy + h * 1.2f, c); break;
        case GB_TURN_R: nk_fill_triangle(cv, cx + h, cy, cx - h * 0.7f, cy - h * 1.2f, cx - h * 0.7f, cy + h * 1.2f, c); break;
        case GB_ROLL_CCW: roll_icon(cv, r, -1, 1.6f * s, c); break;
        case GB_ROLL_CW: roll_icon(cv, r, +1, 1.6f * s, c); break;
        case GB_HOME: home_icon(cv, r, c); break;
        default:                                       /* the grip: a block of dots */
            for (int i = 0; i < 2; i++)
                for (int j = 0; j < 3; j++) nk_fill_circle(cv, nk_rect(cx - h * 0.9f + i * h * 1.1f, cy - h * 1.2f + j * h * 1.1f, h * 0.6f, h * 0.6f), c);
        }
        char mk[40];
        snprintf(mk, sizeof mk, "#gizmo %s", NAMES[b]);
        uii_test_mark_at(ctx, mk, r);
    }
}
