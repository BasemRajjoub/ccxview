/* ui_pvd.c -- the progress box of "Export all steps for ParaView": a small centred modal
   window over a dimmed view, the increment k of n, the file being written and a Cancel
   button. While the export runs ui_pvd_event takes every event: Esc cancels, the mouse
   reaches Nuklear only over the box, so nothing else in the program answers. */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include "ui_int.h"

#define WIN "Exporting for ParaView"

static struct nk_rect g_box;             /* where the box was drawn last, for the event gate */

static bool in_box(float x, float y) {
    return x >= g_box.x && x < g_box.x + g_box.w && y >= g_box.y && y < g_box.y + g_box.h;
}

bool ui_pvd_event(const sapp_event* ev) {
    if (ev->type == SAPP_EVENTTYPE_KEY_DOWN && ev->key_code == SAPP_KEYCODE_ESCAPE) { app_pvd_cancel(); return true; }
    bool mouse = ev->type == SAPP_EVENTTYPE_MOUSE_DOWN || ev->type == SAPP_EVENTTYPE_MOUSE_UP || ev->type == SAPP_EVENTTYPE_MOUSE_MOVE;
    if (mouse && in_box(ev->mouse_x, ev->mouse_y)) snk_handle_event(ev);
    return true;
}

void uii_window_pvd(struct nk_context* ctx, float s, float row, int fw, int fh) {
    int done, total;
    const char* file;
    if (!app_pvd_progress(&done, &total, &file)) return;
    /* the dimmed view: a window over the others, under the box (made first) */
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_color(nk_rgba(0, 0, 0, 120)));
    nk_style_push_vec2(ctx, &ctx->style.window.padding, nk_vec2(0, 0));
    nk_style_push_float(ctx, &ctx->style.window.border, 0);
    if (nk_begin(ctx, "pvddim", nk_rect(0, 0, (float)fw, (float)fh), NK_WINDOW_NO_INPUT | NK_WINDOW_NO_SCROLLBAR)) {}
    nk_end(ctx);
    nk_style_pop_float(ctx);
    nk_style_pop_vec2(ctx);
    nk_style_pop_style_item(ctx);

    float w = CV_MIN(420 * s, fw * 0.92f);
    float h = 4 * row + 6 * ctx->style.window.spacing.y + 2 * ctx->style.window.padding.y + 30 * s;
    g_box = nk_rect((fw - w) / 2, (fh - h) / 2, w, h);
    if (nk_begin(ctx, WIN, g_box, NK_WINDOW_TITLE | NK_WINDOW_BORDER | NK_WINDOW_NO_SCROLLBAR)) {
        nk_window_set_bounds(ctx, WIN, g_box);
        char line[320];
        nk_layout_row_dynamic(ctx, row, 1);
        uii_test_mark(ctx, "#pvd box");
        snprintf(line, sizeof line, "increment %d of %d", CV_MIN(done + 1, total), total);
        nk_label(ctx, line, NK_TEXT_CENTERED);
        nk_size cur = (nk_size)done;
        nk_style_push_style_item(ctx, &ctx->style.progress.cursor_normal, nk_style_item_color(P.accent));
        nk_progress(ctx, &cur, (nk_size)CV_MAX(total, 1), NK_FIXED);
        nk_style_pop_style_item(ctx);
        nk_label_colored(ctx, file, NK_TEXT_CENTERED, P.dim);
        tip(ctx, "Cancel: stop and delete the files written so far (Esc)");
        if (nk_button_label(ctx, "Cancel")) app_pvd_cancel();
    }
    nk_end(ctx);
}
