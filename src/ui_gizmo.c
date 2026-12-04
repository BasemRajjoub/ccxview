/* ui_gizmo.c -- the corner gizmo of the 3D view (G.gizmo_style): the axes, the view cube
   (ui_viewcube.c), the cube with the axes standing out of it, or Blender-like balls.
   Bottom-left of the view until it is moved.
   A click on a face, edge or corner of the cube, on an axis end or a ball looks from
   there; the cube and the balls also turn the model by a drag, as the main view does, so
   they are moved by their grip (or Shift + drag); the axes by a drag anywhere, as before.
   Right-click: the gizmo's menu (ui_gizmo_menu.c). Far ends draw first. */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include <math.h>
#include <string.h>
#include "ui_int.h"

#define GIZMO_PX 90                      /* the axes' square before UI scale and G.gizmo_size */

static ov_drag move_drag;
/* a press on the cube or the balls: a click, or a turn of the model once it has moved */
static struct { bool armed, moved; int btn; float px, py, lx, ly; } gest;

static bool is_cube(int st) { return st == CV_GIZMO_CUBE || st == CV_GIZMO_BOTH; }
static bool is_rich(int st) { return is_cube(st) || st == CV_GIZMO_BALLS; }   /* turned by a drag */

static float box_px(float s) {
    int st = G.gizmo_style;
    float f = st == CV_GIZMO_CUBE ? 1.5f : st == CV_GIZMO_BOTH ? 1.7f : st == CV_GIZMO_BALLS ? 1.25f : 1.f;
    return f * GIZMO_PX * s * G.gizmo_size;
}

/* A moved gizmo keeps its centre whatever its style and size: G.gizmo_pos is where the
   plain axes square (size 1) sits, and the real box is centred on that square. Else a
   switch to the bigger cube would jump to another place. Unmoved, the box sits in the corner. */
static cv_box centred(cv_box ref, float px, cv_box v) {
    cv_box b = { ref.x + 0.5f * (ref.w - px), ref.y + 0.5f * (ref.h - px), px, px };
    if (b.x > v.x + v.w - px) b.x = v.x + v.w - px;
    if (b.y > v.y + v.h - px) b.y = v.y + v.h - px;
    if (b.x < v.x) b.x = v.x;
    if (b.y < v.y) b.y = v.y;
    return b;
}

cv_box uii_gizmo_box(float s) {
    cv_box v = view_box();
    float px = box_px(s), ref = GIZMO_PX * s;
    if (!G.gizmo_pos.set) return cv_anchor_place((cv_anchor){ true, CV_BL, 12, 12 }, v, px, px, s);
    return centred(cv_anchor_place(G.gizmo_pos, v, ref, ref, s), px, v);
}

/* the opacity of a style: the cube as the setting says (0.7 as designed); the axes and
   balls are full from 0.7 up and fade below it */
static float style_alpha(int st) {
    return is_cube(st) ? G.gizmo_opacity : fminf(1.f, G.gizmo_opacity / 0.7f);
}

/* ---- the axis ends: the old axes, balls, or the axes standing out of the cube ----------- */

static void tips_geo(struct nk_rect b, int st, float s, float* cx, float* cy, float* R, float* br) {
    float B = b.w;
    *cx = b.x + B * 0.5f; *cy = b.y + B * 0.5f;
    if (st == CV_GIZMO_AXES) { *br = 0.1f * B; *R = 0.33f * B; *cy = b.y + *br + *R + s; }   /* a tip straight up still fits */
    else if (st == CV_GIZMO_BALLS) { *br = 0.085f * B; *R = 0.34f * B; }
    else { *br = 0.06f * B; *R = 0.41f * B; }
}

static void cam_axes(float r[3], float u[3], float e[3]) {
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    r[0] = right.x; r[1] = right.y; r[2] = right.z; u[0] = up.x; u[1] = up.y; u[2] = up.z; e[0] = -fwd.x; e[1] = -fwd.y; e[2] = -fwd.z;
}

