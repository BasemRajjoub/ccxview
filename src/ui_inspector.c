/* ui_inspector.c -- the panes at the sides of the view: their widths (dragged by the
   inner edge, kept in the settings), the buttons and keys that hide and show them
   ([ the Scene pane, ] the Inspector), and the Inspector itself: a fixed window at
   the right with its tabs, Inspect | Selection | Measure. */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include "icons.h"
#include <math.h>
#include "ui_int.h"

/* ---- widths and the edges ------------------------------------------------------- */

static struct {
    float scene_x, insp_x, y0, y1;  /* the inner edges in the last frame, -1 none; the Inspector's top and bottom */
    int drag;                       /* 1 the Scene's edge, 2 the Inspector's, 0 none */
    float x0, w0;                   /* where the drag began, the width then (px) */
    bool cursor;                    /* the resize cursor is ours to put back */
} E = { -1, -1, 0, 0, 0, 0, 0, false };

/* the panes' widths in px this frame, 0 when hidden; the view keeps at least 40 % */
void uii_pane_widths(float W, float s, float* sw, float* iw) {
    bool loaded = G.loaded && !G.hide_panels;
    float a = G.hide_panels ? 0 : !loaded || G.scene_on ? CV_MAX(G.scene_w, 120.f) * s : 0;
    float b = loaded && G.insp_on ? CV_MAX(G.insp_w, 120.f) * s : 0;
    float room = 0.6f * W;
    if (a + b > room && a + b > 0) { float k = room / (a + b); a *= k; b *= k; }
    *sw = roundf(a); *iw = roundf(b);
}

/* a grab zone a few pixels wide, on the view's side of each inner edge */
static int edge_at(float x, float y, float s) {
    float g = 5 * s;
    if (E.scene_x >= 0 && x >= E.scene_x - 1 && x < E.scene_x + g && y < E.y1) return 1;
    if (E.insp_x >= 0 && x > E.insp_x - g && x <= E.insp_x + 1 && y >= E.y0 && y < E.y1) return 2;
    return 0;
}

bool uii_pane_edge_captured(float x, float y) { return E.drag || edge_at(x, y, U.scale); }

/* the edges this frame (-1: no edge), then a press on one drags it */
/* g: the floating panes' gap, the panes' outer edges that far in */
void uii_pane_edges(struct nk_context* ctx, float s, float W, float g, float scene_l, float scene_x, float insp_x, float y0, float y1) {
    E.scene_x = scene_x; E.insp_x = insp_x; E.y0 = y0; E.y1 = y1;
    const struct nk_input* in = &ctx->input;
    float mx = in->mouse.pos.x, my = in->mouse.pos.y;
    int over = edge_at(mx, my, s);
    bool popup = false;
    for (struct nk_window* w = ctx->begin; w; w = w->next)
        if (!(w->flags & NK_WINDOW_HIDDEN) && w->popup.win && w->popup.active && w->popup.type != NK_PANEL_TOOLTIP) popup = true;
    if (!E.drag && over && !popup && nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT)) {
        E.drag = over; E.x0 = mx; E.w0 = over == 1 ? scene_x - scene_l : W - insp_x - g;
    }
    if (E.drag && !in->mouse.buttons[NK_BUTTON_LEFT].down) E.drag = 0;
    float other = E.drag == 1 ? (insp_x >= 0 ? W - insp_x : 0) : scene_x >= 0 ? scene_x : 0;
    float most = CV_MAX((0.6f * W - other) / s, 120.f);        /* the view keeps its 40 % */
    if (E.drag == 1) G.scene_w = CV_MIN(CV_MAX((E.w0 + mx - E.x0) / s, 120.f), most);
    if (E.drag == 2) G.insp_w = CV_MIN(CV_MAX((E.w0 - (mx - E.x0)) / s, 120.f), most);
    bool want = (over && !popup) || E.drag;
    if (want != E.cursor) sapp_set_mouse_cursor(want ? SAPP_MOUSECURSOR_RESIZE_EW : SAPP_MOUSECURSOR_DEFAULT);
    E.cursor = want;
}

