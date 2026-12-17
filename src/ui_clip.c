/* ui_clip.c -- the View panel's clip plane controls: invert, fill, the cut's edges, the
   position, and the plane put through one node or three (typed, or picked in the view). */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include "ui_int.h"

static int id_box(struct nk_context* ctx, int v, const char* help) {
    tip(ctx, help);
    return nk_propertyi(ctx, "#", 0, v, 2000000000, 1, 1.f);
}

void uii_clip_body(struct nk_context* ctx) {
    static int one = 1, tri[3] = { 1, 2, 3 };
    uik_check2(ctx, "invert", &G.clip_flip, "Keep the other side instead (invert)",
               "fill", &G.clip_cap, "Fill the cut through solid elements, coloured by the field (off: hollow)");
    uik_check(ctx, "cut edges", &G.clip_edges, "Draw the element edges on the filled cut, like ParaView's Surface With Edges");
    if (!G.clip_free) {                     /* a copy: the slider holds it to 0..1, a node drawn beyond the box need not be */
        float pos = CV_MIN(CV_MAX(G.clip_pos, 0.f), 1.f);
        if (uik_float(ctx, "position", &pos, 0.f, 1.f, 0.002f, "Where the plane sits along the axis, as a share of the model's size"))
            G.clip_pos = pos;
    }

    /* through one node: along the axis chosen above, at that node's coordinate */
    uik_label_row(ctx, "through node", "Put the plane through a node (its id in the file), along the axis above", 56);
    int v = id_box(ctx, one, "The node's id in the file; the plane moves there at once (where the node is drawn now)");
    if (v != one) { one = v; app_clip_node((uint32_t)one); }
    tip(ctx, "Pick one node: the next click on the model puts the plane through it");
    if (nk_button_label(ctx, G.clip_arm == 1 ? "click..." : "pick")) app_clip_arm(G.clip_arm == 1 ? 0 : 1);

    /* through three nodes: any direction, and the centre of the circle through them marked */
    uik_cols(ctx, 3);
    for (int k = 0; k < 3; k++) tri[k] = id_box(ctx, tri[k], "A node (its id in the file) of the three the plane runs through");
    static const char* names[] = { "through 3", "pick 3", "to axis", "copy" };
    static const char* tips[] = {
        "The plane through the three nodes above, at any angle; the centre of the circle they make is marked",
        "Pick three nodes: click them on the model one after the other",
        "Back to a plane along the axis",
        "The plane and the circle's centre as text (centre and radius of a hole: three nodes on its edge)",
    };
    int b = uik_buttons(ctx, NULL, G.clip_free ? 4 : 3, names, tips);
    if (b == 0) app_clip_three((uint32_t[3]){ (uint32_t)tri[0], (uint32_t)tri[1], (uint32_t)tri[2] });
    if (b == 1) app_clip_arm(G.clip_arm >= 2 ? 0 : 2);
    if (b == 2) G.clip_free = false;
    if (b == 3) { char t[400]; app_clip_text(t, sizeof t); sapp_set_clipboard_string(t); }
    if (G.clip_arm >= 2) {
        char t[80];
        snprintf(t, sizeof t, "click node %d of 3 on the model", G.clip_arm - 1);
        uik_note(ctx, t);
    }
    if (G.clip_free) {
        char t[160];
        snprintf(t, sizeof t, "centre %.6g  %.6g  %.6g", G.clip_c[0], G.clip_c[1], G.clip_c[2]);
        uik_note(ctx, t);
        snprintf(t, sizeof t, "radius %.6g", G.clip_r);
        uik_note(ctx, t);
    }
}

/* Saved planes: the plane shown kept under a name, with the model (its .ccxview); a
   tick shows one (the clip on, at that plane), unticking it switches the clip off.
   Shown with the clip off too, so a saved plane is one click away. */
void uii_clip_saved(struct nk_context* ctx) {
    static char name[48];
    float s = ui_scale();
    int n = app_clip_saved_count();
    if (!G.clip_on && !n) return;
    if (G.clip_on) {
        uik_wide_row(ctx, 56 * s);
        tip(ctx, "A name for the plane shown (empty: plane 1, plane 2 ...)");
        nk_edit_string_zero_terminated(ctx, NK_EDIT_FIELD, name, (int)sizeof name, nk_filter_default);
        uii_test_mark(ctx, "#clip save");
        tip(ctx, "Keep the plane shown under this name, with the model (its .ccxview): tick it below to come back to it");
        if (nk_button_label(ctx, "save") && app_clip_save(name)) name[0] = 0;
    }
    int drop = -1;
    for (int i = 0; i < n; i++) {
        const cv_clip_saved* p = app_clip_saved_at(i);
        char what[96], tp[200], mk[80];
        app_clip_saved_text(i, what, sizeof what);
        snprintf(tp, sizeof tp, "%s: show this plane (untick: the clip off)", what);
        uik_wide_row(ctx, 40 * s);
        nk_bool on = app_clip_saved_shown(i);
        snprintf(mk, sizeof mk, "#clip plane %s", p->name);
        uii_test_mark(ctx, mk);
        tip(ctx, tp);
        if (nk_checkbox_label(ctx, p->name, &on)) {
            if (on && !app_clip_saved_show(i)) snprintf(G.note, sizeof G.note, "clip: a node of \"%s\" is not in this model", p->name), G.note_t = cv_now();
            if (!on) G.clip_on = false;
        }
        snprintf(mk, sizeof mk, "#clip del %s", p->name);
        uii_test_mark(ctx, mk);
        tip(ctx, "Forget this saved plane");
        if (nk_button_label(ctx, "del")) drop = i;
    }
    if (drop >= 0) app_clip_saved_delete(drop);
}