/* the ball nearest to us under a pixel, or -1 (in cv_vc_balls' order, which tips[] is filled in) */
static int tip_at(struct nk_rect b, int st, float s, float x, float y, cv_vc_ball tips[6]) {
    float r[3], u[3], e[3], cx, cy, R, br;
    cam_axes(r, u, e);
    cv_vc_balls(r, u, e, tips);
    tips_geo(b, st, s, &cx, &cy, &R, &br);
    int i = cv_vc_ball_hit(tips, (x - cx) / R, -(y - cy) / R, br / R);
    return i >= 0 && st == CV_GIZMO_BOTH && tips[i].neg ? -1 : i;
}

static struct nk_color mixw(struct nk_color c, float t) {      /* toward white */
    return nk_rgba((int)(c.r + (255 - c.r) * t), (int)(c.g + (255 - c.g) * t), (int)(c.b + (255 - c.b) * t), c.a);
}

static void draw_tips(struct nk_context* ctx, struct nk_command_buffer* cv, struct nk_rect b, int st, float s, float alpha, bool hover_ok) {
    static const struct nk_color col[3] = { { 230, 80, 80, 255 }, { 110, 200, 90, 255 }, { 80, 140, 240, 255 } };
    static const char* const names[3] = { "X", "Y", "Z" }, *const nnames[3] = { "-X", "-Y", "-Z" };
    const struct nk_user_font* font = ctx->style.font;
    const struct nk_input* in = &ctx->input;
    float cx, cy, R, br;
    tips_geo(b, st, s, &cx, &cy, &R, &br);
    cv_vc_ball t[6];
    int hot = hover_ok ? tip_at(b, st, s, in->mouse.pos.x, in->mouse.pos.y, t) : -1;
    if (!hover_ok) tip_at(b, st, s, -1e5f, -1e5f, t);
    for (int i = 0; i < 6; i++) {
        float x = cx + t[i].x * R, y = cy - t[i].y * R;
        float cue = st == CV_GIZMO_AXES ? 1.f : 0.72f + 0.28f * (t[i].z * 0.5f + 0.5f);      /* the far ones recede */
        bool h = i == hot;
        struct nk_color c = col[t[i].axis];
        c.a = (nk_byte)(255.f * alpha * cue);
        struct nk_rect rc = nk_rect(x - br, y - br, 2 * br, 2 * br);
        if (st == CV_GIZMO_BOTH && t[i].neg) continue;
        char mk[24];                                   /* for the UI test: where each end is */
        snprintf(mk, sizeof mk, "#ball %s", t[i].neg ? nnames[t[i].axis] : names[t[i].axis]);
        uii_test_mark_at(ctx, mk, nk_rect(x - br * 0.4f, y - br * 0.4f, br * 0.8f, br * 0.8f));
        if (t[i].neg) {
            if (st == CV_GIZMO_AXES) {
                nk_fill_circle(cv, nk_rect(x - br * 0.6f, y - br * 0.6f, br * 1.2f, br * 1.2f), nk_rgba(c.r, c.g, c.b, (nk_byte)((h ? 200 : 90) * alpha)));
            } else {                                    /* hollow and dark: the way back */
                nk_fill_circle(cv, rc, nk_rgba(c.r / 3, c.g / 3, c.b / 3, (nk_byte)((h ? 230 : 120) * alpha * cue)));
                nk_stroke_circle(cv, rc, 1.6f * s, c);
                if (h) {
                    float tw = font->width(font->userdata, font->height, nnames[t[i].axis], 2);
                    nk_draw_text(cv, nk_rect(x - tw * 0.5f, y - font->height * 0.5f, tw + 1, font->height), nnames[t[i].axis], 2, font,
                                 nk_rgba(0, 0, 0, 0), nk_rgba(255, 255, 255, (nk_byte)(255 * alpha)));
                }
            }
            continue;
        }
        float l0 = st == CV_GIZMO_BOTH ? 0.67f : 0.f;     /* the cube's own place stays clear of lines */
        nk_stroke_line(cv, cx + (x - cx) * l0, cy + (y - cy) * l0, x, y, (st == CV_GIZMO_AXES ? 2.5f : 2.2f) * s, c);
        nk_fill_circle(cv, rc, h ? mixw(c, st == CV_GIZMO_AXES ? 1.f : 0.45f) : c);
        if (st != CV_GIZMO_AXES) {                      /* a lit sphere: a highlight up and left */
            nk_fill_circle(cv, nk_rect(x - br * 0.55f, y - br * 0.6f, br * 0.8f, br * 0.7f), nk_rgba(255, 255, 255, (nk_byte)(70 * alpha * cue)));
            nk_stroke_circle(cv, rc, 1.f * s, nk_rgba(c.r / 2, c.g / 2, c.b / 2, c.a));
        }
        float tw = font->width(font->userdata, font->height, names[t[i].axis], 1);
        nk_draw_text(cv, nk_rect(x - tw * 0.5f, y - font->height * 0.5f, tw + 1, font->height),
                     names[t[i].axis], 1, font, nk_rgba(0, 0, 0, 0), nk_rgba(20, 20, 20, (nk_byte)(255 * alpha)));
    }
    if (st == CV_GIZMO_AXES) {
        struct nk_rect centre = nk_rect(cx - 5 * s, cy - 5 * s, 10 * s, 10 * s);
        nk_fill_circle(cv, centre, uii_on_bg());
        const char* proj = G.cam.ortho ? "ortho" : "persp";
        float pw = font->width(font->userdata, font->height, proj, (int)strlen(proj));
        ink_text(cv, font, cx - pw * 0.5f, b.y + b.h - font->height - 2 * s, pw + 1, proj, uii_on_bg());
    }
}