/* ---- the buttons that hide and show them ----------------------------------------- */

/* a small button in the row laid out: which 0 the Scene pane, 1 the Inspector */
void uii_pane_button(struct nk_context* ctx, int which) {
    bool* on = which ? &G.insp_on : &G.scene_on;
    bool left = which ? !*on : *on;              /* the chevron points where the pane goes */
    tip(ctx, which ? (*on ? "Hide the Inspector (])" : "Show the Inspector: what was clicked, the selection, the measurements (])")
                   : (*on ? "Hide the Scene pane ([)" : "Show the Scene pane: layers, groups, fields, view, export ([)"));
    if (nk_button_label(ctx, left ? IC_CHEVRON_LEFT : IC_CHEVRON_RIGHT)) *on = !*on;
}

/* ---- the Inspect tab ----------------------------------------------------------- */

/* the field at the probe now: the field or the step may have changed since the click
   (an integration point keeps the value found then) */
static float probe_value_now(void) {
    if (!G.has_field) return NAN;
    if (app_nrec_active()) return nrec_value(G.probe.elem, G.probe.node);
    if (app_en_active()) return app_en_probe(G.probe.elem, G.probe.node);       /* the element's own value at the node */
    if (G.probe_ip) return G.probe_value;
    if ((G.elem_mode || G.field_src == 1) && G.elem_val) return G.elem_val[G.probe.elem];
    return G.scalar ? G.scalar[G.probe.node] : NAN;
}

/* "S Mises = 4.5e2", "point 3: S Mises = 4.5e2"; over a face or edge picked, the
   average; "no field" */
void uii_probe_value_text(char* out, size_t n) {
    char num[32];
    uint32_t nd[8];
    if (G.has_field && (app_pick_nodes(nd) || G.probe_avg)) {
        int h = app_pick_head();
        fmt_num(num, sizeof num, app_avg_value(G.probe.node, G.probe.elem, G.probe_face, G.probe_edge, h));
        snprintf(out, n, "%s (averaged) = %s", G.field_label, num);
        return;
    }
    float tp, bt;
    if (G.has_field && app_en_active() && app_en_own(G.probe.elem, G.probe.node, &tp, &bt) == 2) {   /* a shell: its two surfaces */
        char b2[32];
        fmt_num(num, sizeof num, tp); fmt_num(b2, sizeof b2, bt);
        snprintf(out, n, "%s top = %s, bottom = %s", G.field_label, num, b2);
        return;
    }
    float v = probe_value_now();
    fmt_num(num, sizeof num, v);
    if (app_field_category(v)) snprintf(num, sizeof num, "%s", app_field_category(v));
    if (!G.has_field) snprintf(out, n, "no field");
    else if (G.probe_ip) snprintf(out, n, "point %d: %s = %s", G.probe_ip, G.field_label, num);
    else snprintf(out, n, "%s%s = %s", G.field_label, G.elem_mode ? " (elem)" : "", num);
}

/* "node 123  element 4  S Mises = 4.5e2": the probe in a line (the status bar) */
void uii_probe_readout(char* out, size_t n) {
    char v[160];
    uint32_t nd[8];
    int k = app_pick_nodes(nd), h = app_pick_head();
    uii_probe_value_text(v, sizeof v);
    const uint32_t* id = G.frd.node_id;
    if (k && h == CV_PK_FACE)
        snprintf(out, n, "face S%u of element %u  %s", (G.probe_face & 7) + 1, G.frd.elem_id[G.probe_face >> 3], v);
    else if (k) snprintf(out, n, "edge %u - %u  %s", id[nd[0]], id[nd[k - 1]], v);
    else if (h == CV_PK_ELEM) {
        if (G.probe_id_only) snprintf(out, n, "element %u  %s", G.frd.elem_id[G.probe.elem], v);
        else snprintf(out, n, "element %u  node %u  %s", G.frd.elem_id[G.probe.elem], id[G.probe.node], v);
    } else {
        if (G.probe_id_only) snprintf(out, n, "node %u  %s", id[G.probe.node], v);
        else snprintf(out, n, "node %u  element %u  %s", id[G.probe.node], G.frd.elem_id[G.probe.elem], v);
    }
}

