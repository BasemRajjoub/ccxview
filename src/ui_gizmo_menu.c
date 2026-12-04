/* ui_gizmo_menu.c -- the corner gizmo's right-click menu: its style, size and opacity,
   perspective / orthographic, the standard views, the model's home view, and the
   gizmo's own place. A small window at the click, closed by a press outside it or by an
   action (the sliders and the style leave it open to try). */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include <string.h>
#include "ui_int.h"

static void view_named(const char* name) {
    for (int f = 0; f < 6; f++)
        if (!strcmp(cv_vc_face_label(f, G.up_z), name)) {
            float d[3];
            cv_vc_face_normal(f, d);
            app_view_push();
            app_view_dir(v3_make(d[0], d[1], d[2]));
        }
}

void window_gizmo_menu(struct nk_context* ctx, float s, float row, int fw, int fh) {
    static bool was_open;
    if (!G.loaded) return;                       /* opened from the command line before the model is in */
    if (!G.gizmo_menu || !app_gizmo_on()) {
        G.gizmo_menu = false;
        if (was_open) nk_window_show(ctx, "Gizmo menu", NK_HIDDEN);
        was_open = false;
        return;
    }
    int cube = G.gizmo_style == CV_GIZMO_CUBE || G.gizmo_style == CV_GIZMO_BOTH;
    float w = 250 * s, h = 2 * ctx->style.window.padding.y + 12 * s + (14 + cube) * (row + ctx->style.window.spacing.y);   /* Style + 5, 2 sliders, (triad), ortho, 2 view rows, 3 */
    struct nk_rect r = nk_rect(CV_MAX(CV_MIN(G.gizmo_menu_x, fw - w - 4), 4), CV_MAX(CV_MIN(G.gizmo_menu_y, fh - h - 4), 4), w, h);
    if (!was_open) { nk_window_show(ctx, "Gizmo menu", NK_SHOWN); nk_window_set_focus(ctx, "Gizmo menu"); }
    was_open = true;
    bool close = false;
    if (nk_begin(ctx, "Gizmo menu", r, NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_window_set_bounds(ctx, "Gizmo menu", r);
        static const char* const styles[] = { "Axes", "Cube", "Axes + cube", "Balls", "Off" };
        nk_layout_row_dynamic(ctx, row, 1);
        nk_label(ctx, "Style", NK_TEXT_LEFT);
        for (int i = 0; i < CV_GIZMO_N; i++) {
            char mk[40];
            snprintf(mk, sizeof mk, "#gizmo menu %s", styles[i]);
            nk_layout_row_dynamic(ctx, row, 1);
            uii_test_mark(ctx, mk);
            bool sel = G.gizmo_style == i;          /* nk_select_label gives the new state: a click is a change */
            if (sel) {                              /* the style in use: accent text on a marked row */
                nk_style_push_color(ctx, &ctx->style.selectable.text_normal_active, P.accent);
                nk_style_push_color(ctx, &ctx->style.selectable.text_hover_active, P.accent);
            }
            char lb[40];
            snprintf(lb, sizeof lb, "%s%s", styles[i], sel ? "   (in use)" : "");
            bool now = nk_select_label(ctx, lb, NK_TEXT_LEFT, sel);
            if (sel) { nk_style_pop_color(ctx); nk_style_pop_color(ctx); }
            if (now != sel && !sel) { G.gizmo_style = i; G.hide_axes = i == CV_GIZMO_OFF ? G.hide_axes : false; close = true; }
            else if (now != sel) close = true;      /* the one in use clicked again: just close */
        }
        uii_hsep(ctx, s);
        uik_float(ctx, "size", &G.gizmo_size, 0.5f, 2.5f, 0.1f, "The gizmo's scale, every style");
        uik_float(ctx, "opacity", &G.gizmo_opacity, 0.2f, 1.f, 0.05f, "How solid it is: 1 solid, lower to see the model through it");
        uii_test_mark(ctx, "#gizmo menu triad");
        if (cube) uik_check(ctx, "axes triad on the cube", &G.gizmo_cube_axes, "The small X, Y, Z triad at the cube's corner");
        nk_layout_row_dynamic(ctx, row, 1);
        uii_test_mark(ctx, "#gizmo menu ortho");
        if (nk_select_label(ctx, G.cam.ortho ? "Perspective" : "Orthographic", NK_TEXT_LEFT, nk_false)) G.cam.ortho = !G.cam.ortho;
        static const char* const views[2][4] = { { "Front", "Back", "Left", "Right" }, { "Top", "Bottom", "Iso", NULL } };
        for (int line = 0; line < 2; line++) {
            nk_layout_row_dynamic(ctx, row, line ? 3 : 4);
            for (int i = 0; i < 4 && views[line][i]; i++) {
                char mk[40];
                snprintf(mk, sizeof mk, "#gizmo menu %s", views[line][i]);
                uii_test_mark(ctx, mk);
                if (nk_button_label(ctx, views[line][i])) {
                    if (!strcmp(views[line][i], "Iso")) app_view(CV_VIEW_ISO); else view_named(views[line][i]);
                }
            }
        }
        nk_layout_row_dynamic(ctx, row, 1);
        uii_test_mark(ctx, "#gizmo menu sethome");
        if (nk_select_label(ctx, "Set current view as home", NK_TEXT_LEFT, nk_false)) { app_home_set(); close = true; }
        uii_test_mark(ctx, "#gizmo menu home");
        if (nk_select_label(ctx, G.home.set ? "Home" : "Home (the iso view: none set)", NK_TEXT_LEFT, nk_false)) { app_home_go(); close = true; }
        uii_test_mark(ctx, "#gizmo menu reset");
        if (nk_select_label(ctx, "Reset position", NK_TEXT_LEFT, nk_false)) { G.gizmo_pos.set = false; close = true; }
        /* a press anywhere outside closes it */
        const struct nk_input* in = &ctx->input;
        if ((nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT) || nk_input_is_mouse_pressed(in, NK_BUTTON_RIGHT)) &&
            !nk_input_is_mouse_hovering_rect(in, r) && !close)
            close = true;
    }
    nk_end(ctx);
    if (close) G.gizmo_menu = false;
}