/* ---- the camera moves ------------------------------------------------------------------ */

static void look_from(const float d[3]) {
    app_view_push();
    app_view_dir(v3_make(d[0], d[1], d[2]));
}

/* a click at (x, y) in the gizmo: a button, an axis end or ball, a region of the cube */
static void click_at(struct nk_rect b, int st, float s, float x, float y) {
    int btn = is_rich(st) ? gizmo_btn_at(b, s, st, x, y) : -1;
    if (btn >= 0) {
        if (btn <= GB_ROLL_CW) app_view_arrow(btn);
        else if (btn == GB_HOME) app_home_go();
        return;
    }
    cv_vc_ball t[6];
    int i = st == CV_GIZMO_CUBE ? -1 : tip_at(b, st, s, x, y, t);
    float d[3];
    if (i >= 0) { cv_vc_ball_dir(&t[i], d); look_from(d); return; }
    if (is_cube(st)) {
        int reg = viewcube_hit(b, st == CV_GIZMO_BOTH, x, y);
        if (reg >= 0) { cv_vc_region_dir(reg, d); look_from(d); }
        return;
    }
    if (st == CV_GIZMO_AXES) {                           /* the centre: the iso view, the zoom kept */
        float cx, cy, R, br;
        tips_geo(b, st, s, &cx, &cy, &R, &br);
        if (fabsf(x - cx) < 5 * s && fabsf(y - cy) < 5 * s) {
            float dist = G.cam.dist;
            v3 tg = G.cam.target;
            app_view(CV_VIEW_ISO);
            G.cam.dist = dist;
            G.cam.target = tg;
        }
    }
}

/* a press on the cube or balls, its drag and its release; false while the gizmo itself is being moved */
static void rich_gesture(struct nk_context* ctx, struct nk_rect b, int st, float s) {
    const struct nk_input* in = &ctx->input;
    const struct nk_mouse_button* lb = &in->mouse.buttons[NK_BUTTON_LEFT];
    float mx = in->mouse.pos.x, my = in->mouse.pos.y;
    if (!gest.armed && !move_drag.down && lb->down && lb->clicked) {
        float cx = lb->clicked_pos.x, cy = lb->clicked_pos.y;
        struct nk_window* w = uii_window_at(ctx, cx, cy);
        if (w && !strcmp(w->name_string, "axes") && cx >= b.x && cy >= b.y && cx < b.x + b.w && cy < b.y + b.h) {
            gest.armed = true; gest.moved = false;
            gest.px = gest.lx = cx; gest.py = gest.ly = cy;
            gest.btn = gizmo_btn_at(b, s, st, cx, cy);
        }
    }
    if (!gest.armed) return;
    if (!lb->down) {                                    /* let go */
        gest.armed = false;
        if (!gest.moved && (gest.btn < 0 || gizmo_btn_at(b, s, st, mx, my) == gest.btn)) click_at(b, st, s, gest.px, gest.py);
        return;
    }
    if (gest.btn >= 0) return;
    if (!gest.moved && fabsf(mx - gest.px) + fabsf(my - gest.py) > 4) gest.moved = true;
    if (gest.moved) {                                   /* the main view's turn: the same feel */
        cam_orbit(-(mx - gest.lx) * 0.008f, (my - gest.ly) * 0.008f);
        gest.lx = mx; gest.ly = my;
        app_wake();
    }
}