/* what a click picks, a box for each kind (never none): node, element, face, edge;
   the Selection tab's "takes" row too (rows: its own tips) */
void uii_kind_boxes(struct nk_context* ctx, const char* const tips[CV_PK_N]) {
    static const char* name[CV_PK_N] = { "node", "element", "face", "edge" };
    int was = G.pick_kinds;
    for (int k = 0; k < CV_PK_N; k++) {
        nk_bool on = app_pk(k);
        tip(ctx, tips[k]);
        if (uim_on(ctx) ? uim_chip(ctx, name[k], &on) : nk_checkbox_label(ctx, name[k], &on)) G.pick_kinds = on ? G.pick_kinds | 1 << k : G.pick_kinds & ~(1 << k);
    }
    if (!G.pick_kinds) G.pick_kinds = was;            /* one stays ticked */
    if (G.pick_kinds != was) app_pin_sync();
}

static void kind_row(struct nk_context* ctx, float s, float row) {
    static const char* const tips[CV_PK_N] = {
        "Inspect a node (exclusive mode: switches the active inspection target to Node)",
        "Inspect an element (exclusive mode: switches the active inspection target to Element)",
        "Inspect a face of an element (exclusive mode: switches the active inspection target to Face)",
        "Inspect an element's edge (exclusive mode: switches the active inspection target to Edge)",
    };
    static const char* const word[CV_PK_N] = { "Node", "Element", "Face", "Edge" };
    int head = app_pick_head();
    nk_layout_row_template_begin(ctx, row);
    nk_layout_row_template_push_static(ctx, 44 * s);
    for (int k = 0; k < CV_PK_N; k++) nk_layout_row_template_push_dynamic(ctx);
    nk_layout_row_template_end(ctx);
    nk_label_colored(ctx, "Mode", NK_TEXT_LEFT, P.dim);
    for (int k = 0; k < CV_PK_N; k++) {
        bool active = (head == k);
        tip(ctx, tips[k]);
        if (active) nk_style_push_color(ctx, &ctx->style.button.text_normal, P.accent_text);
        if (nk_button_label(ctx, word[k])) {
            int nw = 1 << k;
            if (G.pick_kinds != nw) {
                G.pick_kinds = nw;
                if (G.pin_sel >= 0) app_pin_sync();
                else G.probe_on = false;            /* separate modes: pick a fresh entity for the new mode */
                app_pick_sync();
            }
        }
        if (active) nk_style_pop_color(ctx);
    }
}

/* nothing picked: the model in a few lines */
static void model_summary(struct nk_context* ctx, float s, float row) {
    char t[200], a[32], b[32];
    uik_cols(ctx, 1);
    uii_test_mark(ctx, "#model summary");
    nk_label_colored(ctx, cv_basename(G.path), NK_TEXT_LEFT, P.accent);
    snprintf(t, sizeof t, "%u nodes, %u elements", G.frd.n_nodes, G.frd.n_elems);
    nk_label(ctx, t, NK_TEXT_LEFT);
    const cv_frd_head* hd = &G.frd.head;
    if (hd->pgm[0] || hd->code[0]) {                 /* the solver: PGM (CalculiX) else the 1C code (FEMAST) */
        snprintf(t, sizeof t, "solver: %s", hd->pgm[0] ? hd->pgm : hd->code);
        nk_label(ctx, t, NK_TEXT_LEFT);
    }
    if (G.frd.n_steps > 0) {
        const cv_step* st = &G.frd.steps[G.step];
        if (G.at_t0) snprintf(t, sizeof t, "unloaded state (before increment 1)");
        else snprintf(t, sizeof t, "step %d  increment %d  (%d of %d)", st->step, st->inc, G.step + 1, G.frd.n_steps);
        nk_label(ctx, t, NK_TEXT_LEFT);
        snprintf(t, sizeof t, st->modal ? "frequency %g" : "time %g", G.at_t0 ? 0.0 : st->time);
        nk_label(ctx, t, NK_TEXT_LEFT);
    }
    if (G.has_field) {
        snprintf(t, sizeof t, "%s%s", G.field_label, G.elem_mode ? " (per element)" : "");
        nk_label(ctx, t, NK_TEXT_LEFT);
        fmt_num(a, sizeof a, G.data_min); fmt_num(b, sizeof b, G.data_max);
        snprintf(t, sizeof t, "   from %s to %s", a, b);
        nk_label(ctx, t, NK_TEXT_LEFT);
    } else nk_label(ctx, "no field", NK_TEXT_LEFT);
    units_summary(a, sizeof a);
    snprintf(t, sizeof t, "units: %s", a);
    nk_label(ctx, t, NK_TEXT_LEFT);
    uii_hsep(ctx, s);
    const char* hint = "click the model: a node and its element";
    const struct nk_user_font* hf = ctx->style.font;
    bool fits = hf->width(hf->userdata, hf->height, hint, (int)strlen(hint)) + 2 * ctx->style.text.padding.x <= ctx->current->layout->bounds.w;
    nk_layout_row_dynamic(ctx, fits ? row : 2.f * row, 1);
    if (fits) nk_label_colored(ctx, hint, NK_TEXT_LEFT, P.dim);
    else nk_label_colored_wrap(ctx, hint, P.dim);
}

/* the probed node and element: organized into clean collapsible tree categories */
static void probe_rows(struct nk_context* ctx, float s, float row) {
    const cv_pick* p = &G.probe;
    char t[200];
    uii_probe_readout(t, sizeof t);
    uik_cols(ctx, 1);
    tip(ctx, "What is probed and the field there (below: organized into collapsible categories)");
    nk_label_colored(ctx, t, NK_TEXT_LEFT, P.accent);
    uint32_t nd[8];
    if (app_pk(CV_PK_FACE) && !app_pick_nodes_of(CV_PK_FACE, nd))
        nk_label_colored(ctx, "no face picked: click one on the model", NK_TEXT_LEFT, P.dim);
    if (app_pk(CV_PK_EDGE) && !app_pick_nodes_of(CV_PK_EDGE, nd))
        nk_label_colored(ctx, "no edge picked: click near one", NK_TEXT_LEFT, P.dim);

    /* quick actions bar: Pin / Copy / Clear */
    int cur_pin = app_pin_find_probe();
    uik_cols(ctx, 3);
    tip(ctx, cur_pin >= 0 ? "Unpin this tag from the view" : "Pin this tag so it stays in the view while you probe other points (up to 16)");
    if (nk_button_label(ctx, cur_pin >= 0 ? "Unpin" : G.n_pins ? "Pin more" : "Pin")) {
        if (app_pin_toggle() && app_pin_find_probe() >= 0) G.probe_tag = true;
    }
    tip(ctx, "Element, node and value to the clipboard");
    if (nk_button_label(ctx, "Copy")) {
        uii_probe_readout(t, sizeof t);
        sapp_set_clipboard_string(t);
    }
    tip(ctx, "Clear the probe (and a pending path or measurement, the selection)");
    if (nk_button_label(ctx, "Clear")) { G.probe_on = false; G.path_arm = false; app_measure_cancel(); app_sel_clear(); return; }

    uii_hsep(ctx, s);

    /* Category 1: Tag & Display options (collapsible checkbox tree) */
    static int tag_tree = 0;
    char tag_hdr[48];
    if (cur_pin >= 0) snprintf(tag_hdr, sizeof tag_hdr, "Tag in view (pin #%d)", cur_pin + 1);
    else snprintf(tag_hdr, sizeof tag_hdr, "Tag in view");
    if (uii_node_check(ctx, tag_hdr, &tag_tree, &G.probe_tag, "show", "A tag in the view beside what is probed: what it is and the value there, in pictures too;\ndrag it where it reads best (T)")) {
        bool chg = false;
        int head = app_pick_head();
        uik_cols(ctx, 2);
        tip(ctx, "Inspect averaged value on node (1-ring) or element (its nodes)");
        if (nk_checkbox_label(ctx, "Averaged", &G.probe_avg)) {
            if (G.probe_avg) G.probe_id_only = true;
            chg = true;
        }
        if (head == CV_PK_ELEM || head == CV_PK_NODE) {
            nk_bool also = !G.probe_id_only;
            tip(ctx, head == CV_PK_ELEM ? "Also show the picked node number beside the element number"
                                        : "Also show the picked element number beside the node number");
            if (nk_checkbox_label(ctx, head == CV_PK_ELEM ? "Also node" : "Also elem", &also)) {
                G.probe_id_only = !also;
                chg = true;
            }
        } else {
            nk_spacing(ctx, 1);
        }
        uik_cols(ctx, 2);
        tip(ctx, "Color numerical field values on tags using the active colormap");
        nk_checkbox_label(ctx, "Color values", &G.probe_tag_val_color);
        tip(ctx, "Draw colored circles on the element/face/edge/averaged nodes (and highlight nodes on selected element)");
        if (nk_checkbox_label(ctx, "Node dots", &G.probe_show_avg_nodes)) chg = true;
        uik_cols(ctx, 2);
        tip(ctx, "Color each node dot & ID by its own colormap value (unchecked: distinct palette so close values stay distinguishable)");
        if (nk_checkbox_label(ctx, "Nodes by val", &G.probe_node_val_color)) chg = true;
        tip(ctx, "Highlight the node, element, face, or edge under the mouse before clicking");
        nk_checkbox_label(ctx, "Hover preview", &G.probe_hover_preview);
        uik_cols(ctx, 2);
        tip(ctx, "Show the tiny pin icon on tags in the view (auto-hidden in exported pictures)");
        nk_checkbox_label(ctx, "Pin icon", &G.probe_tag_pin_icon);
        tip(ctx, "Reset custom resized label box back to auto-fit (or double-click corner grip)");
        if ((G.probe_tag_size[0] > 0 || G.probe_tag_size[1] > 0) && nk_button_label(ctx, "Auto size")) {
            G.probe_tag_size[0] = G.probe_tag_size[1] = 0;
            chg = true;
        }
        static const char* const g_lab[CV_TAG_N] = { "face", "edge", "comp", "node", "elem", "checks", "nodes", "sel", "ip" };
        uik_cols(ctx, 3);
        for (int g = 0; g < CV_TAG_N; g++) {
            nk_bool on = (G.tag_groups >> g & 1) != 0;
            if (nk_checkbox_label(ctx, g_lab[g], &on)) {
                G.tag_groups = on ? (G.tag_groups | (1 << g)) : (G.tag_groups & ~(1 << g));
                chg = true;
            }
        }
        /* Extra fields: show values from any other step fields on this tag even when not plotted */
        if (G.frd.n_steps > 0 && G.step >= 0 && G.step < G.frd.n_steps && G.frd.steps[G.step].nfields > 1) {
            static enum nk_collapse_states f_tree = NK_MINIMIZED;
            const cv_step* st = &G.frd.steps[G.step];
            if (nk_tree_state_push(ctx, NK_TREE_NODE, "Extra fields", &f_tree)) {
                uik_cols(ctx, 2);
                for (int fi = 0; fi < st->nfields && fi < 32; fi++) {
                    if (st->fields[fi].elnod) continue;
                    nk_bool on = (G.tag_fields & (1u << fi)) != 0;
                    if (nk_checkbox_label(ctx, st->fields[fi].name, &on)) {
                        G.tag_fields = on ? (G.tag_fields | (1u << fi)) : (G.tag_fields & ~(1u << fi));
                        chg = true;
                    }
                }
                nk_tree_state_pop(ctx);
            }
        }
        if (chg) app_pin_sync();
        uii_node_pop(ctx);
    }

    /* Category 2: Pinned tags list */
    if (G.n_pins > 0) {
        static enum nk_collapse_states pins_tree = NK_MAXIMIZED;
        char phdr[48];
        snprintf(phdr, sizeof phdr, "Pinned tags (%d)", G.n_pins);
        if (nk_tree_state_push(ctx, NK_TREE_NODE, phdr, &pins_tree)) {
            for (int i = 0; i < G.n_pins; i++) {
                const cv_pin* pn = &G.pins[i];
                int h = app_pick_head_of(pn->pick_kinds, pn->face, pn->edge[0]);
                char lab[64];
                if (h == CV_PK_FACE && pn->face != UINT32_MAX) snprintf(lab, sizeof lab, "#%d face S%u el %u", i + 1, (pn->face & 7) + 1, G.frd.elem_id[pn->face >> 3]);
                else if (h == CV_PK_EDGE && pn->edge[0] < G.frd.n_nodes) snprintf(lab, sizeof lab, "#%d edge %u-%u", i + 1, G.frd.node_id[pn->edge[0]], G.frd.node_id[pn->edge[1]]);
                else if (h == CV_PK_ELEM) snprintf(lab, sizeof lab, "#%d elem %u%s", i + 1, G.frd.elem_id[pn->probe.elem], pn->avg ? " (avg)" : "");
                else snprintf(lab, sizeof lab, "#%d node %u%s", i + 1, G.frd.node_id[pn->probe.node], pn->avg ? " (avg)" : "");
                uik_wide_row(ctx, 26);
                bool sel = i == cur_pin;
                if (sel) nk_style_push_color(ctx, &ctx->style.button.text_normal, P.accent_text);
                if (nk_button_label(ctx, lab)) app_pin_select(i);
                if (sel) nk_style_pop_color(ctx);
                if (nk_button_label(ctx, "x")) { app_pin_remove(i); break; }
            }
            uik_cols(ctx, 2);
            tip(ctx, "Copy all pinned tags as a Markdown table for reports");
            if (nk_button_label(ctx, "Copy table")) {
                static char md[4096];
                size_t o = 0;
                o += (size_t)snprintf(md + o, sizeof md - o, "| # | Type | ID | Field | Value | Mode |\n|---|---|---|---|---|---|\n");
                for (int i = 0; i < G.n_pins && o < sizeof md - 128; i++) {
                    const cv_pin* pn = &G.pins[i];
                    int h = app_pick_head_of(pn->pick_kinds, pn->face, pn->edge[0]);
                    char idbuf[48], valbuf[32];
                    const char* kind = "node";
                    if (h == CV_PK_FACE && pn->face != UINT32_MAX) {
                        kind = "face"; snprintf(idbuf, sizeof idbuf, "S%u el %u", (pn->face & 7) + 1, G.frd.elem_id[pn->face >> 3]);
                    } else if (h == CV_PK_EDGE && pn->edge[0] < G.frd.n_nodes) {
                        kind = "edge"; snprintf(idbuf, sizeof idbuf, "%u-%u", G.frd.node_id[pn->edge[0]], G.frd.node_id[pn->edge[1]]);
                    } else if (h == CV_PK_ELEM) {
                        kind = "element"; snprintf(idbuf, sizeof idbuf, "%u", G.frd.elem_id[pn->probe.elem]);
                    } else {
                        snprintf(idbuf, sizeof idbuf, "%u", G.frd.node_id[pn->probe.node]);
                    }
                    float v = app_pin_value(i);
                    fmt_num(valbuf, sizeof valbuf, v);
                    if (G.has_field && app_field_category(v)) snprintf(valbuf, sizeof valbuf, "%s", app_field_category(v));
                    bool is_avg = pn->avg || h == CV_PK_FACE || h == CV_PK_EDGE;
                    o += (size_t)snprintf(md + o, sizeof md - o, "| %d | %s | %s | %s | %s | %s |\n",
                                          i + 1, kind, idbuf, G.has_field ? G.field_label : "-",
                                          G.has_field ? valbuf : "-", is_avg ? "average" : "value");
                }
                sapp_set_clipboard_string(md);
                snprintf(G.note, sizeof G.note, "copied %d pinned tag%s as a Markdown table", G.n_pins, G.n_pins == 1 ? "" : "s");
                G.note_t = cv_now();
            }
            tip(ctx, "Remove every pinned tag (asks to confirm)");
            if (nk_button_label(ctx, "Delete all")) G.pins_del_confirm = true;
            nk_tree_state_pop(ctx);
        }
    }

    /* Category 3: Tools (Path, Measure, History, Labels, Copy all) */
    static enum nk_collapse_states tools_tree = NK_MAXIMIZED;
    if (nk_tree_state_push(ctx, NK_TREE_NODE, "Tools", &tools_tree)) {
        static int pick_dir;
        uik_cols(ctx, 2);
        tip(ctx, "Where the path from this node goes: to a node you click next, or straight into the\n"
                 "solid along the surface normal or an axis, up to the face where it comes out");
        pick_dir = nk_combo(ctx, path_dirs, 5, pick_dir, (int)row, nk_vec2(130 * s, 5 * row + 20 * s));
        tip(ctx, pick_dir ? "The field on the line and the stress linearized on it (ASME), through the wall"
                          : G.path_arm ? "Now click the end node (Esc cancels)"
                          : "The field along the line from this node to the next one you click, and the\n"
                            "stress linearized on it (ASME): for that, pick the ends facing each other across the wall");
        if (nk_button_label(ctx, pick_dir ? "Path" : G.path_arm ? "Path: to?" : "Path from")) {
            if (pick_dir) app_path_ray(p->node, pick_dir); else app_path_start(p->node);
        }
        int mk = ui_measure_row(ctx, s, row, "#probe measure");
        if (mk >= 0) app_measure_arm(mk, p->node);
        uik_cols(ctx, 3);
        nk_bool lb = G.label_probe_only && G.label_kinds;
        tip(ctx, "The ids of this element and its nodes in the view (Fields > Labels: the kind, size and colours)");
        if (nk_checkbox_label(ctx, "Labels", &lb)) {
            G.label_probe_only = lb;
            if (lb) G.label_sel_only = false;
            if (lb && !G.label_kinds) G.label_kinds = 1 << CV_LABEL_NODE;
            if (!lb) G.label_kinds = 0;
            app_label_changed();
        }
        tip(ctx, "The field at this node (element in per-element mode) against time, over every step");
        if (nk_button_label(ctx, "History")) app_hist_open(p->node, p->elem);
        tip(ctx, "All of it below to the clipboard, a line each");
        if (nk_button_label(ctx, "Copy all")) uii_details_copy();
        nk_tree_state_pop(ctx);
    }

    uii_hsep(ctx, s);
    uii_details_body(ctx, s, row);
}