/* ---- the window ---------------------------------------------------------------------- */

void window_axes(struct nk_context* ctx, float s) {
    if (!app_gizmo_on()) { gest.armed = false; return; }
    int st = G.gizmo_style;
    bool rich = is_rich(st), shift = (ui_mouse_mods & SAPP_MODIFIER_SHIFT) != 0;
    cv_box gb = uii_gizmo_box(s), grip = { 0 };
    if (rich) {
        struct nk_rect g = gizmo_btn_rect(nk_rect(gb.x, gb.y, gb.w, gb.h), s, GB_GRIP);
        grip = (cv_box){ g.x, g.y, g.w, g.h };
    }
    overlay_drag_h(ctx, &move_drag, "axes", gb, rich && !shift ? grip : gb, 0, &G.gizmo_pos, s);
    if (move_drag.moving) {               /* the drag set the anchor of the real box: keep it as the square's */
        cv_box v = view_box(), b = cv_anchor_place(G.gizmo_pos, v, gb.w, gb.h, s);
        float ref = GIZMO_PX * s;
        G.gizmo_pos = cv_anchor_from_box((cv_box){ b.x + 0.5f * (b.w - ref), b.y + 0.5f * (b.h - ref), ref, ref }, v, s);
    }
    gb = uii_gizmo_box(s);
    struct nk_rect wr = nk_rect(gb.x, gb.y, gb.w, gb.h);
    bool busy = move_drag.moving || move_drag.dropped || (gest.armed && gest.moved);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_color(nk_rgba(0, 0, 0, 0)));
    nk_style_push_float(ctx, &ctx->style.window.border, 0);
    if (begin_background(ctx, "axes", wr, NK_WINDOW_NO_SCROLLBAR)) {
        nk_window_set_bounds(ctx, "axes", wr);
        struct nk_command_buffer* cv = nk_window_get_canvas(ctx);
        nk_push_scissor(cv, wr);                  /* the whole box, not the padded content region */
        const struct nk_input* in = &ctx->input;
        float alpha = style_alpha(st);
        bool over = nk_input_is_mouse_hovering_rect(in, wr);
        int btn = rich && over ? gizmo_btn_at(wr, s, st, in->mouse.pos.x, in->mouse.pos.y) : -1;
        if (is_cube(st)) {
            int hot = over && !busy && btn < 0 && !gest.armed ? viewcube_hit(wr, st == CV_GIZMO_BOTH, in->mouse.pos.x, in->mouse.pos.y) : -1;
            viewcube_draw(ctx, cv, wr, s, alpha, st == CV_GIZMO_BOTH, hot);
        }
        if (st != CV_GIZMO_CUBE) draw_tips(ctx, cv, wr, st, s, alpha, over && !busy && btn < 0 && !gest.armed);
        if (rich) {
            gizmo_btn_draw(ctx, cv, wr, s, st, fmaxf(alpha, 0.6f));
            if (over && !busy) {
                if (btn == GB_GRIP) tip_show(ctx, "Drag to move the gizmo (Shift+drag anywhere on it does too). A drag on the cube itself turns the model");
                else if (btn == GB_HOME) tip_show(ctx, "Home view: the one set from the right-click menu, else the iso view");
                else if (btn >= 0) tip_show(ctx, btn <= GB_TURN_R ? "Turn the view 90 degrees" : "Roll the view 90 degrees");
            }
            rich_gesture(ctx, wr, st, s);
        } else if (move_drag.clicked) {
            click_at(wr, st, s, move_drag.px, move_drag.py);
        }
        if (nk_input_is_mouse_click_in_rect(in, NK_BUTTON_RIGHT, wr)) {
            G.gizmo_menu = true; G.gizmo_menu_x = in->mouse.pos.x; G.gizmo_menu_y = in->mouse.pos.y;
        }
    }
    nk_end(ctx);
    nk_style_pop_float(ctx);
    nk_style_pop_style_item(ctx);
}