/* a selection: its size, its extremes (a click goes there), what is done with it */
static void selection_rows(struct nk_context* ctx, float s, float row) {
    char t[200], a[32];
    uik_wide_row(ctx, 60);
    if (G.self_n || G.sele_n) snprintf(t, sizeof t, "Selection: %u el, %u nodes, %u faces, %u edges", G.sel_n, G.seln_n, G.self_n, G.sele_n);
    else snprintf(t, sizeof t, "Selection: %u elements, %u nodes", G.sel_n, G.seln_n);
    nk_label_colored(ctx, t, NK_TEXT_LEFT, P.accent);
    tip(ctx, "Nothing selected (Esc in the view does the same)");
    if (nk_button_label(ctx, "clear")) { app_sel_clear(); G.sel_note[0] = 0; return; }
    if (G.boxq.on && G.boxq.gen == G.field_gen) {
        const uint32_t* id = G.boxq.elem ? G.frd.elem_id : G.frd.node_id;
        const char* w = G.boxq.elem ? "element" : "node";
        for (int k = 0; k < 2; k++) {
            uint32_t at = k ? G.boxq.min_at : G.boxq.max_at;
            uik_wide_row(ctx, 60);
            fmt_num(a, sizeof a, k ? G.boxq.vmin : G.boxq.vmax);
            snprintf(t, sizeof t, "%s %s at %s %u", k ? "min" : "max", a, w, id[at]);
            nk_label(ctx, t, NK_TEXT_LEFT);
            tip(ctx, k ? "Probe the selection's min, the view centred on it" : "Probe the selection's max, the view centred on it");
            if (nk_button_label(ctx, "go to")) {
                char q[sizeof G.boxq];                /* probing elsewhere forgets the box; the selection keeps it */
                memcpy(q, &G.boxq, sizeof q);
                app_view_push();
                app_find(id[at], G.boxq.elem);
                memcpy(&G.boxq, q, sizeof q);
            }
        }
    }
    uik_cols(ctx, 4);
    tip(ctx, "The field integrated over the selected elements at every step (volume integral and average),\n"
             "or summed over the selected nodes (reaction forces)");
    if (nk_button_label(ctx, "integrate")) app_integ_open(G.sel_n ? CV_IK_VOLUME : CV_IK_NODES, "selection");
    tip(ctx, "Hide the selected elements (right click > Show all brings them back)");
    if (nk_button_label(ctx, "hide") && G.sel_n) app_hide_elems(G.sel, G.sel_n);
    tip(ctx, "Show only the selected elements");
    if (nk_button_label(ctx, "isolate") && G.sel_n) app_isolate_elems(G.sel, G.sel_n);
    nk_bool lo = G.label_sel_only && G.label_kinds;
    tip(ctx, "Labels on the selection only (Fields > Labels: what they show; node ids when none is chosen)");
    if (nk_checkbox_label(ctx, "ids", &lo)) {
        G.label_sel_only = lo;
        if (lo) G.label_probe_only = false;
        if (lo && !G.label_kinds) G.label_kinds = 1 << CV_LABEL_NODE;
        app_label_changed();
    }
    uik_cols(ctx, 1);
    tip(ctx, "The Selection tab (S): what a box or a click takes, add / remove / intersect, invert, by name or id");
    if (nk_button_label(ctx, "more: the Selection tab")) G.insp_tab = CV_TAB_SELECT;
    uii_hsep(ctx, s);
}

/* ---- the Inspector ------------------------------------------------------------- */

/* S, the toolbar's Select, the menu, the View buttons set G.show_select (show_measure):
   the pane shows on that tab, and back to Inspect when it is set false. Then they
   follow the tab shown: a selection tool works while its tab is up. */
void uii_tabs_sync(void) {
    static bool sel_was, meas_was;
    if (G.show_select && !sel_was) { G.insp_on = true; G.insp_tab = CV_TAB_SELECT; G.sel_note[0] = 0; }
    else if (!G.show_select && sel_was && G.insp_tab == CV_TAB_SELECT) G.insp_tab = CV_TAB_INSPECT;
    if (G.show_measure && !meas_was) { G.insp_on = true; G.insp_tab = CV_TAB_MEASURE; }
    else if (!G.show_measure && meas_was && G.insp_tab == CV_TAB_MEASURE) G.insp_tab = CV_TAB_INSPECT;
    bool on = G.loaded && G.insp_on;
    G.show_select = on && G.insp_tab == CV_TAB_SELECT;
    G.show_measure = on && G.insp_tab == CV_TAB_MEASURE;
    if (sel_was && !G.show_select) G.sel_tool = CV_ST_NONE;
    if (meas_was && !G.show_measure) app_measure_cancel();
    sel_was = G.show_select; meas_was = G.show_measure;
}

static const char* tab_name[CV_TAB_N] = { "Inspect", "Selection", "Measure" };
static const char* tab_tip[CV_TAB_N] = {
    "Inspect: what a click in the view picked, or the model when nothing is",
    "Selection (S): box, click, by set or id, add / remove / intersect, invert",
    "Measure: distances, angles and circles between nodes",
};

static void tab_bar(struct nk_context* ctx, float row) { uii_tab_strip(ctx, row, tab_name, tab_tip, CV_TAB_N, &G.insp_tab, NULL); }

void uii_panel_inspector(struct nk_context* ctx, float s, float row) {
    tab_bar(ctx, row);
    uii_hsep(ctx, s);
    switch (G.insp_tab) {
    case CV_TAB_INSPECT:
        kind_row(ctx, s, row);
        if (app_sel_any()) selection_rows(ctx, s, row);
        if (G.probe_on) probe_rows(ctx, s, row); else model_summary(ctx, s, row);
        break;
    case CV_TAB_SELECT:  uii_select_body(ctx, s, row); break;
    case CV_TAB_MEASURE: uii_measure_body(ctx, s, row); break;
    }
}
