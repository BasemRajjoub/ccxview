/* ui_test.c -- the interface driven by a script (--ui-test DIR), the way a user
   would: mouse moves, presses and wheel turns sent as sokol events through the
   app's own event handler, one step per frame, then what happened is checked.
   The script finds a widget by its tooltip (tip() reports where each one is),
   a window by its name. After every frame it also checks what must hold at any
   time: a press on a window makes that window the active one, able to take input.
   A failed case saves the window as DIR/ui-test-N.png. scripts/ui-test.sh runs it. */
#include "app.h"
#include "cfg.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include <math.h>
#include <stdarg.h>
#include "ui_int.h"
#include "app_mesh.h"
#include "app_fail.h"
#include "app_int.h"
#include "calclib.h"
#include "stl.h"
#include "tbtext.h"
#include "app_cmds.h"
#include "cpal.h"
#include "report.h"

enum { OP_END, OP_CASE, OP_AT_TIP, OP_AT_WIN, OP_AT_POPUP, OP_AT_CLOSE, OP_AT_TITLE, OP_AT_VIEW, OP_AT_MODEL, OP_CLICK, OP_PRESS, OP_RELEASE,
       OP_WHEEL, OP_TYPE, OP_WAIT, OP_DO, OP_EXPECT };

typedef struct {
    int op;
    const char* a; const char* b;       /* window / case name, tooltip / what is expected */
    float x, y;                         /* fractions of the window, popup or view; wheel turns */
    int n;                              /* frames, mouse button */
    void (*fn)(struct nk_context*);
    bool (*ok)(struct nk_context*);
} step;

/* ---- where the widgets are: tip() reports each one it is called for ------------- */
typedef struct { char win[32], text[96]; struct nk_rect r; bool pop; } mark;   /* pop: in win's open list */
static mark marks[768];
static int n_marks;

static struct {
    bool on, done;
    const char* dir;
    void (*send)(const sapp_event*);
    int pc, wait, phase;                /* step, frames left to wait, phase of a click */
    bool resetting;                     /* a case's start is closing a list left open */
    float mx, my;
    bool down[3];
    uint32_t mods;                      /* SAPP_MODIFIER_* held with the mouse */
    const char* name;                   /* the running case */
    int cases, failed, shots;
    bool case_failed, shot;
    char shot_path[1200];
    bool pressed; float px, py;         /* a press sent last frame: the window under it must be active now */
    struct nk_window* pwin;             /* ... the window it hit */
    unsigned windows;                   /* how many windows there were before it */
    uint64_t frame;
} T;

void uii_test_mark(struct nk_context* ctx, const char* text) {
    if (!T.on || n_marks >= (int)(sizeof marks / sizeof marks[0]) || !ctx->current) return;
    mark* m = &marks[n_marks++];
    const struct nk_window* w = ctx->current;
    m->pop = w->parent != NULL;                  /* a list's widget (a popup): its window's name */
    snprintf(m->win, sizeof m->win, "%s", m->pop ? w->parent->name_string : w->name_string);
    snprintf(m->text, sizeof m->text, "%s", text);
    m->r = nk_widget_bounds(ctx);
}

void uii_test_mark_at(struct nk_context* ctx, const char* text, struct nk_rect r) {
    if (!T.on || n_marks >= (int)(sizeof marks / sizeof marks[0]) || !ctx->current) return;
    mark* m = &marks[n_marks++];
    const struct nk_window* w = ctx->current;
    m->pop = w->parent != NULL;
    snprintf(m->win, sizeof m->win, "%s", m->pop ? w->parent->name_string : w->name_string);
    snprintf(m->text, sizeof m->text, "%s", text);
    m->r = r;
}

/* the row a tree header lays out next (it sets its own row): where it will be */
void uii_test_mark_row(struct nk_context* ctx, const char* text) {
    if (!T.on || n_marks >= (int)(sizeof marks / sizeof marks[0]) || !ctx->current) return;
    const struct nk_panel* l = ctx->current->layout;
    mark* m = &marks[n_marks++];
    m->pop = false;
    snprintf(m->win, sizeof m->win, "%s", ctx->current->name_string);
    snprintf(m->text, sizeof m->text, "%s", text);
    m->r = nk_rect(l->at_x - (float)*l->offset_x, l->at_y + l->row.height - (float)*l->offset_y, l->bounds.w,
                   ctx->style.font->height + 2 * ctx->style.tab.padding.y);
}

static const mark* find_mark(const char* win, const char* text) {
    size_t n = CV_MIN(strlen(text), sizeof marks[0].text - 1);
    for (int i = 0; i < n_marks; i++)
        if ((!win || !strcmp(marks[i].win, win)) && !strncmp(marks[i].text, text, n)) return &marks[i];
    return NULL;
}

/* ---- events ---------------------------------------------------------------------- */
static void send(sapp_event_type type, int button, float scroll) {
    sapp_event ev = { .type = type, .frame_count = T.frame, .mouse_button = (sapp_mousebutton)button,
                      .mouse_x = T.mx, .mouse_y = T.my, .scroll_y = scroll, .modifiers = T.mods,
                      .window_width = sapp_width(), .window_height = sapp_height(),
                      .framebuffer_width = sapp_width(), .framebuffer_height = sapp_height() };
    T.send(&ev);
}
static void move_to(float x, float y) { T.mx = roundf(x); T.my = roundf(y); send(SAPP_EVENTTYPE_MOUSE_MOVE, 0, 0); }
static struct nk_window* input_window_at(struct nk_context* ctx, float x, float y);
static struct nk_context* g_ctx;
static void press(int b) {
    if (T.down[b]) return;
    T.pwin = g_ctx ? input_window_at(g_ctx, T.mx, T.my) : NULL;
    T.down[b] = true; send(SAPP_EVENTTYPE_MOUSE_DOWN, b, 0); T.pressed = b == 0; T.px = T.mx; T.py = T.my;
}
static void release(int b) { if (T.down[b]) { T.down[b] = false; send(SAPP_EVENTTYPE_MOUSE_UP, b, 0); } }

/* the window list, bottom to top, with what a failure usually turns on */
static void dump_windows(struct nk_context* ctx) {
    fprintf(stderr, "      mouse %.0f,%.0f  windows:", T.mx, T.my);
    for (struct nk_window* w = ctx->begin; w; w = w->next)
        fprintf(stderr, " %s%s%s%s%s%s%s", w->name_string, w == ctx->active ? "[active]" : "", w == ctx->end ? "[top]" : "",
                w->flags & NK_WINDOW_HIDDEN ? "[hidden]" : "", w->flags & NK_WINDOW_ROM ? "[read only]" : "",
                w->flags & NK_WINDOW_BACKGROUND ? "[bg]" : "", w->popup.win && w->popup.active ? "[popup]" : "");
    fprintf(stderr, "\n");
}

static void fail(const char* fmt, ...) {
    char msg[400];
    va_list ap;
    va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    fprintf(stderr, "FAIL  %s: %s\n", T.name ? T.name : "(start)", msg);
    if (!T.case_failed) {
        T.case_failed = true; T.failed++;
        snprintf(T.shot_path, sizeof T.shot_path, "%s/ui-test-%d.png", T.dir, ++T.shots);
        T.shot = true;
        fprintf(stderr, "      screenshot: %s\n", T.shot_path);
        if (g_ctx) dump_windows(g_ctx);
    }
}

/* ---- what the script looks at ---------------------------------------------------- */
static struct nk_window* win_of(struct nk_context* ctx, const char* name) {
    struct nk_window* w = nk_window_find(ctx, name);
    return w && !(w->flags & (NK_WINDOW_HIDDEN | NK_WINDOW_CLOSED)) ? w : NULL;
}
static bool popup_open(struct nk_context* ctx, const char* name) {
    struct nk_window* w = win_of(ctx, name);
    return w && w->popup.win && w->popup.active && w->popup.type != NK_PANEL_TOOLTIP;
}
static bool any_popup(struct nk_context* ctx) {
    for (struct nk_window* w = ctx->begin; w; w = w->next)
        if (!(w->flags & NK_WINDOW_HIDDEN) && w->popup.win && w->popup.active && w->popup.type != NK_PANEL_TOOLTIP) return true;
    return false;
}
/* the topmost window taking input under a point, NULL over the 3D view or a popup */
static struct nk_window* input_window_at(struct nk_context* ctx, float x, float y) {
    for (struct nk_window* w = ctx->begin; w; w = w->next) {
        const struct nk_window* p = w->popup.win && w->popup.active ? w->popup.win : NULL;
        if (p && !(w->flags & NK_WINDOW_HIDDEN) && NK_INBOX(x, y, p->bounds.x, p->bounds.y, p->bounds.w, p->bounds.h)) return NULL;
    }
    for (struct nk_window* w = ctx->end; w; w = w->prev) {
        if (w->flags & (NK_WINDOW_HIDDEN | NK_WINDOW_CLOSED | NK_WINDOW_NO_INPUT)) continue;
        if (NK_INBOX(x, y, w->bounds.x, w->bounds.y, w->bounds.w, w->bounds.h)) return w;
    }
    return NULL;
}

/* Holds after every frame, whatever the script does: a press on a window leaves
   that window active and taking input. Not when the press opened a list in it (the
   window is read only under its own list), opened a new window (that one is active) or
   closed the window it hit (its close button over another one). */
static void check_always(struct nk_context* ctx) {
    if (T.pressed) {
        struct nk_window* w = input_window_at(ctx, T.px, T.py);
        bool list = w && w->popup.win && w->popup.active;
        bool opened = ctx->count > T.windows;
        bool closed = T.pwin && T.pwin != w && (T.pwin->flags & (NK_WINDOW_HIDDEN | NK_WINDOW_CLOSED));
        if (w && !list && !opened && !closed && !(w->flags & NK_WINDOW_BACKGROUND) && (ctx->active != w || (w->flags & NK_WINDOW_ROM)))
            fail("a press at %.0f,%.0f on '%s' left it %s (active: '%s')", T.px, T.py, w->name_string,
                 ctx->active != w ? "inactive" : "read only", ctx->active ? ctx->active->name_string : "none");
    }
    T.pressed = false;
    T.windows = ctx->count;
}

/* ---- the script's own state and checks ------------------------------------------- */
static struct { int cmap, bands, faces_mode, units, cyc_axis, tensor_style, traj_which, comp; bool deform, markers, edges; float dist, scroll; cv_camera cam; } was;

static void close_all(struct nk_context* ctx) { G.show_samples = false;
    struct nk_window* sc = nk_window_find(ctx, "Scene");     /* every case starts with the sidebar at its top */
    if (sc) sc->scrollbar.y = 0;
    G.show_units = G.show_msgs = G.show_calc_help = G.show_conv = G.legend_edit = G.find_open = G.browser_open = false;
    G.show_deck = false;
    G.label_probe_only = false; G.label_kinds = 0;
    G.hist_open = G.path_open = false;
    G.title_edit = false;
    G.show_measure = false; app_measure_cancel();
    G.show_contact = false;
    G.show_cpal = false;
    G.show_report = false;
    G.show_picture = false;
    ui_search_clear();
    G.show_select = false; G.sel_tool = CV_ST_NONE; G.sel_mode = CV_SEL_NEW;
    G.scene_on = G.insp_on = true; G.pick_kinds = CV_PK_DEFAULT;
    G.sel_open[CV_SELG_PICK] = G.sel_open[CV_SELG_NAMES] = G.sel_open[CV_SELG_USE] = true; G.sel_open[CV_SELG_NAMED] = false;
}
/* the panes: both shown at their usual widths */
static void panes_reset(struct nk_context* ctx) { G.scene_on = G.insp_on = true; G.scene_w = 310.f; G.insp_w = 340.f; G.insp_tab = CV_TAB_INSPECT; }
static bool insp_hidden(struct nk_context* ctx) { return !G.insp_on && !win_of(ctx, "Inspector"); }
static bool insp_shown(struct nk_context* ctx) { return G.insp_on && win_of(ctx, "Inspector"); }
static int rail_edge(void) { float w = uii_rail_w(U.scale); return w > 0 ? (int)(w + uii_float_gap(U.scale)) : 0; }
static bool scene_hidden(struct nk_context* ctx) { return !G.scene_on && !win_of(ctx, "Scene") && G.vp_x == rail_edge(); }
static bool scene_shown(struct nk_context* ctx) { return G.scene_on && win_of(ctx, "Scene") && G.vp_x > rail_edge(); }
static float pane_was;
static void at_insp_edge(struct nk_context* ctx) {
    struct nk_window* w = win_of(ctx, "Inspector");
    pane_was = G.insp_w;
    if (w) move_to(w->bounds.x - 2, w->bounds.y + w->bounds.h * 0.5f);
}
static void at_scene_edge(struct nk_context* ctx) {
    struct nk_window* w = win_of(ctx, "Scene");
    pane_was = G.scene_w;
    if (w) move_to(w->bounds.x + w->bounds.w + 2, w->bounds.y + w->bounds.h * 0.5f);
}
static void edge_left(struct nk_context* ctx) { move_to(T.mx - 40, T.my); }
static void edge_right(struct nk_context* ctx) { move_to(T.mx + 40, T.my); }
static bool turned(struct nk_context* ctx);
static bool insp_wider(struct nk_context* ctx) { return G.insp_w > pane_was + 50 && !turned(ctx); }
static bool scene_wider(struct nk_context* ctx) { return G.scene_w > pane_was + 50 && !turned(ctx); }
static void snapshot(struct nk_context* ctx) {
    was.cmap = G.cmap; was.bands = G.bands; was.faces_mode = G.faces_mode; was.units = G.units; was.cyc_axis = G.cyc_axis;
    was.tensor_style = G.tensor_style; was.traj_which = G.traj_which;
    was.deform = G.deform; was.markers = G.show_markers; was.edges = G.show_edges; was.comp = G.comp;
    was.cam = G.cam;
    struct nk_window* w = win_of(ctx, "Scene");
    was.scroll = w ? (float)w->scrollbar.y : 0;
}
static void open_units(struct nk_context* ctx) { G.show_units = true; }
static void open_messages(struct nk_context* ctx) { G.show_msgs = true; }
static void open_formula(struct nk_context* ctx) { G.show_calc_help = true; }
static void open_convergence(struct nk_context* ctx) { G.show_conv = true; }
static void open_legend_settings(struct nk_context* ctx) { G.legend_edit = true; }
static void open_find(struct nk_context* ctx) { G.find_open = true; }
static void open_browser(struct nk_context* ctx) { G.browser_open = true; }
static void open_mesh(struct nk_context* ctx) { G.show_mesh = true; }
/* mesh quality per step: the size of element 0 on step 1, then on step 2 */
static double mq_was;
static void mq_step1(struct nk_context* ctx) { G.mesh_deformed = true; app_set_step(0); app_pick_mesh(CV_MQ_SIZE); mq_was = mesh_value(0, CV_MQ_SIZE); }
static void mq_step2(struct nk_context* ctx) { app_set_step(1); }
static bool mq_moved(struct nk_context* ctx) { return mesh_deformed_now() && mesh_value(0, CV_MQ_SIZE) != mq_was; }
static void mq_undeformed(struct nk_context* ctx) { G.mesh_deformed = false; mesh_changed(); mq_was = mesh_value(0, CV_MQ_SIZE); app_set_step(0); }
static bool mq_same(struct nk_context* ctx) { return !mesh_deformed_now() && mesh_value(0, CV_MQ_SIZE) == mq_was; }
static void mq_reset(struct nk_context* ctx) { G.mesh_deformed = true; app_set_step(0); app_pick_field("DISP", CV_COMP_MAG, 0); }
static bool mesh_gone(struct nk_context* ctx) { return !G.show_mesh; }
static bool mesh_limit_set(struct nk_context* ctx) { return G.mq_lim[CV_MQ_ASPECT] != 0; }
static void mesh_limits_usual(struct nk_context* ctx) { memset(G.mq_lim, 0, sizeof G.mq_lim); G.show_mesh = false; }
static void sections_open(struct nk_context* ctx) {
    G.tree[CV_TREE_LAYERS] = G.tree[CV_TREE_VIEW] = G.tree[CV_TREE_CAMERA] = G.tree[CV_TREE_COLOURS] = 1;
    G.tree[CV_TREE_GROUPS] = 1;
    G.panel_tab = CV_PTAB_MODEL;
}
/* the tab whose sections G.tree has open: a case that opens sections by G.tree shows them */
static void tab_by_trees(void) {
    static const int res[] = { CV_TREE_FIELDS, CV_TREE_LABELS, CV_TREE_CONTACT };
    static const int view[] = { CV_TREE_VIEW, CV_TREE_CAMERA, CV_TREE_COLOURS, CV_TREE_MIRROR, CV_TREE_CLIP, CV_TREE_SYMBOLS, CV_TREE_CYCLIC };
    for (size_t i = 0; i < CV_COUNT(res); i++) if (G.tree[res[i]]) { G.panel_tab = CV_PTAB_RESULTS; return; }
    for (size_t i = 0; i < CV_COUNT(view); i++) if (G.tree[view[i]]) { G.panel_tab = CV_PTAB_VIEW; return; }
    G.panel_tab = G.tree[CV_TREE_RENDER] ? CV_PTAB_RENDER : G.tree[CV_TREE_EXPORT] ? CV_PTAB_EXPORT : CV_PTAB_MODEL;
}
/* the left panel's tab a case works in (each case starts on Model) */
static void tab_model(struct nk_context* ctx) { G.panel_tab = CV_PTAB_MODEL; }
static void tab_export(struct nk_context* ctx) { G.panel_tab = CV_PTAB_EXPORT; }

static bool toolbar_popup(struct nk_context* ctx) { return popup_open(ctx, "Toolbar"); }
static bool toolbar_no_popup(struct nk_context* ctx) { return !popup_open(ctx, "Toolbar"); }
static bool scene_popup(struct nk_context* ctx) { return popup_open(ctx, "Scene"); }
static bool units_popup(struct nk_context* ctx) { return popup_open(ctx, "Units"); }
static bool measure_popup(struct nk_context* ctx) { return popup_open(ctx, "Inspector"); }
static bool cmap_changed(struct nk_context* ctx) { return G.cmap != was.cmap; }
static bool bands_changed(struct nk_context* ctx) { return G.bands != was.bands; }
static bool faces_changed(struct nk_context* ctx) { return G.faces_mode != was.faces_mode; }
static void select_stress(struct nk_context* ctx) { app_select("STRESS", CV_COMP_MISES); G.tensor_style = 0; }
static bool tensor_picked(struct nk_context* ctx) { return G.tensor_style != was.tensor_style && G.show_tensor; }
static void tensor_small(struct nk_context* ctx) { G.tensor_scale = 0.2f; }
static bool tensor_resized(struct nk_context* ctx) { return G.tensor_scale > 0.5f; }
static bool traj_picked(struct nk_context* ctx) { return G.traj_which != was.traj_which && G.show_traj; }
static void traj_off(struct nk_context* ctx) { G.show_traj = false; G.traj_which = 0; app_traj_changed(); }
static void tensor_off(struct nk_context* ctx) { G.show_tensor = false; app_tensors_changed(); }
static void scale_big(struct nk_context* ctx) { G.deform_scale = 50.f; G.deform_auto = true; }
static bool scale_true(struct nk_context* ctx) { return G.deform_scale == 1.f && !G.deform_auto && G.deform; }
static void scale_one(struct nk_context* ctx) { G.deform_scale = 1.f; G.deform_auto = false; G.deform = true; }
static bool scale_tiny(struct nk_context* ctx) { return fabsf(G.deform_scale - 1e-5f) < 1e-10f && !G.deform_auto; }
static bool scale_smaller(struct nk_context* ctx) { return fabsf(G.deform_scale - 8e-6f) < 1e-10f; }
static bool box_armed(struct nk_context* ctx) { return G.box_arm; }
static void arm_box(struct nk_context* ctx) { G.box_arm = true; }
static bool nodes_selected(struct nk_context* ctx) { return app_pk(CV_PK_NODE) && G.seln_n > 0 && G.boxq.on; }
static void nodes_off(struct nk_context* ctx) { G.pick_kinds = 1 << CV_PK_ELEM; G.sel_visible = true; }
static void elems_only(struct nk_context* ctx) { G.pick_kinds = 1 << CV_PK_ELEM; }
/* the nodes a box took stay its nodes: the camera turned, elements unticked, the same count */
static uint32_t seln_was;
static void remember_nodes(struct nk_context* ctx) { seln_was = G.seln_n; }
static bool nodes_more(struct nk_context* ctx) { return !G.sel_visible && G.seln_n > seln_was; }
static bool min_marked(struct nk_context* ctx) { return G.sel_mark_min && G.boxq.on; }
static void remember_nodes_turn(struct nk_context* ctx) { seln_was = G.seln_n; G.cam.yaw += 0.7f; G.cam.pitch += 0.3f; }
static bool nodes_kept(struct nk_context* ctx) { return !app_pk(CV_PK_ELEM) && G.sel_n == 0 && G.seln_n == seln_was && seln_was > 0; }
/* the Selection window */
/* the Selection tab: S (show_select) shows the pane on it */
static void open_select(struct nk_context* ctx) { G.show_select = true; }
static void press_s(struct nk_context* ctx) { G.show_select = !G.show_select; }
static bool select_gone(struct nk_context* ctx) { return !G.show_select && G.insp_tab == CV_TAB_INSPECT && G.sel_tool == CV_ST_NONE; }
static bool select_shown(struct nk_context* ctx) { return G.show_select && G.insp_tab == CV_TAB_SELECT && win_of(ctx, "Inspector"); }
static bool inspect_tab(struct nk_context* ctx) { return !G.show_select && G.insp_tab == CV_TAB_INSPECT && win_of(ctx, "Inspector"); }
static uint32_t sel_was, seln_was2;
static void sel_remember(struct nk_context* ctx) { sel_was = G.sel_n; seln_was2 = G.seln_n; }
static void sel_none(struct nk_context* ctx) { app_sel_clear(); G.pick_kinds = 1 << CV_PK_ELEM; G.sel_visible = true; G.probe_on = false; }
static void ids_1_20(struct nk_context* ctx) { uii_select_ids("1-20, 9999, x9", false); }
static void ids_10_30(struct nk_context* ctx) { uii_select_ids("10-30", false); }
static bool sel_20(struct nk_context* ctx) { return G.sel_n == 20 && !G.seln_n && G.boxq.on && G.sel_note[0]; }   /* 9999 is not there, x9 is no id */
static bool sel_20k(struct nk_context* ctx) { return G.sel_n == 20 && !G.seln_n; }
static bool sel_30(struct nk_context* ctx) { return G.sel_n == 30; }      /* 1-20 and 10-30 */
static bool sel_9(struct nk_context* ctx) { return G.sel_n == 9; }        /* 1-30 without 10-30 */
static bool sel_11(struct nk_context* ctx) { return G.sel_n == 11; }      /* 10-20: both */
static bool sel_inverted(struct nk_context* ctx) { return G.sel_n == G.frd.n_elems - sel_was && G.sel_n > 0; }
static bool sel_to_nodes(struct nk_context* ctx) { return !G.sel_n && G.seln_n > sel_was && app_pk(CV_PK_NODE) && !app_pk(CV_PK_ELEM); }
static bool sel_back(struct nk_context* ctx) { return G.sel_n == sel_was && !G.seln_n && app_pk(CV_PK_ELEM); }
static bool sel_touching(struct nk_context* ctx) { return G.sel_n > sel_was; }
static bool sel_empty(struct nk_context* ctx) { return !G.sel_n && !G.seln_n && !G.boxq.on; }
static bool sel_all(struct nk_context* ctx) { return G.sel_n == G.frd.n_elems && !G.seln_n; }
static void app_nsel_clear_ctx(struct nk_context* ctx) { app_nsel_clear(); }
static bool sel_any(struct nk_context* ctx) { return (G.sel_n || G.seln_n) && !G.sel_note[0]; }
static bool sel_one(struct nk_context* ctx) { return G.sel_n == 1 && G.sel_tool == CV_ST_CLICK; }
/* Ctrl held, elements picked, no tool armed */
static void ctrl_on(struct nk_context* ctx) { sel_none(ctx); G.sel_tool = CV_ST_NONE; G.pick_kinds = 1 << CV_PK_ELEM; T.mods = SAPP_MODIFIER_CTRL; }
static void ctrl_off(struct nk_context* ctx) { T.mods = 0; G.pick_kinds = CV_PK_DEFAULT; app_sel_clear(); }
/* Ctrl held, faces picked: a face in, the probe on it, out again */
static void ctrl_face_on(struct nk_context* ctx) { ctrl_on(ctx); G.pick_kinds = 1 << CV_PK_FACE; }
static bool face_in(struct nk_context* ctx) { return G.self_n == 1 && !G.sel_n && !G.seln_n && G.probe_on && app_pick_head() == CV_PK_FACE; }
static bool face_out(struct nk_context* ctx) { return !G.self_n && !G.sel_n && !G.seln_n; }
/* Ctrl+Shift held, nodes alone ticked: the box takes nodes, no elements */
static void box_nodes_on(struct nk_context* ctx) { sel_none(ctx); G.pick_kinds = 1 << CV_PK_NODE; T.mods = SAPP_MODIFIER_CTRL | SAPP_MODIFIER_SHIFT; }
static bool box_nodes_only(struct nk_context* ctx) { return G.seln_n > 0 && !G.sel_n && !G.self_n && !G.sele_n; }
static bool turned(struct nk_context* ctx);
static bool ctrl_added(struct nk_context* ctx) { return G.sel_n == 1 && !G.seln_n && !turned(ctx); }
static bool ctrl_removed(struct nk_context* ctx) { return !G.sel_n && !G.seln_n && !turned(ctx); }
static bool click_armed(struct nk_context* ctx) { return G.sel_tool == CV_ST_CLICK; }
static bool sel_mode_add(struct nk_context* ctx) { return G.sel_mode == CV_SEL_ADD; }
static bool sel_mode_remove(struct nk_context* ctx) { return G.sel_mode == CV_SEL_REMOVE; }
static bool sel_mode_and(struct nk_context* ctx) { return G.sel_mode == CV_SEL_AND; }
static bool select_popup(struct nk_context* ctx) { return popup_open(ctx, "Inspector"); }
/* a box in add mode keeps what was there: more than the first box alone */
static bool box_added(struct nk_context* ctx) { return G.sel_n > sel_was && sel_was > 0; }
static bool lasso_armed(struct nk_context* ctx) { return G.sel_tool == CV_ST_LASSO; }
static bool tool_down(struct nk_context* ctx) { return G.sel_tool == CV_ST_NONE && G.show_select; }
static bool lasso_took(struct nk_context* ctx) { return G.sel_n > 0 && G.sel_n < G.frd.n_elems && G.boxq.on; }
static bool faces_took(struct nk_context* ctx) { return G.sel_tool == CV_ST_FACE && G.sel_n > 0 && G.sel_note[0]; }
static bool chain_took(struct nk_context* ctx) { return G.sel_tool == CV_ST_CHAIN && G.seln_n > 1 && !G.sel_n; }
static bool chain_armed(struct nk_context* ctx) { return G.sel_tool == CV_ST_CHAIN; }
static bool part_took(struct nk_context* ctx) { return G.sel_tool == CV_ST_PART && G.sel_n == G.frd.n_elems; }   /* one part */
static bool sel_grew(struct nk_context* ctx) { return G.sel_n > sel_was; }
static bool sel_shrank(struct nk_context* ctx) { return G.sel_n < sel_was && G.sel_n > 0; }
static bool sel_boundary(struct nk_context* ctx) { return G.sel_n > 0 && G.seln_n > 0; }
static void ids_some(struct nk_context* ctx) { uii_select_ids("100-110", false); }
static void name_holea(struct nk_context* ctx) { uii_select_name("HOLEA"); }
static void name_hb(struct nk_context* ctx) { uii_select_name("HB"); }
static bool kept_one(struct nk_context* ctx) { return app_nsel_count() == 1 && !strcmp(app_nsel_at(0)->name, "HOLEA") && app_nsel_at(0)->ne == 20; }
static bool renamed(struct nk_context* ctx) { return app_nsel_count() == 1 && !strcmp(app_nsel_at(0)->name, "HB"); }
static bool none_kept(struct nk_context* ctx) { return app_nsel_count() == 0; }
static bool cropped(struct nk_context* ctx) { return G.crop_on && G.sel_n > 0; }
static bool sel_clipped(struct nk_context* ctx) { return G.clip_on; }
static bool labels_sel(struct nk_context* ctx) { return G.label_sel_only && G.label_kinds; }
static bool inp_saved(struct nk_context* ctx) {
    char path[1200];
    app_sel_inp_path("HOLEA", path, sizeof path);
    FILE* f = cv_fopen(path, "r");
    if (!f) return false;
    char line[200]; int sets = 0;
    while (fgets(line, sizeof line, f)) sets += !strncmp(line, "*ELSET, ELSET=HOLEA", 19);
    fclose(f);
    return sets == 1;
}
static bool isolated(struct nk_context* ctx) { uint32_t n = 0; for (uint32_t e = 0; G.hide && e < G.frd.n_elems; e++) n += !G.hide[e]; return G.hide && n == 20; }
static void use_end(struct nk_context* ctx) {
    G.crop_on = G.clip_on = G.label_sel_only = false; G.label_kinds = 0; app_label_changed();
    app_sel_clear(); app_show_all(); app_nsel_clear();
}
static void filters_on(struct nk_context* ctx) { G.sel_filters = true; G.sel_open[CV_SELG_USE] = false; }   /* room for them */
static void filters_off(struct nk_context* ctx) { G.sel_filters = false; G.sel_open[CV_SELG_USE] = true; app_sel_clear(); }
static void named_open(struct nk_context* ctx) { G.sel_open[CV_SELG_NAMED] = true; }
static bool pick_folded(struct nk_context* ctx) { return !G.sel_open[CV_SELG_PICK] && G.sel_open[CV_SELG_USE]; }
static bool pick_open(struct nk_context* ctx) { return G.sel_open[CV_SELG_PICK]; }
static bool named_unfolded(struct nk_context* ctx) { return G.sel_open[CV_SELG_NAMED]; }
static bool sel_some(struct nk_context* ctx) { return G.sel_n > sel_was && G.sel_n < G.frd.n_elems; }
/* the Inspect tab: the probe's rows (its element's nodes as buttons), or the model's summary */
static bool inspect_filled(struct nk_context* ctx) { return G.probe_on && G.insp_tab == CV_TAB_INSPECT && find_mark("Inspector", "#grp node") && !find_mark("Inspector", "#elem node 1"); }
static bool enodes_open(struct nk_context* ctx) { return G.probe_on && find_mark("Inspector", "#elem node 1"); }
static bool enodes_closed(struct nk_context* ctx) { return G.probe_on && find_mark("Inspector", "#grp element nodes") && !find_mark("Inspector", "#elem node 1"); }
static bool inspect_summary(struct nk_context* ctx) { return !G.probe_on && find_mark("Inspector", "#model summary"); }
static uint32_t elem_was;
static void remember_elem(struct nk_context* ctx) { elem_was = G.probe.elem; }
static bool node_moved(struct nk_context* ctx) {
    return G.probe_on && G.probe.elem == elem_was && G.probe.node == G.frd.conn[G.frd.eoff[elem_was] + 1];
}
static void ids_on(struct nk_context* ctx) { G.label_kinds = 1 << CV_LABEL_NODE; G.label_probe_only = true; app_label_changed(); }
static void ids_off(struct nk_context* ctx) { G.label_kinds = 0; G.label_probe_only = false; app_label_changed(); }
/* only Fields open, the panel scrolled to its end: the Labels tree is Fields' last item */
static void labels_tree_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_LABELS;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 100000;   /* Nuklear clamps it to the content */
}
static bool labels_node(struct nk_context* ctx) { return app_label_on(CV_LABEL_NODE) && !G.label_probe_only; }
static void labels_small(struct nk_context* ctx) { G.label_px = 8.f; }
static bool labels_bigger(struct nk_context* ctx) { return G.label_px > 8.f; }
static bool labels_behind(struct nk_context* ctx) { return !G.label_front; }
static bool labels_shown(struct nk_context* ctx);
static bool labels_gauss(struct nk_context* ctx) { return app_label_on(CV_LABEL_GPVALUE) && app_label_on(CV_LABEL_NODE) && G.show_gp && labels_shown(ctx); }
static void gauss_off(struct nk_context* ctx) { G.show_gp = false; app_gauss_changed(); }
static void labels_front(struct nk_context* ctx) { G.label_front = true; }
static bool labels_shown(struct nk_context* ctx) { return strstr(G.label_note, "shown ") && !strstr(G.label_note, "shown 0 of"); }
static bool labels_none(struct nk_context* ctx) { return strstr(G.label_note, "shown 0 of 0") != NULL; }
static void probe_close(struct nk_context* ctx) { G.probe_on = false; }
/* the .dat's integration points: an element printed probed, its table in Inspect, "show on model" */
static void probe_dat_elem(struct nk_context* ctx) {
    cv_datip t;
    G.insp_tab = CV_TAB_INSPECT;
    for (uint32_t e = 0; e < G.frd.n_elems; e++) if (gp_table(e, &t)) { app_probe_at(e, true); return; }
}
static bool ip_group_shown(struct nk_context* ctx) { return G.probe_on && find_mark("Inspector", "#grp ip"); }
static void insp_scroll(struct nk_context* ctx, nk_uint y) { struct nk_window* w = win_of(ctx, "Inspector"); if (w) w->scrollbar.y = y; }
static void insp_end(struct nk_context* ctx) { insp_scroll(ctx, 100000); }   /* Nuklear clamps it to the content */
static bool ip_on_model(struct nk_context* ctx) { return G.field_src == 1 && G.show_gp && G.has_field; }
static void ip_back(struct nk_context* ctx) { G.field_src = 0; select_stress(ctx); gauss_off(ctx); G.probe_on = false; insp_scroll(ctx, 0); }
/* the .dat field's options in Fields: "from integration points" and the averaging threshold */
static void nrec_open(struct nk_context* ctx) {
    const char* nm[1];
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS;
    tab_by_trees();
    G.nodal_recovery = false; G.avg_pct = 75.f;
    if (!gp_fields(nm, 1)) return;
    char t[96];
    snprintf(t, sizeof t, "%s (.dat)", nm[0]);
    *uii_fnode_state("STRESS", true) = 0; *uii_fnode_state("DISP", true) = 0; *uii_fnode_state(t, true) = 1;
    snprintf(t, sizeof t, "%s.dat/options", nm[0]);
    *uii_fnode_state(t, false) = 1;
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 100000;   /* clamped to the end: the .dat fields are the last */
}
static bool nrec_shown(struct nk_context* ctx) { return G.nodal_recovery && app_nrec_active() && strstr(G.legend_lines[1], "Avg: 75%"); }
static bool nrec_half(struct nk_context* ctx) { return app_nrec_active() && fabsf(G.avg_pct - 50.f) < 2.f && strstr(G.legend_lines[1], "Avg: 50%"); }
static void nrec_off(struct nk_context* ctx) {
    G.nodal_recovery = false; G.avg_pct = 75.f; G.field_src = 0; select_stress(ctx); sections_open(ctx);
    const char* nm[1];
    if (gp_fields(nm, 1)) {                        /* its tree folded again */
        char t[96];
        snprintf(t, sizeof t, "%s (.dat)", nm[0]);
        *uii_fnode_state(t, true) = 0;
        snprintf(t, sizeof t, "%s.dat/options", nm[0]);
        *uii_fnode_state(t, false) = 0;
    }
    *uii_fnode_state("STRESS", true) = 1;
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static void labels_off(struct nk_context* ctx) { G.label_kinds = 0; G.label_px = 13.f; app_label_changed(); sections_open(ctx); }
/* labels moved by hand: node ids in front, a label found by its box near the view's middle */
static bool turned(struct nk_context* ctx);
static void labels_movable(struct nk_context* ctx) {
    close_all(ctx);
    G.label_kinds = 1 << CV_LABEL_NODE; G.label_front = true; G.label_spacing = 40.f;
    app_label_moved_clear(); app_label_changed();
}
static bool label_centre(struct nk_context* ctx, bool moved_only, float* x, float* y) {
    float r[4], best = 1e30f, cx = G.vp_x + 0.5f * G.vp_w, cy = G.vp_y + 0.5f * G.vp_h;
    bool any = false;
    for (int k = 0; app_label_box(k, r); k++) {
        float mx = r[0] + 0.5f * r[2], my = r[1] + 0.5f * r[3], d = (mx - cx) * (mx - cx) + (my - cy) * (my - cy);
        cv_label_off key;
        if (d >= best || input_window_at(ctx, mx, my) || r[0] < G.vp_x || r[1] < G.vp_y || r[0] + r[2] > G.vp_x + G.vp_w || r[1] + r[3] > G.vp_y + G.vp_h) continue;
        if (!app_label_at(mx, my, &key) || (moved_only && key.dx == 0 && key.dy == 0)) continue;
        best = d; *x = mx; *y = my; any = true;
    }
    return any;
}
static void at_label(struct nk_context* ctx) { float x, y; if (label_centre(ctx, false, &x, &y)) move_to(x, y); }
static void at_moved_label(struct nk_context* ctx) { float x, y; if (label_centre(ctx, true, &x, &y)) move_to(x, y); }
static void nudge(struct nk_context* ctx) { move_to(T.mx + 30, T.my - 20); }
static bool on_label(struct nk_context* ctx) { cv_label_off k; return app_label_at(T.mx, T.my, &k); }
static bool label_moved_cam_kept(struct nk_context* ctx) {
    cv_label_off o;
    float s = ui_scale();
    return app_label_moved_count() == 1 && app_label_moved_get(0, &o) && fabsf(o.dx * s - 60) < 2 && fabsf(o.dy * s + 40) < 2 && !turned(ctx) && !app_label_dragging();
}
static bool label_reset(struct nk_context* ctx) { return app_label_moved_count() == 0 && !G.menu_on; }
static void label_move_one(struct nk_context* ctx) { app_label_move("node", "1", 25, 25); }
static bool labels_moved_one(struct nk_context* ctx) { return app_label_moved_count() == 1; }
static void labels_back(struct nk_context* ctx) { G.label_spacing = 10.f; labels_off(ctx); }

static bool box_crossing(struct nk_context* ctx) { return G.sel_n > 0 && G.sel_crossing && G.probe_on; }
static bool box_window(struct nk_context* ctx) { return G.sel_n > 0 && !G.sel_crossing; }
static void open_about(struct nk_context* ctx) { G.show_about = true; }
static void open_deck(struct nk_context* ctx) { G.show_deck = true; }
/* the Contact subgroup of Fields with the contact sample's .cel read into the model on
   screen (its nodes need not be this model's): Fields, Contact and its "more" open alone,
   the sidebar at its top */
static void open_contact(struct nk_context* ctx) {
    if (!app_contact_cel()) app_contact_open("samples/contact/contact.cel");
    G.cel_pick = -1; G.model_alpha = 1.f; app_see_refresh();
    G.cel_show = true; G.cel_draw = CV_CDRAW_LAYER; G.cel_by = CV_CBY_GAP; app_contact_refresh();
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS || k == CV_TREE_CONTACT;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static bool contact_listed(struct nk_context* ctx) { return app_contact_cel() && app_contact_cel()->nsets == 11 && uii_contact_present(); }
static bool contact_picked(struct nk_context* ctx) { return G.cel_pick >= 0 && app_contact_cel_set() == G.cel_pick && !popup_open(ctx, "Scene"); }
static bool see_through(struct nk_context* ctx) { return G.model_alpha < 0.9f && cv_render_see_on(); }
static void contact_end(struct nk_context* ctx) {
    G.cel_pick = -1; G.model_alpha = 1.f; G.cel_show = true;
    G.cel_draw = CV_CDRAW_LAYER; G.cel_by = CV_CBY_GAP; G.cel_true = false; G.cel_closed = G.cel_open = true;
    G.cel_alpha = 1.f; G.cel_edges = true;
    app_contact_clear(); app_see_refresh(); sections_open(ctx);
    G.tree[CV_TREE_FIELDS] = 1; G.show_contact = false;
}
static void layers_alpha(struct nk_context* ctx) { G.model_alpha = 1.f; app_see_refresh(); }
/* the subgroup's choices */
static bool cdraw_links(struct nk_context* ctx) { return G.cel_draw == CV_CDRAW_LINKS; }   /* the .cel's nodes are not the showcase's: nothing drawn */
static bool cdraw_ccx(struct nk_context* ctx) { return G.cel_draw == CV_CDRAW_CCX; }
static bool cdraw_layer(struct nk_context* ctx) { return G.cel_draw == CV_CDRAW_LAYER; }
static bool ctrue_on(struct nk_context* ctx) { return G.cel_true; }
static bool cshow_off(struct nk_context* ctx) { return !G.cel_show && app_cdisp_info()->draw < 0; }
static bool cshow_on(struct nk_context* ctx) { return G.cel_show; }
static bool cby_changed(struct nk_context* ctx) { return G.cel_by != CV_CBY_GAP && !popup_open(ctx, "Scene"); }
static bool closed_off(struct nk_context* ctx) { return !G.cel_closed && G.cel_open; }
static bool clayer_alpha(struct nk_context* ctx) { return G.cel_alpha < 0.95f; }
static bool clayer_no_edges(struct nk_context* ctx) { return !G.cel_edges; }
static bool settings_shown(struct nk_context* ctx) { return G.show_contact && win_of(ctx, "Contact settings"); }
static bool contact_gone(struct nk_context* ctx) { return !G.show_contact; }
static void open_contact_settings(struct nk_context* ctx) {
    if (!app_contact_cel()) app_contact_open("samples/contact/contact.cel");
    G.show_contact = true;
}
static bool contact_folded(struct nk_context* ctx) { return !G.tree[CV_TREE_CONTACT] && G.cel_show; }
static bool contact_unfolded(struct nk_context* ctx) { return G.tree[CV_TREE_CONTACT] != 0; }
/* a model with a contact pair (a copy of samples/contact under build/: its .ccxview stays
   there): the pair's tick draws it or not, the CONTACT field and the colouring agree */
static void copy_file(const char* from, const char* to) {
    FILE* a = cv_fopen(from, "rb"); FILE* b = a ? cv_fopen(to, "wb") : NULL;
    char buf[65536]; size_t n;
    while (a && b && (n = fread(buf, 1, sizeof buf, a)) > 0) fwrite(buf, 1, n, b);
    if (a) fclose(a);
    if (b) fclose(b);
}
static void open_pair_model(struct nk_context* ctx) {
    copy_file("samples/contact/contact.frd", "build/ui-test/model/contact.frd");
    copy_file("samples/contact/contact.inp", "build/ui-test/model/contact.inp");
    cv_remove("build/ui-test/model/contact.ccxview");
    app_open("build/ui-test/model/contact.frd");
}
static bool pair_model_open(struct nk_context* ctx) {
    const cv_inp* d = deck_get();
    return G.loaded && !app_busy() && d && d->nlinks > 0 && strstr(G.path, "model/contact.frd") && uii_contact_present();
}
static void pair_fields_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS || k == CV_TREE_CONTACT;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
    G.cel_show = true; G.cel_by = CV_CBY_GAP; app_contact_refresh();
}
static bool pair_off(struct nk_context* ctx) {
    const cv_inp* d = deck_get();
    for (int i = 0; d && i < d->nlinks; i++) if (d->links[i].kind == CV_LINK_CONTACT && deck_link_flags()[i]) return false;
    return app_cdisp_info()->nodes == 0;
}
static bool pair_on(struct nk_context* ctx) { return app_cdisp_info()->nodes > 0; }
static void pick_cpress(struct nk_context* ctx) {
    int fi = -1;
    for (int f = 0; f < G.frd.steps[G.step].nfields; f++) if (!strcmp(G.frd.steps[G.step].fields[f].name, "CONTACT")) fi = f;
    for (int c = 0; fi >= 0 && c < G.frd.steps[G.step].fields[fi].ncomp; c++)
        if (!strcmp(G.frd.steps[G.step].fields[fi].comp[c], "CPRESS")) app_select_src("CONTACT", c, 0);
}
static bool by_cpress(struct nk_context* ctx) { return G.cel_by == CV_CBY_CPRESS; }
static bool field_follows(struct nk_context* ctx) {
    int fi = -1;
    for (int f = 0; f < G.frd.steps[G.step].nfields; f++) if (!strcmp(G.frd.steps[G.step].fields[f].name, "CONTACT")) fi = f;
    return fi >= 0 && !strcmp(G.field_name, "CONTACT") && G.comp == app_cdisp_by_comp(G.cel_by) && G.cel_by != CV_CBY_CPRESS;
}
/* STRESS's options subgroup open (the tensor's controls), the sidebar at Fields */
static void stress_options_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS;
    tab_by_trees();
    *uii_fnode_state("STRESS", true) = 1; *uii_fnode_state("STRESS/options", false) = 1;
    *uii_fnode_state("DISP", true) = 0;
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static void stress_options_close(struct nk_context* ctx) { *uii_fnode_state("STRESS/options", false) = 0; sections_open(ctx); }
static bool options_open(struct nk_context* ctx) { return *uii_fnode_state("STRESS/options", false) == 1; }
static bool options_closed(struct nk_context* ctx) { return *uii_fnode_state("STRESS/options", false) == 0; }
/* the vector arrows from DISP's options while STRESS is shown: DISP shown with them */
static void disp_options_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS;
    tab_by_trees();
    *uii_fnode_state("STRESS", true) = 0; *uii_fnode_state("DISP", true) = 1; *uii_fnode_state("DISP/options", false) = 1;
    G.show_vec = false; app_select("STRESS", CV_COMP_MISES);
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static bool disp_arrows(struct nk_context* ctx) { return G.show_vec && !strcmp(G.field_name, "DISP"); }
static void disp_options_close(struct nk_context* ctx) {
    G.show_vec = false; app_vectors_changed(); *uii_fnode_state("DISP/options", false) = 0; *uii_fnode_state("DISP", true) = 0;
    app_select("STRESS", CV_COMP_MISES); sections_open(ctx);
}
static bool deck_gone(struct nk_context* ctx) { return !G.show_deck; }
static bool deck_shown(struct nk_context* ctx) { return G.show_deck && win_of(ctx, "Deck"); }
static void groups_first(struct nk_context* ctx) { G.tree[CV_TREE_LAYERS] = 0; G.tree[CV_TREE_GROUPS] = 1; }
static void layers_first(struct nk_context* ctx) { G.tree[CV_TREE_LAYERS] = 1; G.tree[CV_TREE_GROUPS] = 0; }
static bool about_gone(struct nk_context* ctx) { return !G.show_about; }
static bool tips_off(struct nk_context* ctx) { (void)ctx; return !G.tips; }
static bool tips_on(struct nk_context* ctx) { (void)ctx; return G.tips; }
static bool about_shown(struct nk_context* ctx) { return G.show_about && win_of(ctx, "About"); }
static bool turned(struct nk_context* ctx);
static void fit_view(struct nk_context* ctx) { app_view(CV_VIEW_ISO); }
static void cube_on(struct nk_context* ctx) { G.gizmo_style = CV_GIZMO_CUBE; G.hide_axes = false; app_view(CV_VIEW_ISO); }
static void gizmo_axes(struct nk_context* ctx) { G.gizmo_style = CV_GIZMO_AXES; G.gizmo_menu = false; G.gizmo_pos.set = false; G.hide_axes = false; app_view(CV_VIEW_ISO); }
/* a moved gizmo keeps its centre when its style changes (the cube's box is bigger than the axes') */
static float gz_cx, gz_cy;
static void gizmo_moved_axes(struct nk_context* ctx) {
    G.gizmo_style = CV_GIZMO_AXES; G.hide_axes = false;
    G.gizmo_pos = (cv_anchor){ true, CV_BL, 120, 220 };
    cv_box b = uii_gizmo_box(ui_scale()); gz_cx = b.x + b.w / 2; gz_cy = b.y + b.h / 2;
}
static bool gizmo_kept_centre(struct nk_context* ctx) {
    cv_box b = uii_gizmo_box(ui_scale());
    return G.gizmo_style == CV_GIZMO_CUBE && fabsf(b.x + b.w / 2 - gz_cx) < 1.5f && fabsf(b.y + b.h / 2 - gz_cy) < 1.5f;
}
static bool gizmo_menu_shown(struct nk_context* ctx) { return G.gizmo_menu && win_of(ctx, "Gizmo menu"); }
static bool gizmo_is_balls(struct nk_context* ctx) { return G.gizmo_style == CV_GIZMO_BALLS && !G.gizmo_menu; }
static bool gizmo_is_axes(struct nk_context* ctx) { return G.gizmo_style == CV_GIZMO_AXES && !G.gizmo_menu; }
/* the camera before a click on an arrow or a drag: its right, up, eye */
static v3 g_r0, g_u0, g_e0;
static void rec_cam(struct nk_context* ctx) {
    v3 eye, f;
    cam_basis(&G.cam, &eye, &f, &g_r0, &g_u0);
    g_e0 = v3_scale(f, -1.f);
}
static bool turned_left(struct nk_context* ctx) {
    v3 eye, f, r, u;
    cam_basis(&G.cam, &eye, &f, &r, &u);
    return v3_dot(v3_scale(f, -1.f), g_r0) > 0.99f && v3_dot(u, g_u0) > 0.99f;   /* what was on the right is in front */
}
static bool rolled_cw(struct nk_context* ctx) {
    v3 eye, f, r, u;
    cam_basis(&G.cam, &eye, &f, &r, &u);
    return v3_dot(v3_scale(f, -1.f), g_e0) > 0.99f && v3_dot(u, v3_scale(g_r0, -1.f)) > 0.99f;   /* the old left is up */
}
static bool orbited(struct nk_context* ctx) {
    v3 eye, f, r, u;
    cam_basis(&G.cam, &eye, &f, &r, &u);
    return v3_dot(v3_scale(f, -1.f), g_e0) < 0.995f && !G.gizmo_menu;           /* the drag on the cube turned the model */
}
static bool looks_from_pz(struct nk_context* ctx) {
    v3 eye, f, r, u;
    cam_basis(&G.cam, &eye, &f, &r, &u);
    return f.z < -0.99f;                      /* from +Z */
}
static bool gizmo_moved(struct nk_context* ctx) { return G.gizmo_pos.set; }
static bool home_saved(struct nk_context* ctx) { return G.home.set && !G.gizmo_menu; }
static bool home_back(struct nk_context* ctx) {
    v3 eye, f, r, u;
    cam_basis(&G.cam, &eye, &f, &r, &u);
    return G.home.set && v3_dot(v3_scale(f, -1.f), g_e0) > 0.999f;
}
static void go_front(struct nk_context* ctx) { app_view(CV_VIEW_PX); }
static void iso_clear_home(struct nk_context* ctx) { app_set_orbit_free(false); memset(&G.home, 0, sizeof G.home); app_view(CV_VIEW_ISO); G.gizmo_menu = false; }
static bool looks_from_px(struct nk_context* ctx) {
    v3 eye, f, r, u;
    cam_basis(&G.cam, &eye, &f, &r, &u);
    return f.x < -0.99f;                      /* looking along -X: from +X, the Right view */
}
static bool menu_open(struct nk_context* ctx) { return G.menu_on && win_of(ctx, "Menu"); }
static bool menu_closed(struct nk_context* ctx) { return !G.menu_on; }
static bool menu_closed_turned(struct nk_context* ctx) { return !G.menu_on && turned(ctx); }
static bool one_hidden(struct nk_context* ctx) {
    uint32_t n = 0;
    for (uint32_t e = 0; G.hide && e < G.frd.n_elems; e++) n += G.hide[e];
    return n == 1 && G.vis && !G.menu_on;
}
static bool sel_hidden(struct nk_context* ctx) {
    uint32_t n = 0;
    for (uint32_t e = 0; G.hide && e < G.frd.n_elems; e++) n += G.hide[e];
    return n > 1 && !G.sel_n;
}
static bool all_shown(struct nk_context* ctx) { return !G.hide; }
/* the Settings window (the gear): its interface and display rows, its 3D mouse section */
static void settings_open(struct nk_context* ctx) {
    G.show_settings = true;
    struct nk_window* w = nk_window_find(ctx, "Settings");
    if (w) w->scrollbar.y = 0;
}
static void settings_to_samples(struct nk_context* ctx) {       /* the line is below the window's edge */
    struct nk_window* w = nk_window_find(ctx, "Settings");
    if (w) w->scrollbar.y = 600;
}
static void settings_close(struct nk_context* ctx) { G.show_settings = false; }
static bool settings_win_shown(struct nk_context* ctx) { return G.show_settings && win_of(ctx, "Settings"); }
static bool settings_win_gone(struct nk_context* ctx) { return !G.show_settings; }
static void ndof_open(struct nk_context* ctx) {
    G.show_settings = true;
    G.tree[CV_TREE_NDOF] = 1;
    G.ndof_flip[2] = false;
}
static void settings_end(struct nk_context* ctx) {
    struct nk_window* w = nk_window_find(ctx, "Settings");
    if (w) w->scrollbar.y = 100000;        /* Nuklear clamps it to the content */
}
static void ndof_end(struct nk_context* ctx) { G.tree[CV_TREE_NDOF] = 0; G.show_settings = false; sections_open(ctx); }
static bool ndof_flip_set(struct nk_context* ctx) { return G.ndof_flip[2]; }
static bool ndof_flip_clear(struct nk_context* ctx) { return !G.ndof_flip[2]; }
static bool title_shown(struct nk_context* ctx) { return G.title_on && win_of(ctx, "title"); }
/* Start at t = 0: the Settings check adds a position; there the shape and the field are zero */
static bool t0_on(struct nk_context* ctx) { return G.t0_frame && (!app_t0_ok() || app_step_count() == G.frd.n_steps + 1); }
static void t0_go(struct nk_context* ctx) { app_set_pos(0); }
static bool t0_zero(struct nk_context* ctx) {
    if (!app_t0_ok()) return true;                     /* a modal or steady-state model has none */
    if (!G.at_t0 || G.step != 0) return false;
    for (uint32_t i = 0; G.has_field && G.scalar && i < G.frd.n_nodes; i++) if (G.scalar[i] == G.scalar[i] && G.scalar[i] != 0.f) return false;
    for (uint32_t i = 0; G.disp && i < 3 * G.frd.n_nodes; i++) if (G.disp[i] != 0.f) return false;
    return true;
}
/* a click on a plot, find or history calls app_set_step with the increment shown: that leaves t = 0 */
static void t0_leave(struct nk_context* ctx) { if (app_t0_ok()) app_set_step(G.step); }
static bool t0_left(struct nk_context* ctx) { return !app_t0_ok() || !G.at_t0; }
static bool vanim_off(struct nk_context* ctx) { return !G.view_anim && G.view_anim_sec > 0.f; }
static void vanim_on(struct nk_context* ctx) { G.view_anim = true; }
static void t0_off(struct nk_context* ctx) { G.t0_frame = false; app_t0_changed(); }
static bool t0_gone(struct nk_context* ctx) { return !G.at_t0 && app_step_count() == G.frd.n_steps; }
/* smooth steps: scrub the slider between two increments, let go, Play, off */
static bool sm_blend_ok;
static double sm_start;
static void sm_prep(struct nk_context* ctx) { G.smooth_steps = G.interp_snap = true; G.interp_n = 8; G.interp_sec = 0.5f; G.playing = false; app_set_pos(0); }
static void sm_cross(struct nk_context* ctx) { G.anim_on = false; G.playing = false; app_set_pos(0); app_interp_set(1.05); }
static bool sm_synced(struct nk_context* ctx) { return G.step_t > 0.f && G.anim_factor2 == G.step_t; }
/* a number field: a double click selects all of it, typing replaces it */
static void nf_prep(struct nk_context* ctx) { sm_prep(ctx); G.interp_sec = 0.5f; }
static bool nf_set(struct nk_context* ctx) { return fabsf(G.interp_sec - 1.5f) < 1e-4f; }
static bool sm_mid(struct nk_context* ctx) { return G.step_t > 0.f && G.step_t < 1.f && G.disp2 && !G.harmonic; }
/* the blended shape is drawn at the two steps' own display scales: its peak stays ~10% of
   the model, not multiplied by the static step's large auto scale */
static bool sm_fit(struct nk_context* ctx) {
    if (!G.disp || !G.disp2 || !(G.deform_scale > 0.f)) return false;
    float peak = 0.f;
    for (uint32_t i = 0; i < G.frd.n_nodes; i++) {
        float v[3];
        for (int k = 0; k < 3; k++) v[k] = G.deform_scale * G.anim_factor * G.disp[3 * i + k] + G.deform_scale * G.anim_factor2 * G.disp2[3 * i + k];
        float m = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        if (m > peak) peak = m;
    }
    return sqrtf(peak) <= 0.2f * G.diag;
}
/* the scalar at a node of the blended frame is (1 - t) a + t b of the two increments' own */
static void sm_check(struct nk_context* ctx) {
    int pos = app_step_pos(); float t = G.step_t;
    uint32_t n = G.frd.n_nodes, best = 0;
    float* mid = malloc(n * sizeof(float));
    if (!mid || t <= 0.f || !G.has_field) { free(mid); sm_blend_ok = false; return; }
    memcpy(mid, G.scalar, n * sizeof(float));
    app_set_pos(pos); float* a = malloc(n * sizeof(float)); memcpy(a, G.scalar, n * sizeof(float));
    app_set_pos(pos + 1); float* b = malloc(n * sizeof(float)); memcpy(b, G.scalar, n * sizeof(float));
    for (uint32_t i = 0; i < n; i++) if (fabsf(b[i] - a[i]) > fabsf(b[best] - a[best])) best = i;
    float want = (1.f - t) * a[best] + t * b[best];
    sm_blend_ok = fabsf(b[best] - a[best]) > 0.f && fabsf(mid[best] - want) <= 1e-4f * (fabsf(want) + 1.f) && mid[best] != a[best];
    free(mid); free(a); free(b);
}
/* what sits on the shape follows the blend: its uploads carry the second displacement (Gauss points, min / max balls) */
static void sm_ovl(struct nk_context* ctx) { sm_prep(ctx); G.show_gp = true; app_gauss_changed(); app_interp_set(0.5); }
static bool sm_ovl_ok(struct nk_context* ctx) {
    return G.disp2 && cv_render_aux_has_disp2(CV_AUX_GP) && (G.ext_n == 0 || cv_render_aux_has_disp2(CV_AUX_MARK));
}
static void sm_ovl_end(struct nk_context* ctx) { G.show_gp = false; app_gauss_changed(); app_set_pos(0); }
static bool sm_blend(struct nk_context* ctx) { return sm_blend_ok; }
static bool sm_snapped(struct nk_context* ctx) { return G.step_t == 0.f; }
static void sm_off(struct nk_context* ctx) { G.smooth_steps = false; app_interp_set(2.5); }
static bool sm_discrete(struct nk_context* ctx) { return G.step_t == 0.f && !G.disp2; }
static void sm_play(struct nk_context* ctx) { G.smooth_steps = true; G.interp_n = 60; G.interp_sec = 10.f; app_set_pos(0); sm_start = app_interp_pos(); G.playing = true; G.last_tick = 0; }
static bool sm_played(struct nk_context* ctx) { return G.playing && app_interp_pos() > sm_start && G.step_t > 0.f; }
static bool tb_at_first(struct nk_context* ctx) { return app_step_pos() == 0; }
static bool tb_at_last(struct nk_context* ctx) { return app_step_count() > 1 && app_step_pos() == app_step_count() - 1; }
static void tb_mid(struct nk_context* ctx) { G.smooth_steps = false; G.playing = false; app_set_pos(1); }
static bool tb_at_mid(struct nk_context* ctx) { return app_step_pos() == 1; }
static void tb_wheel_on(struct nk_context* ctx) { G.wheel_steps = true; }
static void tb_wheel_off(struct nk_context* ctx) { G.wheel_steps = false; }
static void pm_set(struct nk_context* ctx) { G.play_mode = 0; }
static bool pm_swing(struct nk_context* ctx) { return G.play_mode == 1; }
static bool pm_once(struct nk_context* ctx) { return G.play_mode == 2; }
static bool pm_loop(struct nk_context* ctx) { return G.play_mode == 0; }
static void pm_play_once(struct nk_context* ctx) { G.smooth_steps = false; G.play_mode = 2; G.fps = 60; app_set_pos(0); G.playing = true; G.last_tick = 0; }
static bool pm_stopped(struct nk_context* ctx) { return !G.playing && tb_at_last(ctx); }
static void pm_restore(struct nk_context* ctx) { G.play_mode = 0; G.fps = 8; G.smooth_steps = true; app_set_pos(0); }
static void af_prep(struct nk_context* ctx) { G.smooth_steps = true; G.play_all_frames = false; G.playing = false; }
static bool af_on(struct nk_context* ctx) { return G.play_all_frames; }
static void af_off(struct nk_context* ctx) { G.play_all_frames = false; G.playing = false; app_set_pos(0); }
static void sm_end(struct nk_context* ctx) { G.playing = false; G.interp_n = 8; G.interp_sec = 0.5f; app_set_pos(0); }
static bool title_settings_shown(struct nk_context* ctx) { return G.title_edit && win_of(ctx, "Title block") && !G.menu_on; }
static bool title_settings_gone(struct nk_context* ctx) { return !G.title_edit; }
static void open_title_settings(struct nk_context* ctx) { G.title_edit = true; }
static void render_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_RENDER;
    tab_by_trees();
    struct nk_window* w = nk_window_find(ctx, "Scene");
    if (w) w->scrollbar.y = 0;
}
static void rv_on(struct nk_context* ctx) { G.render_view = true; G.shading = true; G.look = 1; G.look_floor = G.look_shadow = true; }
static bool rv_is_off(struct nk_context* ctx) { return !G.render_view && !app_eff_look() && app_eff_bg_mode() == 0; }
static bool rv_is_on(struct nk_context* ctx) { return G.render_view && app_eff_look(); }
static void bg_white_set(struct nk_context* ctx) { G.bg_mode = 4; }
static bool bg_plain_closed(struct nk_context* ctx) { return G.bg_mode == 0 && !popup_open(ctx, "Toolbar"); }
static void rv_off(struct nk_context* ctx) { G.render_view = false; }
static bool rv_during_render(struct nk_context* ctx) { return app_render_active() && G.render_view; }
static bool rv_restored(struct nk_context* ctx) { return !app_render_active() && !G.render_view; }
static void look_flat(struct nk_context* ctx) { G.shading = false; G.look = 0; }
static void bg_plain(struct nk_context* ctx) { G.bg_mode = 0; }
static bool bg_popup(struct nk_context* ctx) { return popup_open(ctx, "Scene"); }
static bool bg_white(struct nk_context* ctx) { return G.bg_mode == 4 && !popup_open(ctx, "Scene"); }
static void floor_on(struct nk_context* ctx) { G.look_floor = G.look_shadow = true; }
static bool shadow_off(struct nk_context* ctx) { return !G.look_shadow; }
static bool floor_off(struct nk_context* ctx) { return !G.look_floor; }
static void render_16(struct nk_context* ctx) { G.render_samples = 16; }
static void render_stop(struct nk_context* ctx) { app_render_cancel(); }
static bool pic_window_rendered(struct nk_context* ctx) { return G.show_picture && G.pic_quality == 1 && win_of(ctx, "Export picture"); }
static void pic_look_render(struct nk_context* ctx) { (void)ctx; G.pic_look = CV_PIC_LOOK_RENDER; }
/* the Export picture: the legend and the axes left out, a white page; the view's own put back */
static int pic_bg_mode;
static void pic_open(struct nk_context* ctx) {
    (void)ctx;
    G.pic_quality = 0; G.pic_look = CV_PIC_LOOK_SHOWN; G.pic_bg = CV_PIC_BG_WHITE;
    G.pic_legend = G.pic_axes = false; G.pic_title = G.pic_tags = G.pic_markers = true;
    G.hide_legend = G.hide_axes = false; G.bg_mode = 0; pic_bg_mode = G.bg_mode;
    G.note[0] = 0;
    G.show_picture = true;
}
static bool pic_shown(struct nk_context* ctx) { return G.show_picture && win_of(ctx, "Export picture"); }
static bool pic_saved(struct nk_context* ctx) {
    (void)ctx;
    if (app_picture_busy()) return false;
    const char* p = strstr(G.note, "saved ");
    const char* e = p ? strstr(p, ".png") : NULL;
    bool ok = e && cv_file_size(p + 6) > 100 && !G.hide_legend && !G.hide_axes && G.bg_mode == pic_bg_mode;
    if (!ok) fprintf(stderr, "export picture: note '%s', legend %d axes %d bg %d\n", G.note, G.hide_legend, G.hide_axes, G.bg_mode);
    return ok;
}
static bool pvd_saved(struct nk_context* ctx) {
    (void)ctx;
    const char* p = strstr(G.note, "saved ");
    const char* e = p ? strstr(p, ".pvd") : NULL;
    char path[1100];
    if (e) snprintf(path, sizeof path, "%.*s", (int)(e + 4 - (p + 6)), p + 6);
    bool ok = e && cv_file_size(path) > 100;
    if (!ok) fprintf(stderr, "export pvd: note '%s'\n", G.note);
    return ok;
}
static void note_clear(struct nk_context* ctx) { (void)ctx; G.note[0] = 0; }
static void pic_rendered(struct nk_context* ctx) { (void)ctx; G.pic_quality = 1; G.render_samples = 16; G.note[0] = 0; }
static bool pic_rendering(struct nk_context* ctx) { (void)ctx; return app_picture_busy() && app_render_active() && G.hide_legend && G.hide_axes; }
static void pic_end(struct nk_context* ctx) {
    (void)ctx;
    G.pic_quality = 0; G.pic_bg = CV_PIC_BG_SHOWN; G.pic_legend = G.pic_axes = true; G.show_picture = false;
}
static bool look_popup(struct nk_context* ctx) { return popup_open(ctx, "Scene"); }
static bool look_studio(struct nk_context* ctx) { return G.shading && G.look == 1 && !popup_open(ctx, "Scene"); }
static bool title_user_off(struct nk_context* ctx) { return !G.title_line[CV_TB_USER]; }
static void title_off(struct nk_context* ctx) { G.title_on = false; G.title_line[CV_TB_USER] = true; sections_open(ctx); }
/* the title block's text: made from the boxes, today's date in the first format */
static void title_text_open(struct nk_context* ctx) {
    G.title_on = G.title_edit = true; G.title_hand = false;
    snprintf(G.title_date_fmt, sizeof G.title_date_fmt, "%s", cv_tb_date_fmt[0]);
}
/* the block drawn has a line with `what` in it */
static bool title_has(const char* what) {
    char units[96];
    units_summary(units, sizeof units);
    static cv_title_line L[CV_TB_LINES];
    int n = app_title_lines(L, CV_TB_LINES, units);
    for (int i = 0; i < n; i++) if (strstr(L[i].text, what) || strstr(L[i].label, what)) return true;
    return false;
}
static bool title_typed(struct nk_context* ctx) { return G.title_hand && strstr(G.title_text, "Qzx") && title_has("Qzx"); }
static bool title_reset(struct nk_context* ctx) { return !G.title_hand && !strstr(G.title_text, "Qzx") && !title_has("Qzx") && title_has(app_title_line_name(CV_TB_FILE)); }
static bool title_fmt_picked(struct nk_context* ctx) {
    if (!strcmp(G.title_date_fmt, cv_tb_date_fmt[0]) || popup_open(ctx, "Title block")) return false;
    for (int i = 1; i < CV_TB_DATE_N; i++) if (!strcmp(G.title_date_fmt, cv_tb_date_fmt[i])) return true;
    return false;
}
static bool title_fmt_list(struct nk_context* ctx) { return popup_open(ctx, "Title block"); }
static void title_text_off(struct nk_context* ctx) {
    G.title_on = false; G.title_hand = false;
    snprintf(G.title_date_fmt, sizeof G.title_date_fmt, "%s", cv_tb_date_fmt[0]);
}
static bool ui_smaller(struct nk_context* ctx) { return ui_get_zoom() < 0.99f; }
static bool ui_normal(struct nk_context* ctx) { return fabsf(ui_get_zoom() - 1.f) < 0.01f; }
static bool glass_on(struct nk_context* ctx) { return G.ui_glass; }
static bool glass_slid(struct nk_context* ctx) { return G.ui_glass && fabsf(G.ui_glass_alpha - 0.7f) > 0.01f && G.ui_glass_alpha >= 0.2f; }
static bool glass_off(struct nk_context* ctx) { return !G.ui_glass; }
static void glass_reset(struct nk_context* ctx) {
    G.ui_glass = false; G.ui_glass_alpha = 0.7f; G.ui_float = true;
    G.ui_glass_boxes = 0.6f; G.ui_glass_buttons = 1.f; G.ui_glass_headers = 0.5f;
}
static void glass_defaults(struct nk_context* ctx) { glass_reset(ctx); G.ui_glass = true; }
static bool glass_btn_slid(struct nk_context* ctx) { return G.ui_glass_buttons < 0.99f && G.ui_glass_buttons >= 0.2f; }
static void glass_box_high(struct nk_context* ctx) { G.ui_glass_boxes = 0.95f; }   /* the slider's middle is the default */
static bool glass_box_slid(struct nk_context* ctx) { return G.ui_glass_boxes < 0.9f && G.ui_glass_boxes >= 0.2f; }
static bool glass_hdr_slid(struct nk_context* ctx) { return fabsf(G.ui_glass_headers - 0.5f) > 0.01f && G.ui_glass_headers >= 0.2f; }
/* floating: the free area starts a gap past the Scene card; docked: at the pane's edge */
static bool float_on(struct nk_context* ctx) { return G.ui_float && uii_float() && G.vp_y > (int)uii_float_gap(ui_scale()); }
static bool float_off(struct nk_context* ctx) { return !G.ui_float && !uii_float() && uii_float_gap(ui_scale()) == 0; }
static void symbols_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_VIEW || k == CV_TREE_SYMBOLS;
    tab_by_trees();
    struct nk_window* w = nk_window_find(ctx, "Scene");
    if (w) w->scrollbar.y = 0;
}
static bool symcol_off(struct nk_context* ctx) { return !G.sym_field; }
static void symcol_on(struct nk_context* ctx) { G.sym_field = true; deck_refresh_symbols(); app_refresh_range(); sections_open(ctx); }
static bool thin_on(struct nk_context* ctx) { return G.sym_thin; }
static void thin_off(struct nk_context* ctx) { G.sym_thin = false; sections_open(ctx); }
static void clip_panel(struct nk_context* ctx) {
    close_all(ctx);
    G.clip_on = true; G.clip_free = false; G.clip_edges = false; G.clip_arm = 0;
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_VIEW || k == CV_TREE_CLIP;
    tab_by_trees();
    struct nk_window* w = nk_window_find(ctx, "Scene");
    if (w) w->scrollbar.y = 0;
}
static void clip_three_now(struct nk_context* ctx) {      /* any three of the first nodes that are not in a line */
    uint32_t n = G.frd.n_nodes < 12 ? G.frd.n_nodes : 12;
    for (uint32_t a = 0; a + 2 < n; a++) {
        uint32_t ids[3] = { G.frd.node_id[a], G.frd.node_id[a + 1], G.frd.node_id[a + 2] };
        if (app_clip_three(ids)) return;
    }
}
static void clip_done(struct nk_context* ctx) { G.clip_on = G.clip_free = G.clip_edges = false; G.clip_arm = 0; sections_open(ctx); }
static bool clip_edges_on(struct nk_context* ctx) { return G.clip_edges; }
static bool clip_arm_one(struct nk_context* ctx) { return G.clip_arm == 1; }
static bool clip_arm_three(struct nk_context* ctx) { return G.clip_arm == 2; }
static bool clip_is_free(struct nk_context* ctx) { return G.clip_free && G.clip_r > 0.f; }
static bool clip_is_axis(struct nk_context* ctx) { return G.clip_on && !G.clip_free; }
static bool clipped(struct nk_context* ctx) { return G.clip_on && !G.menu_on; }
static void unclip(struct nk_context* ctx) { G.clip_on = false; }
/* saved clip planes: one through the first node along X, kept in the .ccxview */
static void clip_node_x(struct nk_context* ctx) {
    app_clip_saved_clear(); G.clip_axis = 0; G.clip_flip = false; app_clip_node(G.frd.node_id[0]);
}
static bool csv_one(struct nk_context* ctx) {
    const cv_clip_saved* p = app_clip_saved_at(0);
    return app_clip_saved_count() == 1 && p && !p->three && p->axis == 0 && p->node == G.frd.node_id[0] &&
           !strcmp(p->name, "plane 1") && app_clip_saved_shown(0);
}
static void clip_nudge(struct nk_context* ctx) { G.clip_pos = G.clip_pos > 0.5f ? G.clip_pos - 0.2f : G.clip_pos + 0.2f; }
static bool csv_not_shown(struct nk_context* ctx) { return G.clip_on && !app_clip_saved_shown(0); }
static bool csv_shown(struct nk_context* ctx) { return G.clip_on && app_clip_saved_shown(0); }
static bool csv_off(struct nk_context* ctx) { return !G.clip_on && app_clip_saved_count() == 1; }
static bool csv_in_file(struct nk_context* ctx) {          /* written, and read back as it was */
    char path[1100];
    if (!app_sidecar_save() || !app_sidecar_path(path, sizeof path)) return false;
    cv_cfg c = {0};
    bool ok = cv_cfg_load(&c, path) && strstr(cv_cfg_get(&c, "clip_plane1", ""), "plane 1") != NULL;
    cv_cfg_free(&c);
    return ok;
}
static void csv_reread(struct nk_context* ctx) { app_clip_saved_clear(); app_sidecar_load(false); }
static bool csv_back(struct nk_context* ctx) {
    const cv_clip_saved* p = app_clip_saved_at(0);
    return app_clip_saved_count() == 1 && p && p->node == G.frd.node_id[0] && !strcmp(p->name, "plane 1");
}
static bool csv_none(struct nk_context* ctx) { return app_clip_saved_count() == 0; }
/* the selection CSV beside the model: a header and a row per selected element */
static bool csv_saved(struct nk_context* ctx) {
    char path[1100];
    snprintf(path, sizeof path, "%s", G.path);
    char* dot = strrchr(path, '.');
    if (dot) *dot = 0;
    strncat(path, "_selection.csv", sizeof path - strlen(path) - 1);
    FILE* f = cv_fopen(path, "r");
    if (!f) return false;
    int lines = 0, c;
    while ((c = fgetc(f)) != EOF) lines += c == '\n';
    fclose(f);
    return lines == (int)G.sel_n + 1;
}
/* a box round the whole view: its max is the field's max, the probe on it */
static bool box_found(struct nk_context* ctx) {
    return !G.box_arm && G.boxq.on && G.probe_on && G.boxq.vmax == G.data_max && G.boxq.vmin <= G.boxq.vmax &&
           G.probe_value == G.boxq.vmax;
}
static void open_integrals(struct nk_context* ctx) { app_integ_open(CV_IK_VOLUME, "shown"); }
static bool integrals_gone(struct nk_context* ctx) { return !GI.open; }
static bool integrals_shown(struct nk_context* ctx) { return GI.open && win_of(ctx, "Integrals") && GI.n > 0; }
static bool integrals_popup(struct nk_context* ctx) { return popup_open(ctx, "Integrals"); }
static bool integrals_nodes(struct nk_context* ctx) { return GI.open && GI.kind == CV_IK_NODES && GI.n > 0; }
static bool integrals_set(struct nk_context* ctx) { return GI.open && GI.kind == CV_IK_VOLUME && !strcasecmp(GI.target, "EALL") && GI.n > 0; }
static bool integrals_sel(struct nk_context* ctx) { return GI.open && !strcmp(GI.target, "selection") && GI.n > 0; }
static void integrals_close(struct nk_context* ctx) { app_integ_close(); }
/* only Fields open, the panel at its top: the integrate button in sight */
static void fields_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static void app_sel_clear_ctx(struct nk_context* ctx) { app_sel_clear(); G.probe_on = false; }
static void integrals_end(struct nk_context* ctx) { app_integ_close(); app_sel_clear(); sections_open(ctx); }
static bool deform_toggled(struct nk_context* ctx) { return G.deform != was.deform; }
static bool markers_toggled(struct nk_context* ctx) { return G.show_markers != was.markers; }
static void first_field(struct nk_context* ctx) { app_select_src("DISP", CV_COMP_MAG, 0); }
static bool ortho_on(struct nk_context* ctx) { return G.cam.ortho; }
static bool ortho_off(struct nk_context* ctx) { return !G.cam.ortho; }
static bool field_other(struct nk_context* ctx) { return G.field_src == 0 && strcmp(G.field_name, "DISP") != 0; }
static bool field_disp(struct nk_context* ctx) { return G.field_src == 0 && !strcmp(G.field_name, "DISP"); }
static bool comp_changed(struct nk_context* ctx) { return G.comp != was.comp; }
static bool symbols_off(struct nk_context* ctx) { return !G.show_bc && !G.show_loads && !G.show_links && !G.show_disc; }
static bool symbols_on(struct nk_context* ctx) { return G.show_bc && G.show_loads && G.show_links && G.show_disc; }
static bool edges_toggled(struct nk_context* ctx) { return G.show_edges != was.edges; }
static bool units_changed(struct nk_context* ctx) { return G.units != was.units; }
static bool units_shown(struct nk_context* ctx) { return G.show_units && win_of(ctx, "Units"); }
static bool units_over_sidebar(struct nk_context* ctx) { struct nk_window* w = win_of(ctx, "Units"); return w && w->bounds.x < G.vp_x - 50; }
static bool units_gone(struct nk_context* ctx) { return !G.show_units && !win_of(ctx, "Units"); }
static bool messages_gone(struct nk_context* ctx) { return !G.show_msgs; }
static bool formula_gone(struct nk_context* ctx) { return !G.show_calc_help; }
/* the Export section's animation format: only Export open, the Scene pane scrolled to its end */
static void export_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_EXPORT;
    tab_by_trees();
    G.exp_video = true; G.exp_gif = false; G.exp_webp = false;
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 100000;
}
static bool export_gif(struct nk_context* ctx) { return G.exp_video && G.exp_gif && !G.exp_webp; }
static bool export_webp(struct nk_context* ctx) { return G.exp_video && G.exp_webp; }
static bool export_png(struct nk_context* ctx) { return !G.exp_video; }
static bool export_mp4(struct nk_context* ctx) { return G.exp_video && !G.exp_gif && !G.exp_webp; }
static bool report_saved(struct nk_context* ctx) {
    const char* p = strstr(G.note, "saved ");
    const char* e = p ? strstr(p, "_report.md") : NULL;
    return e && cv_file_size(p + 6) > 100;
}
static bool report_pdf_saved(struct nk_context* ctx) {
    const char* p = strstr(G.note, "saved ");
    const char* e = p ? strstr(p, "_report.pdf") : NULL;
    if (!e || cv_file_size(p + 6) < 1000) return false;
    FILE* fp = cv_fopen(p + 6, "rb");
    char h[5] = {0};
    bool ok = fp && fread(h, 1, 5, fp) == 5 && !memcmp(h, "%PDF-", 5);
    if (fp) fclose(fp);
    return ok;
}
/* "Export all steps for ParaView": paused after starting so the box can be clicked, then cancelled
   (button, Esc: no .pvd), and once let run to the end (.pvd written) */
static void pvd_paths(char* pvd, char* sub, size_t n) {
    char base[1024];
    snprintf(base, sizeof base, "%s", G.path);
    char* dot = strrchr(base, '.');
    if (dot) *dot = 0;
    snprintf(pvd, n, "%s_paraview.pvd", base);
    snprintf(sub, n, "%s_paraview/%s_paraview_0001.vtu", base, cv_basename(base));
}
static void pvd_start_held(struct nk_context* ctx) {
    char a[1100], b[1100];
    pvd_paths(a, b, sizeof a);
    cv_remove(a); cv_remove(b);
    app_pvd_hold(true);
    app_export_pvd();
}
static void pvd_start_free(struct nk_context* ctx) { app_pvd_hold(false); char a[1100], b[1100]; pvd_paths(a, b, sizeof a); cv_remove(a); app_export_pvd(); }
static bool pvd_box(struct nk_context* ctx) { return app_pvd_running() && find_mark("Exporting for ParaView", "#pvd box") && win_of(ctx, "pvddim"); }
static bool pvd_cancelled(struct nk_context* ctx) {
    char a[1100], b[1100];
    pvd_paths(a, b, sizeof a);
    return !app_pvd_running() && !find_mark("Exporting for ParaView", "#pvd box") && cv_file_size(a) == 0 && cv_file_size(b) == 0
           && strstr(G.note, "cancelled");
}
static bool pvd_done(struct nk_context* ctx) {
    char a[1100], b[1100];
    pvd_paths(a, b, sizeof a);
    return !app_pvd_running() && cv_file_size(a) > 0 && cv_file_size(b) > 0 && strstr(G.note, "saved");
}
static void pvd_end(struct nk_context* ctx) { app_pvd_hold(false); app_pvd_cancel(); }

/* the Report builder: the Mesh part left out, the isometric and three axis views in the PDF */
static cv_camera rep_cam;
static void rep_open(struct nk_context* ctx) {
    (void)ctx;
    G.rep_skip = 0; G.rep_pics = CV_REP_PIC_ISO | CV_REP_PIC_FRONT | CV_REP_PIC_TOP | CV_REP_PIC_RIGHT; G.rep_pdf = true;
    G.show_report = true;
    rep_cam = G.cam;
}
static bool rep_shown(struct nk_context* ctx) { return G.show_report && win_of(ctx, "Report builder"); }
static bool rep_mesh_off(struct nk_context* ctx) { (void)ctx; return G.rep_skip == CV_RP_MESH; }
static bool has(const char* b, size_t n, const char* w) {
    size_t k = strlen(w);
    for (size_t i = 0; i + k <= n; i++) if (!memcmp(b + i, w, k)) return true;
    return false;
}
static bool rep_pdf_pictures(struct nk_context* ctx) {
    if (app_report_busy() || !report_pdf_saved(ctx)) return false;
    const char* p = strstr(G.note, "saved ") + 6;
    size_t n = (size_t)cv_file_size(p);
    FILE* fp = cv_fopen(p, "rb");
    char* b = fp ? malloc(n + 1) : NULL;
    bool ok = b && fread(b, 1, n, fp) == n;
    if (fp) fclose(fp);
    int imgs = 0;
    if (ok) {
        b[n] = 0;
        for (size_t i = 0; i + 14 < n; i++) imgs += !memcmp(b + i, "/Subtype /Image", 15);
        ok = imgs == 4 && has(b, n, "Pictures)") && !has(b, n, "(Elements by type)");
    }
    free(b);
    char t[1100];
    snprintf(t, sizeof t, "%.*s_iso_tmp.png", (int)(strlen(p) - 4), p);     /* the pictures were removed */
    if (cv_file_size(t) > 0) ok = false;
    if (memcmp(&G.cam, &rep_cam, sizeof rep_cam)) ok = false;                /* the view is put back */
    if (!ok) fprintf(stderr, "report builder: %d pictures in %s\n", imgs, p);
    return ok;
}
static void rep_end(struct nk_context* ctx) { (void)ctx; G.rep_skip = 0; G.show_report = false; }
static void export_end(struct nk_context* ctx) {
    G.exp_video = true; G.exp_gif = false; G.exp_webp = false;
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
/* the formula library: Fields open and scrolled down to the Calculated section, its saved list unfolded */
static void formulas_open(struct nk_context* ctx) {
    O.formula_lib = "build/ui-test/formulas.txt";
    cv_remove(O.formula_lib);
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS;
    tab_by_trees();
    calc_draft_set("S1 - S3"); app_pick_calc(calc_draft());
    ui_lib_open = NK_MAXIMIZED;
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 100000;
}
static bool formulas_one(struct nk_context* ctx) { return app_formulas()->n == 1 && !strcmp(app_formulas()->a[0].name, "t1") && !strcmp(app_formulas()->a[0].expr, "S1 - S3"); }
static void formulas_other_formula(struct nk_context* ctx) { calc_draft_set("S1"); app_pick_calc(calc_draft()); }
static bool formulas_picked(struct nk_context* ctx) { return !strcmp(G.calc_expr, "S1 - S3") && G.field_src == 2; }
static bool formulas_none(struct nk_context* ctx) { return app_formulas()->n == 0; }
static void formulas_end(struct nk_context* ctx) {
    ui_lib_open = NK_MINIMIZED; cv_remove("build/ui-test/formulas.txt");
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static bool convergence_gone(struct nk_context* ctx) { return !G.show_conv; }
static bool legend_settings_shown(struct nk_context* ctx) { return G.legend_edit && win_of(ctx, "Legend settings"); }
static bool legend_settings_gone(struct nk_context* ctx) { return !G.legend_edit; }
static void range_locked(struct nk_context* ctx) { G.range_lock = true; }
static bool oor_list_open(struct nk_context* ctx) { return popup_open(ctx, "Legend settings"); }
static bool oor_list_gone(struct nk_context* ctx) { return !popup_open(ctx, "Legend settings"); }
static void range_huge(struct nk_context* ctx) { G.range_lock = true; G.rmin = 0; G.rmax = 2e11f; }
static void range_inf(struct nk_context* ctx) { G.range_lock = true; G.rmin = -INFINITY; G.rmax = INFINITY; }
static bool range_huge_drawn(struct nk_context* ctx) { return legend_settings_shown(ctx); }
static void range_free(struct nk_context* ctx) { G.range_lock = false; app_refresh_range(); }
/* every conditional row on: a locked range, a colour each way, fixed decimals (issue 56: the window cut its last rows) */
static void legend_all_rows(struct nk_context* ctx) { G.range_lock = true; G.oor_mode[0] = G.oor_mode[1] = 2; G.legend_fmt = 1; }
static void legend_rows_back(struct nk_context* ctx) { G.oor_mode[0] = G.oor_mode[1] = 1; G.legend_fmt = 0; G.box_arm = false; range_free(ctx); }
static bool legend_settings_fit(struct nk_context* ctx) {
    struct nk_window* w = win_of(ctx, "Legend settings");
    const mark* m = find_mark("Legend settings", "Back to the defaults: legend top-right");
    return w && m && m->r.y + m->r.h <= w->bounds.y + w->bounds.h;
}
/* the Colour palettes window (#53): one made from the legend, used, grown by a colour, deleted */
static int cpal_was_cmap, cpal_was_bands;
static void cpal_open(struct nk_context* ctx) {
    cv_pal_clear();
    cpal_was_cmap = G.cmap; cpal_was_bands = G.bands;
    G.bands = 6;
    app_colormap(CV_CMAP_JET);
    G.show_cpal = true;
}
static void cpal_reset(struct nk_context* ctx) {
    G.show_cpal = false;
    cv_pal_clear();
    G.bands = cpal_was_bands;
    app_colormap(cpal_was_cmap);
}
static bool cpal_shown(struct nk_context* ctx) { return G.show_cpal && win_of(ctx, "Colour palettes"); }
static bool cpal_made(struct nk_context* ctx) {
    const cv_pal* p = cv_pal_at(0);
    return cv_pal_count() == 1 && p->n == 6 && !p->blend && !strcmp(p->name, "Jet copy");
}
static bool cpal_used(struct nk_context* ctx) { return G.cmap == CV_CMAP_N && G.bands == 6 && !strcmp(cv_cmap_name(G.cmap), "Jet copy"); }
static bool cpal_grew(struct nk_context* ctx) { return cv_pal_count() == 1 && cv_pal_at(0)->n == 7 && G.bands == 7; }
static bool cpal_gone(struct nk_context* ctx) { return cv_pal_count() == 0 && G.cmap == CV_CMAP_FAST; }

/* the View tab's Colours & legend with a locked range: its min box is typed into, the path box above keeps its text (issue 54) */
static char path_was[sizeof G.open_buf];
static void range_box_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_COLOURS;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
    G.range_lock = true; G.rmin = 0.5f; G.rmax = 0.99f;
    memcpy(path_was, G.open_buf, sizeof path_was);
}
static bool path_kept(struct nk_context* ctx) { return !strcmp(G.open_buf, path_was); }
static bool range_min_typed(struct nk_context* ctx) { return fabsf(G.rmin - 0.25f) < 1e-6f && !strcmp(G.open_buf, path_was) && !ui_text_focus(ctx); }
static bool find_gone(struct nk_context* ctx) { return !G.find_open; }
static bool browser_gone(struct nk_context* ctx) { return !G.browser_open; }
static bool zoomed(struct nk_context* ctx) { return G.cam.dist != was.cam.dist; }
static bool zoom_held(struct nk_context* ctx) { return G.cam.dist <= app_dist_max() * 1.0001f && G.cam.dist > was.cam.dist; }
static bool not_zoomed(struct nk_context* ctx) { return G.cam.dist == was.cam.dist; }
static bool turned(struct nk_context* ctx) { return memcmp(&G.cam, &was.cam, sizeof G.cam) != 0; }
static bool scene_scrolled(struct nk_context* ctx) { struct nk_window* w = win_of(ctx, "Scene"); return w && (float)w->scrollbar.y != was.scroll; }
/* pan: the point of the model under the cursor when the drag began is still under it */
static v3 grabbed; static bool grabbed_on;
/* the orbit target three times as deep, the eye where it was: the same picture, but
   the model no longer at the target's depth, as after zooming in on a detail */
static void target_far(struct nk_context* ctx) {
    v3 eye, f, r, u;
    cam_basis(&G.cam, &eye, &f, &r, &u);
    G.cam.dist *= 3;
    G.cam.target = v3_add(eye, v3_scale(f, G.cam.dist));
}
static void grab(struct nk_context* ctx) { grabbed_on = false; app_cursor_point(T.mx, T.my, &grabbed, &grabbed_on); }
static bool grab_on_model(struct nk_context* ctx) { return grabbed_on; }
static bool grab_follows(struct nk_context* ctx) {
    float sx, sy;
    return app_project(grabbed, &sx, &sy) && fabsf(sx - T.mx) < 3 && fabsf(sy - T.my) < 3;
}
/* a drag off the model turns about a point on the box of what is drawn, not the far target */
static bool pivot_on_box(struct nk_context* ctx) {
    if (!G.orbit_pivot_on) return false;
    v3 p = G.orbit_pivot, lo = G.vmin, hi = G.vmax;
    float e = 1e-3f * G.diag;
    return p.x >= lo.x - e && p.y >= lo.y - e && p.z >= lo.z - e && p.x <= hi.x + e && p.y <= hi.y + e && p.z <= hi.z + e;
}
static bool pivot_off(struct nk_context* ctx) { return !G.orbit_pivot_on; }
static void box_off(struct nk_context* ctx) { G.orbit_box = false; }
static void box_on(struct nk_context* ctx) { G.orbit_box = true; }
/* flying, with only View > Camera open and the sidebar at its top: the flight's rows in sight */
static int fly_tree[CV_TREE_N];
static void fly_on(struct nk_context* ctx) {
    app_set_flight(true); G.fly_clip = CV_EYE_OFF;
    memcpy(fly_tree, G.tree, sizeof fly_tree);
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_VIEW || k == CV_TREE_CAMERA;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene");
    if (w) w->scrollbar.y = 0;
}
static void fly_off(struct nk_context* ctx) { app_set_flight(false); G.fly_clip = CV_EYE_OFF; memcpy(G.tree, fly_tree, sizeof fly_tree); }
static bool fly_cuts(struct nk_context* ctx) { return G.fly_clip == CV_EYE_CUT; }
static bool fly_hides(struct nk_context* ctx) { return G.fly_clip == CV_EYE_HIDE; }
static void fly_depth_low(struct nk_context* ctx) { G.fly_clip_depth = 0.f; }
static bool fly_depth_up(struct nk_context* ctx) { return G.fly_clip_depth > 0.f; }
static bool scene_still(struct nk_context* ctx) { return !scene_scrolled(ctx); }
/* REBAR's design values in its options in Fields: a copy of the elements sample (shells,
   its deck) under build/, REBAR's subgroup and options asked open as --rebar-window does */
static void open_rebar_model(struct nk_context* ctx) {
    copy_file("samples/elements/elements.frd", "build/ui-test/model/elements.frd");
    copy_file("samples/elements/elements.inp", "build/ui-test/model/elements.inp");
    cv_remove("build/ui-test/model/elements.ccxview");
    app_open("build/ui-test/model/elements.frd");
}
static bool rebar_model_open(struct nk_context* ctx) {
    if (!G.loaded || app_busy() || !strstr(G.path, "model/elements.frd") || !G.frd.n_steps) return false;
    for (int f = 0; f < G.frd.steps[G.step].nfields; f++) if (!strcmp(G.frd.steps[G.step].fields[f].name, "REBAR")) return true;
    return false;
}
/* element-nodal results (FRD IRTYPE 3): a model written here, two hexes stacked with a quad shell on top, STRESS on the
   hexes and STRPOS / STRNEG on the shell, each a value for every node of every element */
static void write_en_model(void) {
    FILE* o = cv_fopen("build/ui-test/model/enodal.frd", "w");
    if (!o) return;
    fprintf(o, "    1CFEMAST\n    2C                12                                     1\n");
    for (int i = 0; i < 12; i++) fprintf(o, " -1%10d%12.5E%12.5E%12.5E\n", i + 1, (double)(i % 2), (double)((i / 2) % 2), (double)(i / 4));
    fprintf(o, " -3\n    3C                 3                                     1\n");
    static const int h[3][8] = { { 1, 2, 4, 3, 5, 6, 8, 7 }, { 5, 6, 8, 7, 9, 10, 12, 11 }, { 9, 10, 12, 11 } };
    for (int e = 0; e < 3; e++) {
        fprintf(o, " -1%10d%5d%5d%5d\n -2", 10 + e, e < 2 ? 1 : 9, 0, 1);
        for (int j = 0; j < (e < 2 ? 8 : 4); j++) fprintf(o, "%10d", h[e][j]);
        fprintf(o, "\n");
    }
    fprintf(o, " -3\n    1PSTEP                   1           1           1\n  100CL  101 1.00000E+00          20                     0    1\n");
    static const char* const nm[3] = { "STRESS", "STRPOS", "STRNEG" };
    static const char* const cn[6] = { "SXX", "SYY", "SZZ", "SXY", "SYZ", "SZX" };
    for (int f = 0; f < 3; f++) {
        fprintf(o, " -4  %-8s%4d%5d\n", nm[f], 6, 3);
        for (int c = 0; c < 6; c++) fprintf(o, " -5  %-8s%4d%5d%5d%5d\n", cn[c], 1, 2, c + 1, 0);
        for (int e = f ? 2 : 0; e < (f ? 3 : 2); e++)
            for (int p = 0; p < (e < 2 ? 8 : 4); p++) {
                double s = f == 0 ? 100.0 * (e + 1) + 10.0 * p : f == 1 ? 400.0 + 20.0 * p : -150.0 - 20.0 * p;
                fprintf(o, " -1%10d%10d%12.5E%12.5E%12.5E%12.5E%12.5E%12.5E\n", 10 + e, h[e][p], s, 0.3 * s, 0.1 * s, 0.0, 0.0, 0.0);
            }
        fprintf(o, " -3\n");
    }
    fprintf(o, " 9999\n");
    fclose(o);
}
static void open_en_model(struct nk_context* ctx) {
    write_en_model();
    cv_remove("build/ui-test/model/enodal.ccxview");
    G.en_on = true; G.en_avg = CV_EN_AVG_NONE; G.en_side = CV_EN_BOTH;
    app_open("build/ui-test/model/enodal.frd");
}
static bool en_model_open(struct nk_context* ctx) {
    return G.loaded && !app_busy() && strstr(G.path, "model/enodal.frd") && G.frd.n_steps == 1 && app_en_active() && G.frd.n_elems == 3;
}
/* Stress is one entry for STRESS, STRPOS and STRNEG, in the lists the toolbar and the picker offer */
static bool en_one_entry(struct nk_context* ctx) {
    const cv_step* st = &G.frd.steps[G.step];
    int listed = 0;
    for (int i = 0; i < st->nfields; i++) listed += app_en_listed(st, i);
    uii_fstate f = uii_field_state();
    uii_fpcat c[32];
    int n = uii_fp_cats(&f, c, 32), stress = 0, strpos = 0;
    for (int i = 0; i < n; i++) { stress += !strcmp(c[i].title, "Stress"); strpos += strstr(c[i].title, "STRPOS") != NULL; }
    return st->nfields == 3 && listed == 1 && stress == 1 && strpos == 0 && !strcmp(app_field_title(st, 0), "Stress");
}
static void en_options_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS;
    tab_by_trees();
    for (int f = 0; f < G.frd.steps[G.step].nfields; f++) *uii_fnode_state(G.frd.steps[G.step].fields[f].name, false) = 0;
    snprintf(G.fields_open, sizeof G.fields_open, "STRESS");
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
    app_select("STRESS", CV_COMP_MISES);
}
static bool en_side_top(struct nk_context* ctx) { return G.en_side == CV_EN_TOP && app_en_active() && strstr(G.legend_lines[1], "top"); }
static bool en_side_bottom(struct nk_context* ctx) { return G.en_side == CV_EN_BOTTOM && app_en_active() && strstr(G.legend_lines[1], "bottom"); }
static bool en_avg_scalar(struct nk_context* ctx) {
    bool said = false;
    for (size_t i = 0; i < G.msgs.n; i++) if (strstr(G.msgs.a[i].text, "not averaged")) said = true;
    return G.en_avg == CV_EN_AVG_SCALAR && app_en_active() && said;         /* no .inp here: nothing averages, and Messages says why */
}
static void en_tb_sides(struct nk_context* ctx) { G.en_side = CV_EN_BOTH; cv_toolbar_set("tb:sides"); G.ui_float = false; }
static void en_tb_end(struct nk_context* ctx) { cv_toolbar_set(CV_TB_DEFAULT); G.ui_float = true; G.en_side = CV_EN_BOTH; G.en_avg = CV_EN_AVG_NONE; app_select("STRESS", CV_COMP_MISES); }
static bool en_is_off(struct nk_context* ctx) { return !G.en_on && !app_en_active(); }
static bool en_is_on(struct nk_context* ctx) { return G.en_on && app_en_active(); }
static void en_end(struct nk_context* ctx) { G.en_on = true; G.en_side = CV_EN_BOTH; G.en_avg = CV_EN_AVG_NONE; G.tree[CV_TREE_FIELDS] = 0; G.fields_open[0] = 0; cv_toolbar_set(CV_TB_DEFAULT); G.ui_float = true; sections_open(ctx); }
/* mesh quality on shells: a copy of the shellplate sample (S8R, its deck) under build/.
   CalculiX wrote each shell as a thin hex20; with the deck each is measured on its
   square quad8, aspect 1, not on the brick (aspect 5) */
static bool mq_def_was;
static void open_shell_model(struct nk_context* ctx) {
    copy_file("samples/shellplate/shellplate.frd", "build/ui-test/model/shellplate.frd");
    copy_file("samples/shellplate/shellplate.inp", "build/ui-test/model/shellplate.inp");
    cv_remove("build/ui-test/model/shellplate.ccxview");
    app_open("build/ui-test/model/shellplate.frd");
}
static bool shell_model_open(struct nk_context* ctx) {
    return G.loaded && !app_busy() && strstr(G.path, "model/shellplate.frd") && deck_get();
}
/* the samples (sample.h): the lattice, small, opened; its window generates it anew */
static double smp_t;
static void smp_open(struct nk_context* ctx) { app_open("sample:lattice:elems=20,incs=5"); }
static bool smp_is_open(struct nk_context* ctx) {
    return G.loaded && !app_busy() && G.sample_spec[0] && !strcmp(G.path, "lattice.sample") && G.frd.n_steps == 5 && G.step == 4 && G.has_field && deck_get();
}
static void open_samples(struct nk_context* ctx) { G.show_samples = true; smp_t = G.watch_t; }
static bool samples_gone(struct nk_context* ctx) { return !G.show_samples; }
static bool samples_shown(struct nk_context* ctx) { return G.show_samples && win_of(ctx, "Samples"); }
static bool smp_again(struct nk_context* ctx) { return smp_is_open(ctx) && G.watch_t > smp_t && strstr(G.sample_spec, "elems=20"); }
/* every model of the Samples window opens, not only those someone tried by hand */
static bool smp_on(const char* id) {
    size_t n = strlen(id);
    return G.loaded && !app_busy() && !strncmp(G.sample_spec, "sample:", 7) && !strncmp(G.sample_spec + 7, id, n) && G.frd.n_elems > 0 && G.has_field;
}
static bool smp_on_gears(struct nk_context* ctx) { return smp_on("gears"); }
static bool smp_on_turbine(struct nk_context* ctx) { return smp_on("turbine"); }
static bool smp_on_flange(struct nk_context* ctx) { return smp_on("flange"); }
static bool smp_on_crush(struct nk_context* ctx) { return smp_on("crush"); }
static bool smp_on_debond(struct nk_context* ctx) { return smp_on("debond"); }
static bool smp_on_wing(struct nk_context* ctx) { return smp_on("wing"); }
static bool smp_on_bridge(struct nk_context* ctx) { return smp_on("bridge"); }
static bool smp_on_plate(struct nk_context* ctx) { return smp_on("plate"); }
/* Play on a model with contact pairs: the view turns under the mouse meanwhile */
static cv_camera play_cam;
static double play_pos0;
static void play_gears(struct nk_context* ctx) { app_open("sample:gears:incs=12"); }
static void play_go(struct nk_context* ctx) { G.interp_sec = 0.1f; G.playing = true; play_cam = G.cam; play_pos0 = app_interp_pos(); }
static void play_stop(struct nk_context* ctx) { G.playing = false; G.interp_sec = 0.5f; app_set_step(0); }
static bool play_turned(struct nk_context* ctx) { return G.playing && memcmp(&play_cam, &G.cam, sizeof play_cam) != 0; }
static bool play_moved(struct nk_context* ctx) { return fabs(app_interp_pos() - play_pos0) > 1e-6; }

static bool smp_list_off(struct nk_context* ctx) { return !G.sample_list; }
static bool smp_list_on(struct nk_context* ctx) { return G.sample_list; }

static void shell_aspect(struct nk_context* ctx) {
    mq_def_was = G.mesh_deformed;
    G.mesh_deformed = false;
    app_pick_mesh(CV_MQ_ASPECT);
    G.show_mesh = true;
}
static bool shell_measured(struct nk_context* ctx) {
    static mesh_stat st[CV_MQ_N];
    mesh_info in;
    if (!G.has_field || !mesh_stats(st, &in)) return false;
    return in.on_deck == G.frd.n_elems && in.per_type[10] == G.frd.n_elems && st[CV_MQ_ASPECT].n &&
           st[CV_MQ_ASPECT].max < 1.01 && st[CV_MQ_CCX].min > 0.99 && st[CV_MQ_SHAPE].n == 0;
}
static void shell_done(struct nk_context* ctx) {
    G.mesh_deformed = mq_def_was;
    mesh_changed();
    G.show_mesh = false;
    app_pick_field("DISP", CV_COMP_MAG, 0);
}
static void rebar_options_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS;
    tab_by_trees();
    for (int f = 0; f < G.frd.steps[G.step].nfields; f++) *uii_fnode_state(G.frd.steps[G.step].fields[f].name, false) = 0;
    snprintf(G.fields_open, sizeof G.fields_open, "REBAR");
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static void rebar_usual(struct nk_context* ctx) { G.rebar_fcd = 20.f; G.rebar_fyd = 435.f; G.rebar_cover = 40.f; app_rebar_changed(); }
static bool rebar_cover_up(struct nk_context* ctx) { return G.rebar_cover > 40.f; }
/* measurements: armed from the probe, the menu or their window; picked by clicks */
static void open_measure(struct nk_context* ctx) { G.show_measure = true; }
static bool measure_shown(struct nk_context* ctx) { return G.show_measure && G.insp_tab == CV_TAB_MEASURE && win_of(ctx, "Inspector"); }
static void meas_clear(struct nk_context* ctx) { app_measure_cancel(); app_measure_clear(); G.meas_show = CV_MSHOW_BOTH; }
static void meas_turn(struct nk_context* ctx) { G.cam.yaw += 0.7f; G.cam.pitch += 0.3f; }   /* the next click on the same pixel hits another node */
static bool meas_dist_armed(struct nk_context* ctx) { return app_measure_armed() == CV_MEAS_DIST + 1 && strstr(app_measure_prompt(), "(2 of 2"); }
static bool meas_dist_made(struct nk_context* ctx) {
    int k; uint32_t id[3];
    return !app_measure_armed() && app_measure_count() == 1 && app_measure_get(0, &k, id) && k == CV_MEAS_DIST && id[0] != id[1];
}
static bool meas_circle_armed(struct nk_context* ctx) { return app_measure_armed() == CV_MEAS_CIRCLE + 1 && strstr(app_measure_prompt(), "(2 of 3") && !G.menu_on; }
static bool meas_angle_armed(struct nk_context* ctx) { return app_measure_armed() == CV_MEAS_ANGLE + 1 && strstr(app_measure_prompt(), "(1 of 3"); }
static void meas_cancel(struct nk_context* ctx) { app_pick_cancel(); }      /* as Esc */
static bool meas_not_armed(struct nk_context* ctx) { return !app_measure_armed(); }
/* the pick row: a face, then the same click's edge with the node (two kinds), the element alone; the status bar says which */
static bool readout_is(const char* start) { char t[200]; uii_probe_readout(t, sizeof t); return !strncmp(t, start, strlen(start)); }
static bool face_picked(struct nk_context* ctx) { uint32_t nd[8]; return app_pk(CV_PK_FACE) && app_pick_nodes_of(CV_PK_FACE, nd) >= 3 && readout_is("face S"); }
static bool edge_picked(struct nk_context* ctx) {
    uint32_t nd[8];
    return G.pick_kinds == (CV_PK_DEFAULT | 1 << CV_PK_EDGE) && app_pick_nodes_of(CV_PK_EDGE, nd) >= 2 && readout_is("edge ");
}
static bool elem_picked(struct nk_context* ctx) { return G.pick_kinds == 1 << CV_PK_ELEM && G.probe_on && readout_is("element "); }
static bool node_kind(struct nk_context* ctx) { uint32_t nd[8]; return G.pick_kinds == CV_PK_DEFAULT && !app_pick_nodes(nd) && readout_is("node "); }
/* the probe's tag: shown, off and on by its box, dragged without turning the view */
static bool tag_shown(struct nk_context* ctx) { return G.probe_tag && app_probe_tag_shown(NULL); }
static bool tag_hidden(struct nk_context* ctx) { return !G.probe_tag && !app_probe_tag_shown(NULL); }
static void tag_reset(struct nk_context* ctx) { G.probe_tag_off[0] = G.probe_tag_off[1] = 0; }
static void at_tag(struct nk_context* ctx) { float r[4]; if (app_probe_tag_shown(r)) move_to(r[0] + r[2] / 2, r[1] + r[3] / 2); }
/* the node group's "on tag" box, at its row's right end; the tag's height before */
static float tag_h0;
static void at_node_on_tag(struct nk_context* ctx) {
    const mark* m = find_mark("Inspector", "#grp node");
    float r[4];
    tag_h0 = app_probe_tag_shown(r) ? r[3] : 0;
    if (m) move_to(m->r.x + m->r.w - 40 * ui_scale(), m->r.y + m->r.h / 2);
}
static float tag_h(void) { float r[4]; return app_probe_tag_shown(r) ? r[3] : 0; }
static bool tag_node_on(struct nk_context* ctx) { return (G.tag_groups >> CV_TAG_NODE & 1) && tag_h() > tag_h0 + 20; }
static bool tag_node_off(struct nk_context* ctx) { return !(G.tag_groups >> CV_TAG_NODE & 1) && tag_h() < tag_h0 - 20; }
static bool tag_dragged(struct nk_context* ctx) {
    float s = ui_scale();
    return tag_shown(ctx) && fabsf(G.probe_tag_off[0] * s - 60) < 2 && fabsf(G.probe_tag_off[1] * s + 40) < 2 && !turned(ctx) && !app_label_dragging();
}
static bool measure_left(struct nk_context* ctx) { return !app_measure_armed() && !G.show_measure && G.insp_tab == CV_TAB_INSPECT; }
/* the Inspect tab's selection rows: the probe on its min, the box kept; isolate */
static bool at_sel_min(struct nk_context* ctx) {
    return G.probe_on && G.boxq.on && (G.boxq.elem ? G.probe.elem : G.probe.node) == G.boxq.min_at;
}
static bool sel_isolated(struct nk_context* ctx) {
    uint32_t n = 0;
    for (uint32_t e = 0; G.hide && e < G.frd.n_elems; e++) n += !G.hide[e];
    return G.hide && sel_was > 0 && n == sel_was;
}
static bool meas_shows_def(struct nk_context* ctx) { return G.meas_show != CV_MSHOW_BOTH; }
static bool meas_none(struct nk_context* ctx) { return app_measure_count() == 0; }
static bool meas_labelled(struct nk_context* ctx) { return app_measure_count() == 1 && !G.label_kinds; }
/* the CSV beside the model: a header and a row per state of the one measurement */
static bool meas_csv_saved(struct nk_context* ctx) {
    char path[1100];
    snprintf(path, sizeof path, "%s", G.path);
    char* dot = strrchr(path, '.');
    if (dot) *dot = 0;
    strncat(path, "_measurements.csv", sizeof path - strlen(path) - 1);
    FILE* f = cv_fopen(path, "r");
    if (!f) return false;
    int lines = 0, c;
    while ((c = fgetc(f)) != EOF) lines += c == '\n';
    fclose(f);
    cv_remove(path);
    return lines == 3;
}
static void meas_add_ids(struct nk_context* ctx) {
    uint32_t id[3] = { G.frd.node_id[0], G.frd.node_id[G.frd.n_nodes - 1], 0 };
    meas_clear(ctx); app_measure_add(CV_MEAS_DIST, id);
}
/* imported geometry: a tetrahedron written under build/, listed, Groups > Imported geometry in sight */
static void stl_add(struct nk_context* ctx) {
    static const float t[36] = { 0, 0, 0, 0, 60, 0, 60, 0, 0,  0, 0, 0, 60, 0, 0, 0, 0, 60,
                                 0, 0, 0, 0, 0, 60, 0, 60, 0,  60, 0, 0, 0, 60, 0, 0, 0, 60 };
    cv_stl_write("build/ui-test/tet.stl", t, 4);
    app_stl_clear();
    app_stl_add("build/ui-test/tet.stl");
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_GROUPS || k == CV_TREE_IMPORT;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static cv_stl_layer stl_l(void) { cv_stl_layer l = { 0 }; app_stl_get(0, &l); return l; }
static bool stl_listed(struct nk_context* ctx) { return app_stl_count() == 1 && stl_l().visible; }
static bool stl_hidden(struct nk_context* ctx) { return app_stl_count() == 1 && !stl_l().visible; }
static void stl_faint(struct nk_context* ctx) { cv_stl_layer l = stl_l(); l.alpha = 0.1f; app_stl_set(0, &l); }
static bool stl_more_opaque(struct nk_context* ctx) { return stl_l().alpha > 0.5f; }
static bool stl_scaled(struct nk_context* ctx) { return stl_l().scale > 1.5f && !popup_open(ctx, "Scene"); }
static bool stl_gone(struct nk_context* ctx) { return app_stl_count() == 0; }
/* Import STL... (#23): with no system dialog the built-in browser opens, for an STL;
   in the model's folder it lists tet.stl and not the model's own files */
static void stl_tree_open(struct nk_context* ctx) {
    app_stl_clear();
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_GROUPS || k == CV_TREE_IMPORT;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static bool browser_for_compare(struct nk_context* ctx) {
    return G.browser_open && G.dlg_kind == CV_DLG_COMPARE && !G.dlg_running && win_of(ctx, "Open file");
}
static bool browser_for_stl(struct nk_context* ctx) {
    return G.browser_open && G.dlg_kind == CV_DLG_STL && !G.dlg_running && win_of(ctx, "Open file");
}
static void browse_model_dir(struct nk_context* ctx) {
    static const float t[36] = { 0, 0, 0, 0, 60, 0, 60, 0, 0,  0, 0, 0, 60, 0, 0, 0, 0, 60,
                                 0, 0, 0, 0, 0, 60, 0, 60, 0,  60, 0, 0, 0, 60, 0, 0, 0, 60 };
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", G.path);
    char* s = cv_last_sep(dir);
    if (s) *s = 0;
    char stl[1100];
    snprintf(stl, sizeof stl, "%s%ctet.stl", dir, cv_path_sep());
    cv_stl_write(stl, t, 4);
    if (!cv_abs_path(dir, G.browse_dir, sizeof G.browse_dir)) snprintf(G.browse_dir, sizeof G.browse_dir, "%s", dir);
}
static bool browser_lists_stl_only(struct nk_context* ctx) {
    return find_mark("Open file", "#file tet.stl") && !find_mark("Open file", "#file showcase.frd") && !find_mark("Open file", "#file showcase.inp");
}
static bool stl_picked(struct nk_context* ctx) {
    return !G.browser_open && G.dlg_kind == CV_DLG_MODEL && app_stl_count() == 1 && !strcmp(app_stl_name(0), "tet.stl");
}
/* the pin of the showcase as imported geometry, the whole model in sight: a pixel on
   the pin where the model is not, so that only the layer can answer there */
static float pin_x, pin_y;
static void pin_layer(struct nk_context* ctx) {
    app_stl_clear();
    app_stl_add("samples/showcase/pin.stl");
    app_view(CV_VIEW_ISO);
    pin_x = pin_y = -1;
    float best = 1e30f;
    for (int j = 1; j < 40; j++) for (int i = 1; i < 40; i++) {
        float px = G.vp_x + G.vp_w * i / 40.f, py = G.vp_y + G.vp_h * j / 40.f, o[3], d[3];
        cv_pick pk;
        if (app_pick(px, py, &pk, o, d)) continue;
        float t = app_stl_ray(o, d, NULL), d2 = (i - 20.f) * (i - 20.f) + (j - 20.f) * (j - 20.f);
        if (t < INFINITY && d2 < best) { best = d2; pin_x = px; pin_y = py; }
    }
}
static bool in_pin(v3 p) {
    return p.x > -32.5f && p.x < 32.5f && p.y > -32.5f && p.y < 75.5f && p.z > -24.5f && p.z < 19.5f;   /* pin.stl's box */
}
static bool pin_under_cursor(struct nk_context* ctx) {
    v3 p; bool on = false;
    return pin_x >= 0 && app_cursor_point(pin_x, pin_y, &p, &on) && on && in_pin(p);
}
static bool pin_centred(struct nk_context* ctx) {
    return pin_x >= 0 && app_center_at(pin_x, pin_y) && in_pin(G.cam.target);
}
static void at_pin(struct nk_context* ctx) { if (pin_x >= 0) move_to(pin_x, pin_y); }
static bool pin_menu(struct nk_context* ctx) { return G.menu_on && G.menu_stl == 0 && win_of(ctx, "Menu"); }
static void pin_hide(struct nk_context* ctx) {
    cv_stl_layer l; app_stl_get(0, &l); l.visible = false; app_stl_set(0, &l); G.menu_on = false;
}
static bool pin_hidden_misses(struct nk_context* ctx) {
    v3 p; bool on = true;
    return app_cursor_point(pin_x, pin_y, &p, &on) && !on;    /* hidden: the ray goes through it */
}
static void pin_clear(struct nk_context* ctx) { app_stl_clear(); G.menu_on = false; app_view(CV_VIEW_ISO); }
/* files dropped together (app_open_files): the model first, the STL then joins it */
static void drop_model_and_pin(struct nk_context* ctx) {
    static char model[1024];
    snprintf(model, sizeof model, "%s", G.path);
    const char* p[2] = { "samples/showcase/pin.stl", model };
    app_stl_clear();
    app_open_files(p, 2);
}
static bool pin_joined(struct nk_context* ctx) {
    return G.loaded && !G.stl_model && G.frd.n_steps > 0 && app_stl_count() == 1 && !strcmp(app_stl_name(0), "pin.stl");
}
/* Groups alone open, the sidebar at its top: the element sets in sight */
static int groups_tree[CV_TREE_N];
static void groups_open(struct nk_context* ctx) {
    memcpy(groups_tree, G.tree, sizeof groups_tree);
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_GROUPS;
    tab_by_trees();
    struct nk_window* w = win_of(ctx, "Scene");
    if (w) w->scrollbar.y = 0;
}
static void groups_close(struct nk_context* ctx) { memcpy(G.tree, groups_tree, sizeof groups_tree); }
/* #26: a field chosen takes the faces from a colouring by groups */
static void faces_by_material(struct nk_context* ctx) {
    app_select("STRESS", CV_COMP_MISES); app_set_faces_mode(FM_MAT);
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_FIELDS;
    tab_by_trees();
    for (int f = 0; f < G.frd.steps[G.step].nfields; f++) *uii_fnode_state(G.frd.steps[G.step].fields[f].name, false) = 0;
    *uii_fnode_state("STRESS", true) = 1; *uii_fnode_state("STRESS/options", false) = 0; *uii_fnode_state("DISP", false) = 1;
    struct nk_window* w = win_of(ctx, "Scene"); if (w) w->scrollbar.y = 0;
}
static void faces_by_group(struct nk_context* ctx) { app_select("STRESS", CV_COMP_MISES); app_set_faces_mode(FM_GRP); }
static bool faces_field(struct nk_context* ctx) { return G.faces_mode == FM_FIELD && G.has_field; }
static bool faces_field_disp(struct nk_context* ctx) { return faces_field(ctx) && G.field_src == 0 && !strcmp(G.field_name, "DISP"); }
static bool faces_field_mises(struct nk_context* ctx) { return faces_field(ctx) && G.field_src == 0 && G.comp == CV_COMP_MISES; }
static bool faces_field_mesh(struct nk_context* ctx) { return faces_field(ctx) && G.field_src == 4 && G.mesh_q == CV_MQ_ASPECT; }
static bool faces_still_material(struct nk_context* ctx) { return G.faces_mode == FM_MAT; }
/* faces by element set (#30): the showcase's EHOLE and EALL, each its colour in the legend */
static bool faces_by_set(struct nk_context* ctx) {
    const uint16_t* of; const float* rgb; int n; char a[96], b[96];
    return G.faces_mode == FM_ESET && app_face_classes(&of, &n, &rgb) && n >= 2 && app_face_class_label(0, a, sizeof a)
           && app_face_class_label(1, b, sizeof b) && (rgb[0] != rgb[3] || rgb[1] != rgb[4]) && win_of(ctx, "Legend");
}
static void faces_end(struct nk_context* ctx) { G.show_mesh = false; app_select("STRESS", CV_COMP_MISES); app_set_faces_mode(FM_FIELD); sections_open(ctx); }
static bool set_hidden(struct nk_context* ctx) { return deck_any_elset_hidden() && G.vis && !app_busy(); }
static bool sets_shown(struct nk_context* ctx) { return !deck_any_elset_hidden(); }
/* visibility: every filter composes, the panel shows it, Show all undoes it */
static uint32_t n_vis(void) { uint32_t n = 0; for (uint32_t e = 0; G.vis && e < G.frd.n_elems; e++) n += G.vis[e] != 0; return n; }
static bool type_hidden(struct nk_context* ctx) { return !G.groups.axis[CV_AXIS_TYPE].on[0] && !app_busy() && n_vis() == 0; }
static bool type_shown(struct nk_context* ctx) { return G.groups.axis[CV_AXIS_TYPE].on[0] && !app_busy() && n_vis() == G.frd.n_elems; }
static int n_only(void) {
    const cv_inp* d = deck_get(); int n = 0;
    for (int i = 0; d && i < d->nsets; i++) n += d->sets[i].is_elem && deck_set_flags()[i];
    return n;
}
static bool one_only(struct nk_context* ctx) { return n_only() == 1 && !G.hide && !G.menu_on && !app_busy(); }
static bool nothing_hidden(struct nk_context* ctx) {
    return !app_any_hidden() && !app_busy() && n_vis() == G.frd.n_elems && !G.menu_on;
}
/* one of each: a set hidden, a set 'only', an element by hand, the element type */
static void hide_every_way(struct nk_context* ctx) {
    const cv_inp* d = deck_get();
    for (int i = 0, k = 0; d && i < d->nsets; i++) if (d->sets[i].is_elem) { if (k++ == 0) deck_set_flags()[i] = true; else deck_set_hidden_flags()[i] = true; }
    uint32_t e = 0;
    app_hide_elems(&e, 1);
    G.groups.axis[CV_AXIS_TYPE].on[0] = false;
    app_groups_changed();
}
static void labels_probe_only(struct nk_context* ctx) {
    G.label_kinds = 1 << CV_LABEL_NODE; G.label_probe_only = true; G.label_sel_only = false; app_label_changed();
    labels_tree_open(ctx);
}
static bool labels_on_selection(struct nk_context* ctx) { return G.label_sel_only && !G.label_probe_only; }
static bool labels_everywhere(struct nk_context* ctx) { return !G.label_sel_only && !G.label_probe_only; }
/* a linearization line between two nodes of the model, its Path window open */
static void lin_open(struct nk_context* ctx) {
    app_scl_clear();
    G.path_lin = true; G.path_surface = false;
    app_path_start(0); app_path_end(G.frd.n_nodes / 2);
}
static bool lin_kept(struct nk_context* ctx) { return G.scl_n == 1 && app_scl_current() == 0; }
static void lin_other(struct nk_context* ctx) { app_path_start(0); app_path_end(G.frd.n_nodes / 3); }
static bool lin_other_shown(struct nk_context* ctx) { return G.path_n && app_scl_current() < 0; }
static bool lin_list_open(struct nk_context* ctx) { return popup_open(ctx, "Path"); }
static bool lin_back(struct nk_context* ctx) { return G.path_n && G.path_open && app_scl_current() == 0; }
static bool lin_forgotten(struct nk_context* ctx) { return G.scl_n == 0 && G.path_n; }
static void lin_close(struct nk_context* ctx) { app_path_clear(); app_scl_clear(); }
/* View > File alone open, the model's .ccxview written */
static int file_tree[CV_TREE_N];
static void file_open(struct nk_context* ctx) {
    memcpy(file_tree, G.tree, sizeof file_tree);
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_VIEW || k == CV_TREE_FILE;
    G.panel_tab = CV_PTAB_EXPORT;
    struct nk_window* w = win_of(ctx, "Scene");
    if (w) w->scrollbar.y = 0;
    app_sidecar_save();
}
static void file_close(struct nk_context* ctx) { memcpy(G.tree, file_tree, sizeof file_tree); }
static bool sidecar_gone(struct nk_context* ctx) {
    char p[1100];
    return app_sidecar_path(p, sizeof p) && cv_file_size(p) == 0 && G.loaded && !app_busy();
}
static bool tip_cmap(struct nk_context* ctx) { return !strncmp(uii_tip_shown(), "Colour map", 10); }
static bool tip_none(struct nk_context* ctx) { return !uii_tip_shown()[0]; }

#define TIP_CMAP    "Colour map for the field"
#define TIP_BANDS   "Contour bands"
#define TIP_DEFORM  "Draw the shape displaced"
#define TIP_TRUE    "True scale: the displacement as computed"
#define TIP_BOX     "Drag a box in the view next"
#define TIP_MARKERS "Balls at the field's minimum"
#define TIP_EDGES   "Edges of the exterior faces"
#define TIP_UNITS   "Input units (what the model was built in) and"
#define TIP_FLYCLIP "What lies just in front of the eye"
#define TIP_FLYDEPTH "How far ahead of the eye the cut lies"

#define CASE(name)          { OP_CASE, name }
#define AT_TIP(win, text)   { OP_AT_TIP, win, text }
/* the same, and the next step (a click) in that very frame: the mouse was not seen
   hovering there first, as after a fast move */
#define JUMP_TIP(win, text) { OP_AT_TIP, win, text, .n = 1 }
/* at a fraction fx across the widget: the arrows at a property's ends */
#define AT_TIP_X(win, text, fx) { OP_AT_TIP, win, text, fx }
#define AT_WIN(win, fx, fy) { OP_AT_WIN, win, NULL, fx, fy }
#define AT_POPUP(win, fx, fy) { OP_AT_POPUP, win, NULL, fx, fy }
#define AT_CLOSE(win)       { OP_AT_CLOSE, win }
#define AT_TITLE(win)       { OP_AT_TITLE, win }
#define AT_VIEW(fx, fy)     { OP_AT_VIEW, NULL, NULL, fx, fy }
#define AT_MODEL            { OP_AT_MODEL }
#define CLICK               { OP_CLICK }
#define RCLICK              { OP_CLICK, .n = 1 }
#define PRESS               { OP_PRESS }
#define RELEASE             { OP_RELEASE }
#define RPRESS              { OP_PRESS, .n = 1 }
#define RRELEASE            { OP_RELEASE, .n = 1 }
#define WHEEL(turns)        { OP_WHEEL, .y = turns }
#define TYPE(text)          { OP_TYPE, NULL, text }     /* characters, as typed: to the active text box */
#define WAIT(frames)        { OP_WAIT, .n = frames }
#define DO(f)               { OP_DO, .fn = f }
#define EXPECT(f, what)     { OP_EXPECT, NULL, what, .ok = f }

/* the panels still answer: a tick box in the toolbar and one in the sidebar toggle,
   a list in the toolbar opens and closes */
#define PANELS_ANSWER \
    DO(tab_model), WAIT(2), DO(snapshot), JUMP_TIP("Toolbar", TIP_DEFORM), CLICK, EXPECT(deform_toggled, "the Deform box toggles"), \
    JUMP_TIP("Scene", TIP_MARKERS), CLICK, EXPECT(markers_toggled, "the Min / max box toggles"), \
    AT_TIP("Toolbar", TIP_CMAP), CLICK, EXPECT(toolbar_popup, "the colour map list opens"), \
    AT_VIEW(0.5f, 0.6f), CLICK, EXPECT(toolbar_no_popup, "a click outside closes the list")
/* a window opened, closed by its close button, and the panels after it */
#define CLOSED_THEN_PANELS(win, open, gone) \
    CASE(win ": closed by its button, the panels still answer"), \
    DO(open), WAIT(3), AT_TITLE(win), CLICK, AT_CLOSE(win), CLICK, WAIT(2), EXPECT(gone, win " is closed"), \
    PANELS_ANSWER

/* the feature search: Ctrl+K and Esc as keys, a query typed into the box, a result's control, pin and jump */
static void send_key(int code, uint32_t mods) {
    sapp_event ev = { .type = SAPP_EVENTTYPE_KEY_DOWN, .frame_count = T.frame, .key_code = (sapp_keycode)code, .modifiers = mods,
                      .mouse_x = T.mx, .mouse_y = T.my, .window_width = sapp_width(), .window_height = sapp_height(),
                      .framebuffer_width = sapp_width(), .framebuffer_height = sapp_height() };
    T.send(&ev);
    ev.type = SAPP_EVENTTYPE_KEY_UP;
    T.send(&ev);
}
static void key_ctrl_k(struct nk_context* ctx) { send_key(SAPP_KEYCODE_K, SAPP_MODIFIER_CTRL); }
static void key_esc(struct nk_context* ctx) { send_key(SAPP_KEYCODE_ESCAPE, 0); }
static bool search_focused(struct nk_context* ctx) { return ui_search_focused(); }
static bool search_idle(struct nk_context* ctx) { return !ui_search_focused() && !ui_search_first(); }
static bool first_is(const char* id) { const char* f = ui_search_first(); return f && !strcmp(f, id); }
static bool first_shadow(struct nk_context* ctx) { return first_is("look_shadow"); }
static bool first_clip(struct nk_context* ctx) { return first_is("clip_on"); }
static bool shadow_toggled(struct nk_context* ctx) { return G.look_shadow != was.markers; }
static void shadow_remember(struct nk_context* ctx) { was.markers = G.look_shadow; G.toolbar_pins[0] = 0; }
static bool shadow_pinned(struct nk_context* ctx) { return cv_cmd_pinned("look_shadow"); }
static bool shadow_unpinned(struct nk_context* ctx) { return !cv_cmd_pinned("look_shadow"); }
static void shadow_restore(struct nk_context* ctx) { G.look_shadow = was.markers; G.toolbar_pins[0] = 0; G.cmd_recent[0] = 0; }
/* the panel box's cases run with the palette off: Ctrl+K is the box then, as before it */
static void search_clean(struct nk_context* ctx) { G.tree[CV_TREE_RENDER] = G.tree[CV_TREE_CLIP] = 0; G.tree[CV_TREE_VIEW] = 0; G.cmd_recent[0] = 0; G.ui_palette = false; }
/* the command palette */
static void pal_clean(struct nk_context* ctx) { search_clean(ctx); G.ui_palette = true; ui_palette_close(); }
static void pal_off(struct nk_context* ctx) { G.ui_palette = false; }
static void key_down(struct nk_context* ctx) { send_key(SAPP_KEYCODE_DOWN, 0); }
static void key_up(struct nk_context* ctx) { send_key(SAPP_KEYCODE_UP, 0); }
static void key_ctrl_enter(struct nk_context* ctx) { send_key(SAPP_KEYCODE_ENTER, SAPP_MODIFIER_CTRL); }
static void key_alt_enter(struct nk_context* ctx) { send_key(SAPP_KEYCODE_ENTER, SAPP_MODIFIER_ALT); }
/* modern widgets (ui_modern.c): switches, segments, chips, sliders with the value inside */
static void modern_on(struct nk_context* ctx) { G.ui_modern = true; T.mods = 0; }
static void modern_off(struct nk_context* ctx) { G.ui_modern = false; }
static bool modern_is_on(struct nk_context* ctx) { return G.ui_modern; }
static bool modern_is_off(struct nk_context* ctx) { return !G.ui_modern; }
static void mods_ctrl(struct nk_context* ctx) { T.mods = SAPP_MODIFIER_CTRL; }
static void mods_none(struct nk_context* ctx) { T.mods = 0; }
static void key_enter(struct nk_context* ctx) { send_key(SAPP_KEYCODE_ENTER, 0); }
static bool look_flat_is(struct nk_context* ctx) { return !G.shading && !popup_open(ctx, "Scene"); }
static void exposure_low(struct nk_context* ctx) { G.look_exposure = 0.6f; }
static bool exposure_dragged(struct nk_context* ctx) { return G.look_exposure > 1.5f && G.look_exposure <= 2.f; }
static bool exposure_typed(struct nk_context* ctx) { return fabsf(G.look_exposure - 1.25f) < 0.001f; }
static void exposure_one(struct nk_context* ctx) { G.look_exposure = 1.f; }
static void layers_open(struct nk_context* ctx) {
    for (int k = 0; k < CV_TREE_N; k++) G.tree[k] = k == CV_TREE_LAYERS;
    tab_by_trees();
    struct nk_window* w = nk_window_find(ctx, "Scene");
    if (w) w->scrollbar.y = 0;
}
static bool bc_off(struct nk_context* ctx) { return !G.show_bc; }
static bool bc_on(struct nk_context* ctx) { return G.show_bc; }
static bool pick_face_on(struct nk_context* ctx) { return G.pick_kinds & 1 << CV_PK_FACE; }
static bool pick_face_off(struct nk_context* ctx) { return !(G.pick_kinds & 1 << CV_PK_FACE); }
static void key_ctrl_shift_p(struct nk_context* ctx) { send_key(SAPP_KEYCODE_P, SAPP_MODIFIER_CTRL | SAPP_MODIFIER_SHIFT); }
static void key_f1(struct nk_context* ctx) { send_key(SAPP_KEYCODE_F1, 0); }
static bool pal_ready(struct nk_context* ctx) { return ui_palette_shown() && win_of(ctx, "Palette") && ui_palette_typing() && !ui_search_focused(); }
static bool pal_gone(struct nk_context* ctx) { return !ui_palette_shown() && !win_of(ctx, "Palette"); }
static bool pal_first_shadow(struct nk_context* ctx) { const char* id = ui_palette_sel_id(); return id && !strcmp(id, "look_shadow") && ui_palette_sel() == 0; }
static bool pal_second(struct nk_context* ctx) { return ui_palette_sel() == 1; }
static bool pal_last(struct nk_context* ctx) { return ui_palette_count() > 2 && ui_palette_sel() == ui_palette_count() - 1; }
static bool pal_toggled_closed(struct nk_context* ctx) { return shadow_toggled(ctx) && pal_gone(ctx); }
static bool pal_toggled_open(struct nk_context* ctx) { return shadow_toggled(ctx) && ui_palette_shown(); }
static bool pal_pinned(struct nk_context* ctx) { return cv_cmd_pinned("look_shadow") && ui_palette_shown(); }
static bool pal_box_instead(struct nk_context* ctx) { return ui_search_focused() && !ui_palette_shown(); }
static bool pal_setting_off(struct nk_context* ctx) { return !G.ui_palette; }
static void rail_off(struct nk_context* ctx) { G.ui_rail = false; }
static void picker_off(struct nk_context* ctx) { G.ui_field_picker = false; }
static bool rail_shown(struct nk_context* ctx) { return G.ui_rail && win_of(ctx, "Rail") && !find_mark("Scene", "Model: what is drawn"); }
static bool rail_gone(struct nk_context* ctx) { return !G.ui_rail && !win_of(ctx, "Rail") && find_mark("Scene", "Model: what is drawn"); }
static bool picker_gone(struct nk_context* ctx) { return !G.ui_field_picker && find_mark("Toolbar", "The result field shown") && find_mark("Toolbar", "The component or invariant"); }
static bool picker_shown(struct nk_context* ctx) { return G.ui_field_picker && find_mark("Toolbar", "The field and component shown") && !find_mark("Toolbar", "The component or invariant"); }
static bool rail_collapsed(struct nk_context* ctx) { return !G.scene_on && !win_of(ctx, "Scene") && G.vp_x == rail_edge() && G.panel_tab == CV_PTAB_RESULTS; }
static bool rail_open_results(struct nk_context* ctx) { return G.scene_on && win_of(ctx, "Scene") && G.panel_tab == CV_PTAB_RESULTS; }
static void key_ctrl_4(struct nk_context* ctx) { send_key(SAPP_KEYCODE_4, SAPP_MODIFIER_CTRL); }
static void key_ctrl_2(struct nk_context* ctx) { send_key(SAPP_KEYCODE_2, SAPP_MODIFIER_CTRL); }
static bool picked_mises(struct nk_context* ctx) { return G.field_src == 0 && !strcmp(G.field_name, "STRESS") && G.comp == CV_COMP_MISES && !popup_open(ctx, "Toolbar"); }
static bool picked_s1(struct nk_context* ctx) { return G.field_src == 0 && !strcmp(G.field_name, "STRESS") && (G.comp == CV_COMP_P1 || G.comp == CV_COMP_P1_XZ) && !popup_open(ctx, "Toolbar"); }
static bool picked_s3(struct nk_context* ctx) { return G.field_src == 0 && !strcmp(G.field_name, "STRESS") && (G.comp == CV_COMP_P3 || G.comp == CV_COMP_P3_XZ) && !popup_open(ctx, "Toolbar"); }
static int was_mq;
static bool picked_mesh(struct nk_context* ctx) { was_mq = G.mesh_q; return G.field_src == 4 && G.mesh_q == CV_MQ_ASPECT && !popup_open(ctx, "Toolbar"); }
static bool picked_fail_rf(struct nk_context* ctx) { return G.field_src == 3 && G.fail_out == CV_FO_RF && !popup_open(ctx, "Toolbar"); }
static bool picked_calc(struct nk_context* ctx) { return G.field_src == 2 && !strcmp(G.calc_expr, "S1 - S3") && !popup_open(ctx, "Toolbar"); }
static bool found_aspect(struct nk_context* ctx) { return popup_open(ctx, "Toolbar") && find_mark("Toolbar", "#fpick hit Mesh quality aspect ratio"); }
static bool mesh_stepped(struct nk_context* ctx) { return G.field_src == 4 && G.mesh_q != was_mq; }
static bool picker_list(struct nk_context* ctx) { return popup_open(ctx, "Toolbar") && find_mark("Toolbar", "#fpick field STRESS"); }
static bool pal_setting_on(struct nk_context* ctx) { return G.ui_palette; }
static bool jumped_render(struct nk_context* ctx) { return G.panel_tab == CV_PTAB_RENDER && !ui_search_first() && !ui_search_focused(); }
static bool jumped_clip(struct nk_context* ctx) { return G.tree[CV_TREE_CLIP] == 1 && G.panel_tab == CV_PTAB_VIEW; }
static bool recent_shadow(struct nk_context* ctx) { const cv_cmd* c[2]; return cv_cmd_recent(c, 2) >= 1 && !strcmp(c[0]->id, "look_shadow"); }
static bool shadow_unchanged(struct nk_context* ctx) { return G.look_shadow == was.markers; }
static bool tb_is(const char* l) { return !strcmp(cv_toolbar(), l); }
static void tb_default(struct nk_context* ctx) { cv_toolbar_set(CV_TB_DEFAULT); G.tbar_edit = false; }
static void tb_pin_shadow(struct nk_context* ctx) { cv_cmd_pin("look_shadow", true); }
/* the floating cards' gaps leave the 1400 px bar no room for one more pin: docked for those cases */
static void tb_dock(struct nk_context* ctx) { G.ui_float = false; }
static void tb_undock(struct nk_context* ctx) { G.ui_float = true; }
/* room for one more pin whatever the cells' widths */
static void tb_short(struct nk_context* ctx) { cv_toolbar_set("tb:fit,tb:view"); G.tbar_edit = false; }
static void tb_three(struct nk_context* ctx) { cv_toolbar_set("tb:deform,tb:fit,tb:select"); }
static void tb_long(struct nk_context* ctx) {
    cv_toolbar_set("tb:deform,tb:dscale,tb:dauto,tb:d11,tb:animate,tb:animmode,tb:animsec,tb:fit,tb:select,tb:symbols,tb:cmap,tb:bands,"
                   "tb:view,tb:ortho,tb:labels,tb:render,tb:rmenu,tb:deform,tb:dscale,tb:animsec");
}
static bool tb_reset_done(struct nk_context* ctx) { return !G.toolbar_pins[0] && !cv_cmd_pinned("look_shadow"); }
static bool tb_swapped(struct nk_context* ctx) { return tb_is("tb:fit,tb:deform,tb:select"); }
static bool tb_edit_open(struct nk_context* ctx) { return G.tbar_edit && win_of(ctx, "Customize toolbar"); }
static bool tb_edit_closed(struct nk_context* ctx) { return !G.tbar_edit; }
static void tb_empty(struct nk_context* ctx) { cv_toolbar_set(""); G.tbar_edit = false; }
static bool tab_is_model(struct nk_context* ctx) { return G.panel_tab == CV_PTAB_MODEL; }
static bool tab_is_results(struct nk_context* ctx) { return G.panel_tab == CV_PTAB_RESULTS && find_mark("Scene", "#comp"); }
static bool tab_is_view(struct nk_context* ctx) { return G.panel_tab == CV_PTAB_VIEW && find_mark("Scene", "Parallel") == NULL; }
static bool tab_is_render(struct nk_context* ctx) { return G.panel_tab == CV_PTAB_RENDER; }
static bool tab_is_export(struct nk_context* ctx) { return G.panel_tab == CV_PTAB_EXPORT; }
static bool cmds_ok(struct nk_context* ctx) { return cv_cmds_check(stderr) == 0; }

static const step script[] = {
    CASE("search: the feature table has unique ids, labels, help and locations"),
    EXPECT(cmds_ok, "no problem in the table"),

    CASE("search: Ctrl+K focuses the box, Esc leaves it"),
    DO(search_clean), DO(key_ctrl_k), WAIT(4), EXPECT(search_focused, "the box has the keyboard"),
    DO(key_esc), WAIT(4), EXPECT(search_idle, "Esc closes it"),

    CASE("search: a query finds the feature, its checkbox acts, the pin records, the path jumps"),
    DO(rail_off), DO(tb_dock), DO(search_clean),   /* rail off: at 1400 px the bar keeps its first row whole */
    DO(shadow_remember), DO(tb_short), DO(key_ctrl_k), WAIT(3), TYPE("shadow"), WAIT(3), EXPECT(first_shadow, "Shadows is the first result"),
    AT_TIP("Scene", "The key light's shadows"), CLICK, WAIT(2), EXPECT(shadow_toggled, "its checkbox changes the setting"),
    AT_TIP("Scene", "Pin to the top bar"), CLICK, WAIT(2), EXPECT(shadow_pinned, "the pin is recorded"),
    AT_TIP("Toolbar", "The key light's shadows"), CLICK, WAIT(2), EXPECT(shadow_unchanged, "the pinned item is on the bar and acts"),
    AT_TIP("Scene", "Pin to the top bar"), CLICK, WAIT(2), EXPECT(shadow_unpinned, "and removed again"),
    AT_TIP("Scene", "Go to this in the panel"), CLICK, WAIT(3), EXPECT(jumped_render, "Rendering opens, the query is gone"),
    DO(shadow_restore), DO(tb_default), DO(tb_undock), DO(close_all), DO(sections_open), WAIT(3), PANELS_ANSWER,

    CASE("search: Enter goes to the first result"),
    DO(search_clean), DO(key_ctrl_k), WAIT(3), TYPE("clip plane"), WAIT(3), EXPECT(first_clip, "Clip plane is the first result"),
    TYPE("\n"), WAIT(4), EXPECT(jumped_clip, "View > Clip & crop opens"), DO(search_clean), DO(close_all), DO(sections_open), WAIT(3), PANELS_ANSWER,

    CASE("search: a control used in the search box is listed as recent"),
    DO(search_clean), DO(shadow_remember), DO(key_ctrl_k), WAIT(3), TYPE("shadow"), WAIT(3),
    AT_TIP("Scene", "The key light's shadows"), CLICK, WAIT(2), DO(key_esc), WAIT(3), DO(key_ctrl_k), WAIT(3),
    EXPECT(recent_shadow, "it heads the recent list"), AT_TIP("Scene", "The key light's shadows"), CLICK, WAIT(2), EXPECT(shadow_unchanged, "the recent row's control acts too"),
    DO(key_esc), WAIT(3), DO(shadow_restore), DO(search_clean), WAIT(2), PANELS_ANSWER,

    CASE("palette: Ctrl+K opens it with the cursor in its box, Esc closes it; Ctrl+Shift+P and F1 open it too"),
    DO(pal_clean), WAIT(2), DO(key_ctrl_k), WAIT(4), EXPECT(pal_ready, "the palette is up, its box has the keyboard"),
    DO(key_esc), WAIT(3), EXPECT(pal_gone, "Esc closes it"),
    DO(key_ctrl_shift_p), WAIT(4), EXPECT(pal_ready, "Ctrl+Shift+P opens it"), DO(key_esc), WAIT(3), EXPECT(pal_gone, "and Esc closes it"),
    DO(key_f1), WAIT(4), EXPECT(pal_ready, "F1 opens it"), DO(key_esc), WAIT(3), EXPECT(pal_gone, "and Esc closes it"),

    CASE("palette: typing filters, the arrows move and wrap, Enter flips a switch and closes"),
    DO(pal_clean), DO(shadow_remember), DO(key_ctrl_k), WAIT(4), TYPE("shad"), WAIT(3), EXPECT(pal_first_shadow, "Shadows is the first row, selected"),
    DO(key_down), WAIT(2), EXPECT(pal_second, "Down selects the second"), DO(key_up), WAIT(2), DO(key_up), WAIT(2), EXPECT(pal_last, "Up from the first wraps to the last"),
    DO(key_down), WAIT(2), EXPECT(pal_first_shadow, "Down from the last wraps to the first"),
    TYPE("\n"), WAIT(4), EXPECT(pal_toggled_closed, "Enter flips Shadows and closes"), DO(shadow_restore), WAIT(2),

    CASE("palette: Ctrl+Enter flips and stays, Alt+Enter pins, a click beside it closes it"),
    DO(tb_dock), DO(pal_clean), DO(shadow_remember), DO(key_ctrl_k), WAIT(4), TYPE("shadow"), WAIT(3),
    DO(key_ctrl_enter), WAIT(3), EXPECT(pal_toggled_open, "Ctrl+Enter flips it, the palette stays"),
    DO(key_alt_enter), WAIT(3), EXPECT(pal_pinned, "Alt+Enter pins it to the top bar"),
    DO(key_alt_enter), WAIT(3), EXPECT(shadow_unpinned, "and again unpins it"),
    AT_VIEW(0.5f, 0.95f), CLICK, WAIT(3), EXPECT(pal_gone, "a click in the view closes it"),
    DO(shadow_restore), DO(tb_undock), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("palette: the setting off gives Ctrl+K back to the panel's box; the Settings switch sets it"),
    DO(pal_clean), DO(pal_off), DO(key_ctrl_k), WAIT(4), EXPECT(pal_box_instead, "Ctrl+K focuses the panel's box, no palette"),
    DO(key_esc), WAIT(3), DO(key_f1), WAIT(4), EXPECT(pal_box_instead, "F1 focuses the panel's box too"), DO(key_esc), WAIT(3),
    DO(pal_clean), DO(settings_open), WAIT(3), AT_TIP("Settings", "Ctrl+K (or Ctrl+Shift+P) opens"), CLICK, WAIT(3),
    EXPECT(pal_setting_off, "the switch turns it off"), AT_TIP("Settings", "Ctrl+K (or Ctrl+Shift+P) opens"), CLICK, WAIT(3),
    EXPECT(pal_setting_on, "and on"), DO(settings_close), DO(search_clean), DO(pal_clean), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("toolbar: right-click an item: Remove takes it off, Reset toolbar restores the bar"),
    DO(rail_off), DO(tb_dock), DO(tb_short), DO(tb_pin_shadow), WAIT(3), AT_TIP("Toolbar", "The key light's shadows"), RCLICK, WAIT(3),
    AT_POPUP("Toolbar", 0.5f, 0.5f), CLICK, WAIT(3), EXPECT(shadow_unpinned, "Remove takes it off the bar"),
    DO(tb_pin_shadow), WAIT(3), AT_WIN("Toolbar", 0.9f, 0.25f), RCLICK, WAIT(3), AT_POPUP("Toolbar", 0.5f, 0.75f), CLICK, WAIT(3),
    EXPECT(tb_reset_done, "Reset toolbar restores the default"), DO(tb_undock), WAIT(2), PANELS_ANSWER,

    CASE("toolbar: Customize toolbar opens, moves an item down, closes"),
    DO(tb_three), WAIT(3), AT_WIN("Toolbar", 0.9f, 0.25f), RCLICK, WAIT(3), AT_POPUP("Toolbar", 0.5f, 0.25f), CLICK, WAIT(4),
    EXPECT(tb_edit_open, "the window opens"), AT_TIP("Customize toolbar", "Move down"), CLICK, WAIT(3), EXPECT(tb_swapped, "Deform moved below Fit"),
    AT_CLOSE("Customize toolbar"), CLICK, WAIT(3), EXPECT(tb_edit_closed, "the window closes"), DO(tb_default), WAIT(3), PANELS_ANSWER,

    CASE("toolbar: with every item removed a Customize button stays and opens the window"),
    DO(tb_empty), WAIT(3), AT_TIP("Toolbar", "The bar is empty"), CLICK, WAIT(4), EXPECT(tb_edit_open, "the button opens Customize toolbar"),
    AT_CLOSE("Customize toolbar"), CLICK, WAIT(3), EXPECT(tb_edit_closed, "the window closes"), DO(tb_default), WAIT(3), PANELS_ANSWER,

    CASE("panel tabs: each tab shows its sections, the gear opens and closes Settings"),
    AT_TIP(NULL, "Results: the fields"), CLICK, WAIT(3), EXPECT(tab_is_results, "Results shows Fields and Labels"),
    AT_TIP(NULL, "View: look from"), CLICK, WAIT(3), EXPECT(tab_is_view, "View shows the camera, not what moved to the top bar"),
    AT_TIP(NULL, "Render: the studio"), CLICK, WAIT(3), EXPECT(tab_is_render, "Render"),
    AT_TIP(NULL, "Export: pictures"), CLICK, WAIT(3), EXPECT(tab_is_export, "Export"),
    AT_TIP(NULL, "Model: what is drawn"), CLICK, WAIT(3), EXPECT(tab_is_model, "Model again"),
    AT_TIP(NULL, "Settings: the interface"), CLICK, WAIT(3), EXPECT(settings_win_shown, "the gear opens Settings"),
    AT_TIP(NULL, "Settings: the interface"), CLICK, WAIT(3), EXPECT(settings_win_gone, "the gear closes it"),
    PANELS_ANSWER,

    CASE("panel tabs, icon rail off: the text strip as before, each tab and the gear"),
    DO(rail_off), WAIT(3), EXPECT(rail_gone, "no rail, the strip in the panel"),
    AT_TIP(NULL, "Results: the fields"), CLICK, WAIT(3), EXPECT(tab_is_results, "Results shows Fields and Labels"),
    AT_TIP(NULL, "View: look from"), CLICK, WAIT(3), EXPECT(tab_is_view, "View shows the camera, not what moved to the top bar"),
    AT_TIP(NULL, "Render: the studio"), CLICK, WAIT(3), EXPECT(tab_is_render, "Render"),
    AT_TIP(NULL, "Export: pictures"), CLICK, WAIT(3), EXPECT(tab_is_export, "Export"),
    AT_TIP(NULL, "Model: what is drawn"), CLICK, WAIT(3), EXPECT(tab_is_model, "Model again"),
    AT_TIP(NULL, "Settings: the interface"), CLICK, WAIT(3), EXPECT(settings_win_shown, "the gear opens Settings"),
    AT_TIP(NULL, "Settings: the interface"), CLICK, WAIT(3), EXPECT(settings_win_gone, "the gear closes it"),
    PANELS_ANSWER,

    CASE("icon rail: the open tab's icon hides the panel, an icon opens it on its tab, Ctrl+N picks a tab"),
    EXPECT(rail_shown, "the rail is there, no strip in the panel"),
    AT_TIP("Rail", "Results: the fields"), CLICK, WAIT(3), EXPECT(rail_open_results, "Results opens"),
    AT_TIP("Rail", "Results: the fields"), CLICK, WAIT(3), EXPECT(rail_collapsed, "a click on the open tab hides the panel, the view takes its room"),
    AT_TIP("Rail", "Results: the fields"), CLICK, WAIT(3), EXPECT(rail_open_results, "and brings it back on Results"),
    DO(key_ctrl_4), WAIT(3), EXPECT(tab_is_render, "Ctrl+4: Render"), DO(key_ctrl_2), WAIT(3), EXPECT(tab_is_results, "Ctrl+2: Results"),
    DO(settings_open), WAIT(3), AT_TIP("Settings", "The left panel's tabs as icons"), CLICK, WAIT(3), EXPECT(rail_gone, "the switch turns the rail off"),
    AT_TIP("Settings", "The left panel's tabs as icons"), CLICK, WAIT(3), EXPECT(rail_shown, "and on"), DO(settings_close), WAIT(2), PANELS_ANSWER,

    CASE("field picker: fields and components side by side, a click picks; typed, a search; Enter; the wheel"),
    DO(first_field), WAIT(3), EXPECT(picker_shown, "one button for field and component"),
    AT_TIP("Toolbar", "The field and component shown"), CLICK, WAIT(3), EXPECT(picker_list, "the list opens with the fields"),
    AT_TIP("Toolbar", "#fpick field STRESS"), CLICK, WAIT(3), AT_TIP("Toolbar", "#fpick comp STRESS von Mises"), CLICK, WAIT(3),
    EXPECT(picked_mises, "a field, then its component: shown, the list closed"),
    AT_TIP("Toolbar", "The field and component shown"), CLICK, WAIT(3), TYPE("S1"), WAIT(3), AT_TIP("Toolbar", "#fpick hit STRESS S1"), CLICK, WAIT(3),
    EXPECT(picked_s1, "typed S1: the match picked"),
    AT_TIP("Toolbar", "The field and component shown"), CLICK, WAIT(3), TYPE("S3\n"), WAIT(3), EXPECT(picked_s3, "typed S3, Enter: picked"),
    DO(snapshot), AT_TIP("Toolbar", "The field and component shown"), WHEEL(-1), WAIT(3), EXPECT(comp_changed, "the wheel steps the component"),
    AT_TIP("Toolbar", "The field and component shown"), CLICK, WAIT(3), AT_TIP("Toolbar", "#fpick field Mesh quality"), CLICK, WAIT(3),
    AT_TIP("Toolbar", "#fpick comp Mesh quality aspect ratio"), CLICK, WAIT(3), EXPECT(picked_mesh, "mesh quality from the picker"),
    AT_TIP("Toolbar", "The field and component shown"), WHEEL(-1), WAIT(3), EXPECT(mesh_stepped, "the wheel steps the measures"),
    AT_TIP("Toolbar", "The field and component shown"), CLICK, WAIT(3), AT_TIP("Toolbar", "#fpick field Failure"), CLICK, WAIT(3),
    AT_TIP("Toolbar", "#fpick comp Failure reserve factor"), CLICK, WAIT(3), EXPECT(picked_fail_rf, "a failure output from the picker"),
    AT_TIP("Toolbar", "The field and component shown"), CLICK, WAIT(3), AT_TIP("Toolbar", "#fpick field Calculated"), CLICK, WAIT(3),
    AT_TIP("Toolbar", "#fpick comp Calculated S1 - S3"), CLICK, WAIT(3), EXPECT(picked_calc, "a calculated example from the picker"),
    AT_TIP("Toolbar", "The field and component shown"), CLICK, WAIT(3), TYPE("aspect"), WAIT(3), EXPECT(found_aspect, "typed aspect: the mesh measure"),
    AT_TIP("Toolbar", "#fpick hit Mesh quality aspect ratio"), CLICK, WAIT(3), EXPECT(picked_mesh, "picked from the search"), DO(first_field), WAIT(3),
    DO(settings_open), WAIT(3), AT_TIP("Settings", "The top bar's field and component as one button"), CLICK, WAIT(3), EXPECT(picker_gone, "the switch: two lists again"),
    AT_TIP("Settings", "The top bar's field and component as one button"), CLICK, WAIT(3), EXPECT(picker_shown, "and the picker"),
    DO(settings_close), DO(first_field), WAIT(3), PANELS_ANSWER,

    CASE("toolbar: a bar wider than the window puts the rest in the overflow list"),
    DO(tb_long), WAIT(3), AT_TIP("Toolbar", "More: the items that do not fit in this window"), CLICK, EXPECT(toolbar_popup, "the list opens"),
    DO(tb_default), WAIT(3), PANELS_ANSWER,

    CASE("toolbar: the colour map list opens under its tooltip and picks a map"),
    DO(snapshot), AT_TIP("Toolbar", TIP_CMAP), WAIT(30), EXPECT(tip_cmap, "the tooltip shows"),
    CLICK, EXPECT(toolbar_popup, "the list opens"), EXPECT(tip_none, "no tooltip over an open list"),
    AT_POPUP("Toolbar", 0.6f, 0.4f), CLICK, EXPECT(cmap_changed, "the colour map changes"),
    EXPECT(toolbar_no_popup, "the list closes"),

    CASE("toolbar: the bands list opens and picks"),
    DO(snapshot), AT_TIP("Toolbar", TIP_BANDS), WAIT(30), CLICK, EXPECT(toolbar_popup, "the list opens"),
    AT_POPUP("Toolbar", 0.5f, 0.2f), CLICK, EXPECT(bands_changed, "the bands change"),

    CASE("toolbar: the 1:1 button sets the true scale"),
    DO(scale_big), WAIT(2), AT_TIP("Toolbar", TIP_TRUE), CLICK, EXPECT(scale_true, "the scale is 1, auto off"),
    DO(scale_one), WAIT(2), AT_TIP("Toolbar", "Displacement multiplier"), CLICK, WAIT(2), TYPE("\b\b\b\b1e-5\n"), WAIT(3),
    EXPECT(scale_tiny, "a typed 1e-5 is taken, auto off"),
    AT_TIP("Toolbar", "Smaller: the scale"), CLICK, WAIT(2), EXPECT(scale_smaller, "the arrow steps it down by a fifth"),

    CASE("panes: ] and its button hide and show the Inspector, [ and the buttons the Scene pane"),
    DO(close_all), DO(panes_reset), WAIT(3), EXPECT(insp_shown, "the Inspector is shown at first"),
    TYPE("]"), WAIT(3), EXPECT(insp_hidden, "] hides it"),
    AT_TIP("Toolbar", "Show the Inspector"), CLICK, WAIT(3), EXPECT(insp_shown, "the toolbar's button shows it"),
    AT_TIP("Toolbar", "Hide the Inspector"), CLICK, WAIT(3), EXPECT(insp_hidden, "and hides it"),
    TYPE("]"), WAIT(3), EXPECT(insp_shown, "] shows it again"),
    AT_TIP("Scene", "Hide the Scene pane"), CLICK, WAIT(3), EXPECT(scene_hidden, "the Scene's button hides it, the view takes its room"),
    AT_TIP("Toolbar", "Show the Scene pane"), CLICK, WAIT(3), EXPECT(scene_shown, "the toolbar's button brings it back"),
    TYPE("["), WAIT(3), EXPECT(scene_hidden, "[ hides it"), TYPE("["), WAIT(3), EXPECT(scene_shown, "[ shows it"),
    PANELS_ANSWER,

    CASE("panes: their inner edges drag wider, the model stays put"),
    DO(close_all), DO(panes_reset), WAIT(3), DO(snapshot), DO(at_insp_edge), WAIT(2), PRESS, DO(edge_left), WAIT(1), DO(edge_left), WAIT(1),
    RELEASE, WAIT(2), EXPECT(insp_wider, "the Inspector is wider"),
    DO(snapshot), DO(at_scene_edge), WAIT(2), PRESS, DO(edge_right), WAIT(1), DO(edge_right), WAIT(1), RELEASE, WAIT(2),
    EXPECT(scene_wider, "the Scene pane is wider"),
    DO(panes_reset), WAIT(3), PANELS_ANSWER,

    CASE("max in a box: armed by its button, a drag over the view probes the max"),
    DO(open_legend_settings), WAIT(3), AT_TIP("Legend settings", TIP_BOX), CLICK, EXPECT(box_armed, "the next drag is a box"),
    DO(close_all), DO(elems_only), WAIT(2), AT_VIEW(0.01f, 0.01f), PRESS, AT_VIEW(0.5f, 0.5f), AT_VIEW(0.99f, 0.99f), RELEASE, WAIT(2),
    EXPECT(box_found, "the probe sits on the field's max, the box line holds max and min"),
    EXPECT(box_window, "left to right: a window selection"),

    CASE("box selection: right to left is a crossing"),
    DO(elems_only), DO(arm_box), AT_VIEW(0.6f, 0.6f), PRESS, AT_VIEW(0.5f, 0.5f), AT_VIEW(0.4f, 0.4f), RELEASE, WAIT(2),
    EXPECT(box_crossing, "a crossing selection, the probe on its max"),
    DO(open_select), WAIT(3),
    AT_TIP("Inspector", "Nodes inside the box"), CLICK, WAIT(2), EXPECT(nodes_selected, "ticking nodes selects the nodes too"),
    DO(remember_nodes), AT_TIP("Inspector", "Only the side facing you"), CLICK, WAIT(2), EXPECT(nodes_more, "through the model: more nodes"),
    AT_TIP("Inspector", "Only the side facing you"), CLICK, WAIT(2),
    AT_TIP("Inspector", "A blue ball on the selection's minimum"), CLICK, WAIT(2), EXPECT(min_marked, "the min gets its ball"),
    AT_TIP("Inspector", "A blue ball on the selection's minimum"), CLICK, WAIT(2),
    DO(remember_nodes_turn), WAIT(2), AT_TIP("Inspector", "Elements: drag left to right"), CLICK, WAIT(2),
    EXPECT(nodes_kept, "unticking elements after a turn keeps the same nodes, no elements"),
    DO(nodes_off), WAIT(2),

    CASE("selection tab: S shows the pane on it, the Inspect tab and S go back, a hidden pane comes back"),
    DO(close_all), DO(press_s), WAIT(3), EXPECT(select_shown, "S: the Selection tab"),
    AT_TIP("Inspector", "Inspect: what a click"), CLICK, WAIT(2), EXPECT(select_gone, "the Inspect tab: the selection's tools put down"),
    DO(press_s), WAIT(3), EXPECT(select_shown, "S again: Selection"), DO(press_s), WAIT(3), EXPECT(inspect_tab, "and S: back on Inspect"),
    TYPE("]"), WAIT(3), DO(press_s), WAIT(3), EXPECT(select_shown, "S shows the hidden pane on Selection"),
    PANELS_ANSWER,

    CASE("inspect: a box selection's rows, its min gone to, its elements isolated"),
    DO(close_all), DO(fit_view), WAIT(2), DO(arm_box), AT_VIEW(0.3f, 0.3f), PRESS, AT_VIEW(0.5f, 0.5f), AT_VIEW(0.7f, 0.7f), RELEASE, WAIT(2),
    AT_TIP("Inspector", "Probe the selection's min"), CLICK, WAIT(2), EXPECT(at_sel_min, "the probe on the min, the box kept"),
    DO(sel_remember), AT_TIP("Inspector", "Show only the selected elements"), CLICK, WAIT(10), EXPECT(sel_isolated, "only the selection shown"),
    DO(use_end), WAIT(10), PANELS_ANSWER,

    CASE("selection: the top bar's Select opens it, a box in add mode joins the first"),
    DO(sel_none), DO(fit_view), AT_TIP("Toolbar", "The Selection tab of the Inspector (S)"), CLICK, WAIT(3), EXPECT(select_shown, "the window opens"),
    DO(arm_box), AT_VIEW(0.48f, 0.4f), PRESS, AT_VIEW(0.56f, 0.6f), AT_VIEW(0.66f, 0.8f), RELEASE, WAIT(2), DO(sel_remember),
    AT_TIP("Inspector", "What you pick next joins the selection"), CLICK, WAIT(2), EXPECT(sel_mode_add, "add mode"),
    AT_TIP("Inspector", "Drag a box in the view next"), CLICK, WAIT(2), EXPECT(box_armed, "the box tool arms the box"),
    AT_VIEW(0.68f, 0.4f), PRESS, AT_VIEW(0.75f, 0.6f), AT_VIEW(0.85f, 0.8f), RELEASE, WAIT(2), EXPECT(box_added, "the second box adds"),
    DO(sel_none), WAIT(2),

    CASE("selection: the context menu opens the window"),
    DO(sel_none), DO(fit_view), WAIT(2), AT_MODEL, RCLICK, WAIT(2), AT_TIP("Menu", "#menu Selection..."), CLICK, WAIT(3),
    EXPECT(select_shown, "the Selection window opens"),

    CASE("selection: by id select, add, remove, intersect; invert; to nodes and back; clear"),
    DO(sel_none), DO(open_select), WAIT(3), DO(ids_1_20), WAIT(2),
    AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2), EXPECT(sel_20, "ids 1-20, the bad ones reported"),
    AT_TIP("Inspector", "What you pick next joins the selection"), CLICK, DO(ids_10_30), WAIT(2),
    AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2), EXPECT(sel_30, "add: 1-30"),
    AT_TIP("Inspector", "What you pick next leaves the selection"), CLICK, WAIT(2), EXPECT(sel_mode_remove, "remove mode"),
    AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2), EXPECT(sel_9, "remove: 1-9"),
    DO(ids_1_20), AT_TIP("Inspector", "What you pick next replaces"), CLICK, WAIT(2), AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2),
    DO(ids_10_30), AT_TIP("Inspector", "Only what is both selected"), CLICK, WAIT(2), EXPECT(sel_mode_and, "intersect mode"),
    AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2), EXPECT(sel_11, "intersect: 10-20"),
    DO(sel_remember), AT_TIP("Inspector", "Invert: what is shown"), CLICK, WAIT(2), EXPECT(sel_inverted, "invert: every other element"),
    AT_TIP("Inspector", "Invert: what is shown"), CLICK, WAIT(2), EXPECT(sel_11, "inverted twice: the same"),
    DO(sel_remember), AT_TIP("Inspector", "Elements to nodes"), CLICK, WAIT(2), EXPECT(sel_to_nodes, "their nodes, the elements dropped"),
    AT_TIP("Inspector", "Nodes to elements: the shown elements with every node"), CLICK, WAIT(2), EXPECT(sel_back, "the same elements back"),
    AT_TIP("Inspector", "Elements to nodes"), CLICK, WAIT(2),
    AT_TIP("Inspector", "Nodes to elements: the shown elements with any node"), CLICK, WAIT(2), EXPECT(sel_touching, "touching: more elements"),
    AT_TIP("Inspector", "Nothing selected"), CLICK, WAIT(2), EXPECT(sel_empty, "clear"),

    CASE("selection: the lasso takes what it is drawn round, Esc puts it down"),
    DO(sel_none), DO(fit_view), DO(open_select), WAIT(3), AT_TIP("Inspector", "Draw round what you want"), CLICK, WAIT(2),
    EXPECT(lasso_armed, "the lasso armed"),
    AT_VIEW(0.45f, 0.3f), PRESS, AT_VIEW(0.65f, 0.28f), AT_VIEW(0.85f, 0.35f), AT_VIEW(0.88f, 0.6f), AT_VIEW(0.8f, 0.8f),
    AT_VIEW(0.6f, 0.82f), AT_VIEW(0.46f, 0.7f), RELEASE, WAIT(2), EXPECT(lasso_took, "elements inside it, with their extremes"),
    AT_TIP("Inspector", "Draw round what you want"), CLICK, WAIT(2), EXPECT(tool_down, "the tool put down, the window stays"),
    DO(sel_none), WAIT(2),

    CASE("selection: faces up to the feature edges, an edge chain, the part"),
    DO(sel_none), DO(fit_view), DO(open_select), WAIT(3), AT_TIP("Inspector", "Click an outer face"), CLICK, WAIT(2),
    AT_MODEL, CLICK, WAIT(2), EXPECT(faces_took, "the faces' elements"),
    DO(sel_none), AT_TIP("Inspector", "Click near a feature edge"), CLICK, WAIT(2), EXPECT(chain_armed, "the edge chain armed"), AT_MODEL, CLICK, WAIT(2),
    EXPECT(chain_took, "the nodes along a feature edge"),
    DO(sel_none), AT_TIP("Inspector", "Click an element: every shown element"), CLICK, WAIT(2), AT_MODEL, CLICK, WAIT(2),
    EXPECT(part_took, "the whole part"),
    DO(sel_none), WAIT(2),

    CASE("selection: grow, shrink, boundary"),
    DO(sel_none), DO(open_select), WAIT(3), DO(ids_some), WAIT(2), AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2),
    DO(sel_remember), AT_TIP("Inspector", "Grow: one layer more"), CLICK, WAIT(2), EXPECT(sel_grew, "grow: more elements"),
    DO(sel_remember), AT_TIP("Inspector", "Shrink: one layer less"), CLICK, WAIT(2), EXPECT(sel_shrank, "shrink: fewer"),
    AT_TIP("Inspector", "Boundary: the nodes on the outside"), CLICK, WAIT(2), EXPECT(sel_boundary, "its boundary nodes and elements"),
    DO(sel_none), WAIT(2),

    CASE("selection: filters select where, add the field's top %, drop a type"),
    DO(sel_none), DO(filters_on), DO(open_select), WAIT(3),
    AT_TIP("Inspector", "Keep what lies in this range"), CLICK, WAIT(2), EXPECT(sel_all, "nothing selected: every element in the range"),
    DO(ids_1_20), AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2), DO(sel_remember),
    AT_TIP("Inspector", "What you pick next joins the selection"), CLICK, WAIT(2),
    AT_TIP("Inspector", "The field shown: above or below"), CLICK, WAIT(2), EXPECT(select_popup, "the field list opens"),
    AT_POPUP("Inspector", 0.5f, 0.82f), CLICK, WAIT(2),
    AT_TIP("Inspector", "Keep what the field puts there"), CLICK, WAIT(2), EXPECT(sel_some, "add: the field's top 5 % joins"),
    AT_TIP("Inspector", "What you pick next leaves the selection"), CLICK, WAIT(2),
    AT_TIP("Inspector", "Keep the elements of this type"), CLICK, WAIT(2), EXPECT(sel_empty, "remove: every Hex20 leaves"),
    DO(filters_off), WAIT(2),

    CASE("selection: its parts fold and open by their headers"),
    DO(sel_none), DO(open_select), WAIT(3), AT_TIP("Inspector", "Pick: the mode"), CLICK, WAIT(2), EXPECT(pick_folded, "pick folded, use still open"),
    AT_TIP("Inspector", "Pick: the mode"), CLICK, WAIT(2), EXPECT(pick_open, "pick open again"),
    AT_TIP("Inspector", "Kept by name: the selection kept"), CLICK, WAIT(2), EXPECT(named_unfolded, "kept by name opens"),

    CASE("selection: kept by name, taken back, renamed, forgotten"),
    DO(sel_none), DO(app_nsel_clear_ctx), DO(named_open), DO(open_select), WAIT(3), DO(ids_1_20), AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2),
    DO(name_holea), AT_TIP("Inspector", "Keep the selection under this name"), CLICK, WAIT(3), EXPECT(kept_one, "kept as HOLEA"),
    AT_TIP("Inspector", "Nothing selected"), CLICK, WAIT(2), EXPECT(sel_empty, "cleared"),
    AT_WIN("Inspector", 0.5f, 0.6f), WHEEL(-30), WAIT(3),     /* the kept names are below the fold */
    AT_TIP("Inspector", "#named sel HOLEA"), CLICK, WAIT(2), EXPECT(sel_20k, "HOLEA selected again"),
    DO(name_hb), AT_TIP("Inspector", "#named ren HOLEA"), CLICK, WAIT(2), EXPECT(renamed, "renamed HB"),
    AT_TIP("Inspector", "#named del HB"), CLICK, WAIT(2), EXPECT(none_kept, "forgotten"),
    DO(use_end), WAIT(2),

    CASE("selection: Ctrl+click puts the element under it in, again takes it out; no box zoom"),
    DO(close_all), DO(fit_view), WAIT(2), DO(ctrl_on), AT_MODEL, WAIT(1), DO(snapshot), CLICK, WAIT(3),
    EXPECT(ctrl_added, "the element in the selection, the view kept"),
    CLICK, WAIT(3), EXPECT(ctrl_removed, "out again"),
    DO(ctrl_off), WAIT(2), PANELS_ANSWER,

    CASE("selection: Ctrl+click with faces ticked puts the face under it in (the probe on it), again takes it out"),
    DO(close_all), DO(fit_view), WAIT(2), DO(ctrl_face_on), AT_MODEL, WAIT(1), CLICK, WAIT(3),
    EXPECT(face_in, "the face in the selection, probed"),
    CLICK, WAIT(3), EXPECT(face_out, "out again"),
    DO(ctrl_off), WAIT(2), PANELS_ANSWER,

    CASE("selection: Ctrl+Shift box with nodes alone ticked takes nodes, no elements"),
    DO(close_all), DO(fit_view), WAIT(2), DO(box_nodes_on), AT_VIEW(0.1f, 0.1f), PRESS, AT_VIEW(0.5f, 0.5f), AT_VIEW(0.9f, 0.9f), RELEASE, WAIT(3),
    EXPECT(box_nodes_only, "nodes, no elements, faces or edges"),
    DO(ctrl_off), WAIT(2), PANELS_ANSWER,

    CASE("selection: crop, clip, labels, deck lines to a file, CSV, isolate"),
    DO(sel_none), DO(open_select), WAIT(3), DO(ids_1_20), AT_TIP("Inspector", "Take them by the mode"), CLICK, WAIT(2), DO(name_holea),
    AT_TIP("Inspector", "The clip plane through the selection"), CLICK, WAIT(2), EXPECT(sel_clipped, "the clip plane on"),
    AT_TIP("Inspector", "Labels on the selection only"), CLICK, WAIT(2), EXPECT(labels_sel, "labels on the selection"),
    AT_TIP("Inspector", "The same lines to"), CLICK, WAIT(2), EXPECT(inp_saved, "<model>_HOLEA.inp with its *ELSET"),
    AT_TIP("Inspector", "The selected elements (or nodes) with their place"), CLICK, WAIT(2), EXPECT(csv_saved, "the CSV"),
    AT_TIP("Inspector", "The crop box round the selection"), CLICK, WAIT(10), EXPECT(cropped, "cropped, the selection kept"),
    AT_TIP("Inspector", "Show only the selected elements"), CLICK, WAIT(10), EXPECT(isolated, "only the 20 shown"),
    DO(use_end), WAIT(10),

    CASE("selection: a name from the list, the click tool toggles an element"),
    DO(sel_none), DO(open_select), WAIT(3), AT_TIP("Inspector", "A deck element or node set"), CLICK, WAIT(2),
    EXPECT(select_popup, "the name list opens"), AT_POPUP("Inspector", 0.5f, 0.25f), CLICK, WAIT(2),
    AT_TIP("Inspector", "Take it by the mode"), CLICK, WAIT(2), EXPECT(sel_any, "the name picked is selected"),
    DO(sel_none), DO(fit_view), WAIT(2), AT_TIP("Inspector", "Click elements (nodes) in the view"), CLICK, WAIT(2), EXPECT(click_armed, "the click tool armed"),
    AT_MODEL, CLICK, WAIT(2), EXPECT(sel_one, "a click selects the element under it"),
    AT_MODEL, CLICK, WAIT(2), EXPECT(sel_empty, "a second click takes it out"),
    DO(sel_none), WAIT(2),

    CASE("labels: the tree picks a kind, labels show, the size answers, a drag still turns the model"),
    DO(labels_tree_open), WAIT(3), AT_TIP("Scene", "Every node of the surface"), CLICK, WAIT(3), EXPECT(labels_node, "node ids chosen"),
    EXPECT(labels_shown, "some labels are shown"),
    DO(labels_small), WAIT(2), AT_TIP_X("Scene", "Text height in pixels", 0.95f), CLICK, EXPECT(labels_bigger, "the size answers"),
    AT_TIP("Scene", "Labels in front of everything"), CLICK, EXPECT(labels_behind, "the front box toggles"), DO(labels_front),
    AT_TIP("Scene", "The field's value at every Gauss point"), CLICK, WAIT(4), EXPECT(labels_gauss, "Gauss point values show, the layer on"),
    DO(gauss_off),
    DO(snapshot), AT_VIEW(0.45f, 0.04f), PRESS, AT_VIEW(0.5f, 0.07f), AT_VIEW(0.55f, 0.1f), RELEASE, EXPECT(turned, "the model turns with labels up"),
    DO(labels_off), WAIT(2),

    CASE("ids shown: a drag in the view still turns the model; closing the probe clears them"),
    DO(fit_view), WAIT(2), AT_MODEL, CLICK, WAIT(2), DO(ids_on), WAIT(3), EXPECT(labels_shown, "the probed element's ids show"),
    DO(probe_close), WAIT(3), EXPECT(labels_none, "closing the probe leaves no labels"), AT_MODEL, CLICK, WAIT(3), DO(snapshot),
    AT_VIEW(0.45f, 0.04f), PRESS, AT_VIEW(0.5f, 0.07f), AT_VIEW(0.55f, 0.1f), RELEASE, EXPECT(turned, "the camera turns with the ids overlay on"),
    DO(ids_off), DO(close_all), DO(fit_view), WAIT(2),

    CASE("labels: a label dragged moves, not the camera; the menu and the panel reset it"),
    DO(fit_view), DO(labels_movable), WAIT(4), DO(at_label), WAIT(2), EXPECT(on_label, "a node label under the cursor"),
    DO(snapshot), PRESS, WAIT(1), DO(nudge), WAIT(1), DO(nudge), WAIT(1), RELEASE, WAIT(2),
    EXPECT(label_moved_cam_kept, "the label keeps its offset, the camera stays"),
    DO(at_moved_label), WAIT(2), RCLICK, WAIT(2), EXPECT(menu_open, "the menu opens on the moved label"),
    AT_TIP("Menu", "#menu Reset label"), CLICK, WAIT(2), EXPECT(label_reset, "the label goes back, the menu closes"),
    DO(label_move_one), DO(labels_tree_open), WAIT(3), EXPECT(labels_moved_one, "one label moved"),
    AT_TIP("Scene", "Every label dragged on the model"), CLICK, WAIT(2), EXPECT(label_reset, "the panel resets them"),
    DO(labels_back), WAIT(2),

    CASE("inspect: a click on the model fills the Inspect tab, a node of its element probed, cleared; the model still turns"),
    DO(fit_view), WAIT(2), AT_MODEL, CLICK, WAIT(3), EXPECT(inspect_filled, "the node and element in the Inspect tab, folded"),
    AT_TIP("Inspector", "#grp element nodes"), CLICK, WAIT(2), EXPECT(enodes_open, "the element's nodes unfold"),
    DO(remember_elem), AT_TIP("Inspector", "#elem node 2"), CLICK, WAIT(2), EXPECT(node_moved, "the element's second node probed"),
    EXPECT(enodes_open, "still open after the new pick"),
    AT_TIP("Inspector", "#grp element nodes"), CLICK, WAIT(2), EXPECT(enodes_closed, "folded again"),
    AT_TIP("Inspector", "Clear the probe"), CLICK, WAIT(2), EXPECT(inspect_summary, "cleared: the model's summary"),
    DO(snapshot), AT_VIEW(0.45f, 0.04f), PRESS, AT_VIEW(0.5f, 0.07f), AT_VIEW(0.55f, 0.1f), RELEASE, EXPECT(turned, "a drag beside it turns the model"),
    DO(close_all), DO(fit_view), WAIT(2),
    AT_VIEW(0.02f, 0.5f), CLICK, PANELS_ANSWER,

    CASE("inspect: a .dat element's integration points as a table, shown on the model"),
    DO(probe_dat_elem), WAIT(3), EXPECT(ip_group_shown, "the integration points group shows"), DO(insp_end), WAIT(3),
    AT_TIP("Inspector", "Colour the Gauss points by this .dat field"), CLICK, WAIT(3),
    EXPECT(ip_on_model, "the .dat field on the Gauss points"), DO(ip_back), WAIT(2),

    CASE("fields: a .dat field recovered at the nodes, the threshold slider answers"),
    DO(close_all), DO(nrec_open), WAIT(3),
    AT_TIP("Scene", "Nodal values extrapolated from the integration points"), CLICK, WAIT(4), EXPECT(nrec_shown, "recovered, (Avg: 75%) in the legend"),
    AT_TIP("Scene", "A node shared by elements is averaged"), CLICK, WAIT(4), EXPECT(nrec_half, "the slider sets 50 %"),
    DO(nrec_off), WAIT(2), PANELS_ANSWER,

    CASE("toolbar: one list after the other, no pause"),
    DO(snapshot), AT_TIP("Toolbar", TIP_CMAP), CLICK, EXPECT(toolbar_popup, "the colour map list opens"),
    AT_TIP("Toolbar", TIP_BANDS), CLICK, EXPECT(toolbar_no_popup, "a click on the other box closes it"),
    CLICK, EXPECT(toolbar_popup, "the bands list opens"),
    AT_POPUP("Toolbar", 0.5f, 0.35f), CLICK, EXPECT(bands_changed, "the bands change"),

    CASE("sidebar: a list opens and picks"),
    DO(sections_open), DO(snapshot), AT_TIP("Scene", "#faces mode"), WAIT(30), CLICK, EXPECT(scene_popup, "the faces list opens"),
    AT_POPUP("Scene", 0.5f, 0.75f), CLICK, EXPECT(faces_changed, "the faces mode changes"),

    CASE("sidebar: faces by element set, from the list; the legend names the sets"),
    DO(faces_end), DO(sections_open), WAIT(3), AT_TIP("Scene", "#faces mode"), WAIT(30), CLICK, EXPECT(scene_popup, "the faces list opens"),
    AT_POPUP("Scene", 0.5f, 0.74f), CLICK, WAIT(3), EXPECT(faces_by_set, "faces by set, the sets in the legend"), DO(faces_end), WAIT(2),

    CASE("sidebar: the tensor glyph list opens and picks"),
    DO(select_stress), DO(stress_options_open), WAIT(3), DO(snapshot), AT_TIP("Scene", "#tensor style"), WAIT(30), CLICK,
    EXPECT(scene_popup, "the glyph list opens"),
    AT_POPUP("Scene", 0.5f, 0.85f), CLICK, EXPECT(tensor_picked, "the style changes, the glyphs show"),
    DO(tensor_small), WAIT(2), AT_TIP("Scene", "#tensor size"), CLICK, EXPECT(tensor_resized, "the size slider answers"),
    DO(tensor_off), DO(stress_options_close),

    CASE("sidebar: the trajectory list opens and picks"),
    DO(select_stress), DO(traj_off), DO(stress_options_open), WAIT(3), DO(snapshot), AT_TIP("Scene", "#traj family"), WAIT(30), CLICK,
    EXPECT(scene_popup, "the trajectory list opens"),
    AT_POPUP("Scene", 0.5f, 0.85f), CLICK, EXPECT(traj_picked, "the family changes, the trajectories show"), DO(traj_off), DO(stress_options_close),

    CASE("sidebar and toolbar tick boxes"),
    DO(rail_off), DO(tb_dock), WAIT(3),         /* docked, rail off: the bar's first row whole at 1400 px */
    PANELS_ANSWER,
    AT_TIP("Toolbar", "Every symbol layer at once"), CLICK, WAIT(2), EXPECT(symbols_off, "one box hides every symbol layer"),
    AT_TIP("Toolbar", "Every symbol layer at once"), CLICK, WAIT(2), EXPECT(symbols_on, "and shows them all again"), DO(tb_undock), WAIT(2),

    CASE("toolbar: the ortho box, the view, labels, field and component lists (field picker off)"),
    DO(picker_off), WAIT(3),
    AT_TIP("Toolbar", "Parallel projection"), CLICK, WAIT(2), EXPECT(ortho_on, "ortho on"), AT_TIP("Toolbar", "Parallel projection"), CLICK, WAIT(2), EXPECT(ortho_off, "ortho off"),
    AT_TIP("Toolbar", "Labels on the model"), CLICK, WAIT(2), EXPECT(toolbar_popup, "the labels list opens"), AT_POPUP("Toolbar", 0.5f, 0.06f), CLICK, WAIT(3), EXPECT(labels_node, "node ids ticked from the bar"),
    AT_VIEW(0.5f, 0.6f), CLICK, WAIT(2), DO(labels_off), WAIT(2),
    AT_TIP("Toolbar", "Look from a side"), CLICK, WAIT(2), EXPECT(toolbar_popup, "the view list opens"), AT_POPUP("Toolbar", 0.5f, 0.21f), CLICK, WAIT(3), EXPECT(toolbar_no_popup, "the list closes on a pick"),
    AT_TIP("Toolbar", "The result field shown"), CLICK, WAIT(2), EXPECT(toolbar_popup, "the field list opens"), AT_POPUP("Toolbar", 0.5f, 0.5f), CLICK, WAIT(3), EXPECT(field_other, "another field picked from the list"),
    DO(snapshot), AT_TIP("Toolbar", "The component or invariant"), CLICK, WAIT(2), EXPECT(toolbar_popup, "the component list opens"), AT_POPUP("Toolbar", 0.5f, 0.5f), CLICK, WAIT(3), EXPECT(comp_changed, "another component picked"),
    DO(first_field), WAIT(3), EXPECT(field_disp, "DISP again"), PANELS_ANSWER,

    CASE("wheel: scrolls the sidebar under it, zooms the view under it"),
    DO(sections_open), WAIT(2), DO(snapshot), AT_WIN("Scene", 0.5f, 0.5f), WHEEL(-3), WAIT(2),
    EXPECT(scene_scrolled, "the sidebar scrolls"), EXPECT(not_zoomed, "the view does not zoom"),
    DO(snapshot), AT_VIEW(0.5f, 0.5f), WHEEL(-3), WAIT(2), EXPECT(zoomed, "the view zooms"),
    EXPECT(scene_still, "the sidebar does not scroll with it"),
    DO(snapshot), WHEEL(3), WAIT(2), EXPECT(scene_still, "nor on the way back"),
    AT_WIN("Scene", 0.5f, 0.5f), WHEEL(30), WAIT(2),

    CASE("wheel: zooming far out stops while the model is still in sight"),
    DO(close_all), DO(fit_view), WAIT(2), DO(snapshot), AT_VIEW(0.8f, 0.2f), WHEEL(-60), WAIT(2), WHEEL(-60), WAIT(2), WHEEL(-60), WAIT(2),
    EXPECT(zoom_held, "the distance is held at its limit"), DO(fit_view), WAIT(2),

    CASE("view: a drag turns the model"),
    DO(snapshot), AT_VIEW(0.5f, 0.5f), PRESS, AT_VIEW(0.6f, 0.55f), AT_VIEW(0.7f, 0.6f), RELEASE, EXPECT(turned, "the camera turns"),

    CASE("view: a drag off the model turns about the model's box; the setting off, about the view centre"),
    DO(target_far), WAIT(2), AT_VIEW(0.05f, 0.05f), PRESS, AT_VIEW(0.1f, 0.08f), AT_VIEW(0.15f, 0.1f), RELEASE,
    EXPECT(pivot_on_box, "the pivot lies on the box"),
    DO(box_off), AT_VIEW(0.05f, 0.05f), PRESS, AT_VIEW(0.1f, 0.08f), AT_VIEW(0.15f, 0.1f), RELEASE,
    EXPECT(pivot_off, "off: no pivot, the view centre"), DO(box_on), DO(fit_view), WAIT(2),

    CASE("view: a right drag pans, the point grabbed stays under the cursor"),
    DO(target_far), WAIT(2), AT_MODEL, DO(grab), EXPECT(grab_on_model, "the cursor is on the model"),
    RPRESS, AT_VIEW(0.45f, 0.6f), AT_VIEW(0.6f, 0.35f), EXPECT(grab_follows, "the grabbed point follows the cursor"),
    RRELEASE, DO(snapshot), AT_VIEW(0.05f, 0.05f), DO(grab), RPRESS, AT_VIEW(0.2f, 0.2f), RRELEASE,
    EXPECT(turned, "a drag off the model pans too"),

    CASE("free flight: the eye list opens and picks, its depth answers"),
    DO(fly_on), WAIT(3), AT_TIP("Scene", TIP_FLYCLIP), WAIT(30), CLICK, EXPECT(scene_popup, "the eye list opens"),
    AT_POPUP("Scene", 0.5f, 0.5f), CLICK, EXPECT(fly_cuts, "the eye cuts"),
    DO(fly_depth_low), WAIT(2), AT_TIP_X("Scene", TIP_FLYDEPTH, 0.95f), CLICK, EXPECT(fly_depth_up, "the depth answers"),
    AT_TIP("Scene", TIP_FLYCLIP), CLICK, EXPECT(scene_popup, "the eye list opens again"),
    AT_POPUP("Scene", 0.5f, 0.85f), CLICK, EXPECT(fly_hides, "the eye hides elements"), WAIT(10),
    DO(fly_off), WAIT(10), PANELS_ANSWER,

    CASE("units: opened from the status bar, a list in it, closed"),
    AT_TIP("Status", TIP_UNITS), CLICK, EXPECT(units_shown, "the Units window opens"),
    DO(snapshot), AT_TIP("Units", "#unit set"), WAIT(30), CLICK, EXPECT(units_popup, "the unit system list opens"),
    AT_POPUP("Units", 0.2f, 0.5f), CLICK, EXPECT(units_changed, "the unit system changes"),
    AT_CLOSE("Units"), CLICK, WAIT(2), EXPECT(units_gone, "Units is closed"),
    PANELS_ANSWER,

    CASE("units: the panels answer while it is open, and it answers after them"),
    DO(open_units), WAIT(3), DO(snapshot), AT_TIP("Toolbar", TIP_DEFORM), CLICK, EXPECT(deform_toggled, "the Deform box toggles"),
    AT_TIP("Scene", TIP_EDGES), CLICK, EXPECT(edges_toggled, "the Edges box toggles"),
    AT_CLOSE("Units"), CLICK, WAIT(2), EXPECT(units_gone, "Units is closed"),
    PANELS_ANSWER,

    CASE("legend: a right click opens its settings, a list in them opens"),
    AT_WIN("Legend", 0.5f, 0.6f), RCLICK, WAIT(2), EXPECT(legend_settings_shown, "the legend settings open"),
    DO(range_locked), WAIT(2), AT_TIP("Legend settings", "Values above the locked range"), CLICK, WAIT(2),
    EXPECT(oor_list_open, "the out-of-range list opens"), AT_VIEW(0.5f, 0.6f), CLICK, WAIT(2), EXPECT(oor_list_gone, "a click outside closes it"), DO(range_free),
    AT_CLOSE("Legend settings"), CLICK, WAIT(2), EXPECT(legend_settings_gone, "the legend settings close"),
    PANELS_ANSWER,

    CASE("legend: a locked range of 2e11 (Pa) or inf draws its boxes (Nuklear's nk_dtoa looped forever, issue 43)"),
    AT_WIN("Legend", 0.5f, 0.6f), RCLICK, WAIT(2), EXPECT(legend_settings_shown, "the legend settings open"),
    DO(range_huge), WAIT(3), EXPECT(range_huge_drawn, "the boxes of a 2e11 range are drawn"),
    DO(range_inf), WAIT(3), EXPECT(range_huge_drawn, "the boxes of an inf range are drawn"), DO(range_free),
    AT_CLOSE("Legend settings"), CLICK, WAIT(2), EXPECT(legend_settings_gone, "the legend settings close"),
    PANELS_ANSWER,

    CASE("legend settings: every row shows, a locked range with its colours and decimals too (issue 56)"),
    DO(open_legend_settings), DO(legend_all_rows), WAIT(4), EXPECT(legend_settings_fit, "the window holds its last row"),
    AT_TIP("Legend settings", TIP_BOX), CLICK, EXPECT(box_armed, "max in a box answers"), DO(legend_rows_back),
    AT_CLOSE("Legend settings"), CLICK, WAIT(2), EXPECT(legend_settings_gone, "the legend settings close"),
    PANELS_ANSWER,

    CASE("colour palettes: one made from the legend's bands, used, given a colour, deleted (issue 53)"),
    DO(close_all), DO(cpal_open), WAIT(3), EXPECT(cpal_shown, "the Colour palettes window opens"),
    AT_TIP("Colour palettes", "A palette of the colours the legend shows now: its bands, or 12 points of a smooth map"), CLICK, WAIT(2),
    EXPECT(cpal_made, "a palette of the legend's 6 Jet bands"),
    AT_TIP("Colour palettes", "Colour the field with it (or pick it in the legend's map box)"), CLICK, WAIT(2),
    EXPECT(cpal_used, "the field is coloured with it, a band per colour"),
    AT_TIP("Colour palettes", "A copy of it, just above"), CLICK, WAIT(2), EXPECT(cpal_grew, "a colour more, and a band more"),
    AT_TIP("Colour palettes", "Remove this palette"), CLICK, WAIT(2), EXPECT(cpal_gone, "deleted: the field back on the first map"),
    DO(cpal_reset), DO(close_all), WAIT(3),
    PANELS_ANSWER,

    CASE("legend: typing into the locked range's min box sets min; the path box above keeps its text (issue 54)"),
    DO(close_all), DO(range_box_open), WAIT(3), AT_TIP_X("Scene", "The lowest value of the colour scale", 0.8f), CLICK, WAIT(2),
    TYPE("\b\b\b\b\b\b\b\b0.25"), WAIT(2), EXPECT(path_kept, "the keys went to min, the path box is as it was"),
    TYPE("\n"), WAIT(3), EXPECT(range_min_typed, "Enter: min is 0.25"), DO(range_free), DO(close_all), DO(sections_open), WAIT(3),
    PANELS_ANSWER,

    CASE("start at t = 0: the Settings check adds the unloaded position, off takes it away"),
    DO(t0_off), DO(settings_open), WAIT(3), AT_WIN("Settings", 0.5f, 0.5f), WHEEL(-2), WAIT(3), AT_TIP("Settings", "The step bar, arrow keys, Play"), CLICK, WAIT(3),
    EXPECT(t0_on, "the setting adds a position"), DO(t0_go), WAIT(2), EXPECT(t0_zero, "t = 0 shows zero displacement and field"),
    DO(t0_leave), WAIT(2), EXPECT(t0_left, "picking the same increment leaves t = 0"), DO(t0_go), WAIT(2),
    DO(t0_off), WAIT(2), EXPECT(t0_gone, "off: back to the increments"), DO(settings_close), WAIT(2), PANELS_ANSWER,

    CASE("smooth view transitions: the Settings check turns the animation off"),
    DO(settings_open), WAIT(3), AT_WIN("Settings", 0.5f, 0.5f), WHEEL(-3), WAIT(3), AT_TIP("Settings", "The view cube and the axis / iso views turn the camera"), CLICK, WAIT(3),
    EXPECT(vanim_off, "the check is off"), DO(vanim_on), DO(settings_close), WAIT(2), PANELS_ANSWER,

    CASE("smooth steps: the frame after crossing a main increment uses the new segment's blend weight"),
    DO(close_all), DO(sm_prep), WAIT(3), DO(sm_cross), WAIT(1), EXPECT(sm_synced, "the shape weight follows the new segment, not the previous one"),
    DO(sm_end), WAIT(2), PANELS_ANSWER,

    CASE("smooth steps: scrubbing the step bar goes between increments, a click stays there, a dragged release snaps, off is discrete, Play runs on fractionally"),
    DO(close_all), DO(sm_prep), WAIT(3), AT_TIP_X("Timebar", "#step slider", 0.10f), PRESS, WAIT(2), AT_TIP_X("Timebar", "#step slider", 0.115f), WAIT(3),
    EXPECT(sm_mid, "the slider dragged between two increments shows a fraction"), DO(sm_check), EXPECT(sm_blend, "the field at a node is the blend of the two increments"),
    DO(sm_prep), WAIT(2), AT_TIP_X("Timebar", "#step slider", 0.10f), PRESS, WAIT(2), AT_TIP_X("Timebar", "#step slider", 0.115f), WAIT(2), RELEASE, WAIT(3),
    EXPECT(sm_snapped, "letting go after a drag snaps to a real increment"),
    DO(sm_prep), WAIT(2), AT_TIP_X("Timebar", "#step slider", 0.10f), CLICK, WAIT(3),
    EXPECT(sm_mid, "a click stays on the interpolated position even with snap on"),
    DO(sm_prep), WAIT(2), AT_TIP_X("Timebar", "#step slider", 0.214f), CLICK, WAIT(3),
    EXPECT(sm_mid, "between a static step and a mode shape blends too (step 2 -> 3)"),
    EXPECT(sm_fit, "the static -> mode blend is drawn at the two steps' own scales, not blown up"),
    DO(sm_off), WAIT(2), EXPECT(sm_discrete, "smooth off: whole increments"),
    DO(sm_ovl), WAIT(3), EXPECT(sm_ovl_ok, "Gauss points and the min / max balls ride the blended shape between two increments"), DO(sm_ovl_end), WAIT(2),
    DO(sm_prep), DO(sm_play), WAIT(90), EXPECT(sm_played, "Play in smooth mode advances between increments"), DO(sm_end), WAIT(2), PANELS_ANSWER,

    CASE("time bar: the first and last buttons jump to the ends"),
    DO(close_all), DO(tb_mid), WAIT(3), AT_TIP("Timebar", "Last increment"), CLICK, WAIT(2), EXPECT(tb_at_last, "the last position"),
    AT_TIP("Timebar", "First increment"), CLICK, WAIT(2), EXPECT(tb_at_first, "the first position"), PANELS_ANSWER,

    CASE("time bar: the wheel over the slider steps only with the setting on"),
    DO(close_all), DO(tb_mid), WAIT(3), AT_TIP_X("Timebar", "#step slider", 0.5f), WHEEL(-1), WAIT(3), EXPECT(tb_at_mid, "off: the position stays"),
    DO(tb_wheel_on), WHEEL(-1), WAIT(3), EXPECT(tb_at_first, "on: a notch down steps back"), DO(tb_wheel_off), PANELS_ANSWER,

    CASE("time bar: the mode button cycles loop, swing, once"),
    DO(pm_set), WAIT(2), AT_TIP("Timebar", "Playback: loop"), CLICK, WAIT(2), EXPECT(pm_swing, "swing"),
    AT_TIP("Timebar", "Playback: loop"), CLICK, WAIT(2), EXPECT(pm_once, "once"),
    AT_TIP("Timebar", "Playback: loop"), CLICK, WAIT(2), EXPECT(pm_loop, "back to loop"),
    DO(pm_play_once), WAIT(120), EXPECT(pm_stopped, "once: Play stops at the last increment"), DO(pm_restore), PANELS_ANSWER,

    CASE("play every frame: the Settings check turns it on and smooth Play still advances"),
    DO(close_all), DO(af_prep), DO(settings_open), WAIT(3), AT_WIN("Settings", 0.5f, 0.5f), WHEEL(-3), WAIT(3), AT_TIP("Settings", "Play visits every sub-step"), CLICK, WAIT(2), EXPECT(af_on, "the setting is on"),
    DO(settings_close), DO(sm_play), WAIT(90), EXPECT(sm_played, "Play advances sub-step by sub-step"), DO(sm_end), DO(af_off), WAIT(2), PANELS_ANSWER,
    CASE("number field: a double click selects all, typing replaces the value (the s/inc box in the time bar)"),
    DO(close_all), DO(nf_prep), WAIT(3), AT_TIP_X("Timebar", "Seconds per increment while playing", 0.62f), CLICK, WAIT(2), TYPE("77"), WAIT(90),   /* long enough that the pair below is not a double click with the click above */
    CLICK, CLICK, WAIT(2), TYPE("1.5"), WAIT(2), DO(key_enter), WAIT(3), EXPECT(nf_set, "the typed 1.5 replaced the whole value"), DO(sm_off), WAIT(2), PANELS_ANSWER,

    CASE("title block: the Display box shows it, a right click on it opens its settings"),
    DO(settings_open), WAIT(3), AT_TIP("Settings", "A title block in the view"), CLICK, WAIT(3), EXPECT(title_shown, "the title block is in the view"), DO(settings_close), WAIT(2),
    AT_WIN("title", 0.5f, 0.5f), RCLICK, WAIT(2), EXPECT(title_settings_shown, "its settings open, not the menu"),
    AT_TIP("Title block", "Who you are logged in as"), CLICK, WAIT(2), EXPECT(title_user_off, "the user line goes"),
    AT_CLOSE("Title block"), CLICK, WAIT(2), EXPECT(title_settings_gone, "the settings close"),
    DO(title_off), DO(settings_close), WAIT(2), PANELS_ANSWER,

    CASE("title block: typing into its text changes the block, reset to the boxes makes it again"),
    DO(title_text_open), WAIT(3), AT_TIP("Title block", "The title block's text, one line"), CLICK, WAIT(2), TYPE("Qzx"), WAIT(2),
    EXPECT(title_typed, "the text is edited by hand and the block shows it"),
    AT_TIP("Title block", "Make the text from the boxes again"), CLICK, WAIT(2), EXPECT(title_reset, "the boxes' text is back"),
    DO(title_text_off), WAIT(2), PANELS_ANSWER,

    CASE("title block: the date format list picks a format"),
    DO(title_text_open), WAIT(3), AT_TIP("Title block", "How {date} and {date_file}"), CLICK, WAIT(2), EXPECT(title_fmt_list, "the list opens"),
    AT_POPUP("Title block", 0.5f, 0.45f), CLICK, WAIT(2), EXPECT(title_fmt_picked, "another format is chosen, the list closes"),
    DO(title_text_off), WAIT(2), PANELS_ANSWER,

    CLOSED_THEN_PANELS("Messages", open_messages, messages_gone),
    CLOSED_THEN_PANELS("Formula", open_formula, formula_gone),
    CLOSED_THEN_PANELS("Convergence", open_convergence, convergence_gone),
    CLOSED_THEN_PANELS("Legend settings", open_legend_settings, legend_settings_gone),
    CLOSED_THEN_PANELS("Find", open_find, find_gone),
    CLOSED_THEN_PANELS("Open file", open_browser, browser_gone),
    CLOSED_THEN_PANELS("Mesh quality", open_mesh, mesh_gone),

    CASE("mesh quality: measured on each step's deformed shape, or undeformed the same on every step"),
    DO(close_all), DO(mq_step1), WAIT(3), DO(mq_step2), WAIT(3), EXPECT(mq_moved, "the element's size changed with the step"),
    DO(mq_undeformed), WAIT(3), EXPECT(mq_same, "undeformed: the same on another step"), DO(mq_reset), WAIT(3), PANELS_ANSWER,
    CLOSED_THEN_PANELS("About", open_about, about_gone),
    CLOSED_THEN_PANELS("Settings", settings_open, settings_win_gone),
    CLOSED_THEN_PANELS("Title block", open_title_settings, title_settings_gone),
    CASE("rendering: the Render box in the top bar flips the render view: plain light and backdrop, no studio"),
    DO(close_all), DO(rv_on), WAIT(2), AT_TIP("Toolbar", "Render view (V)"), CLICK, WAIT(2),
    EXPECT(rv_is_off, "off: no studio light, the plain backdrop"),
    AT_TIP("Toolbar", "Render view (V)"), CLICK, WAIT(2), EXPECT(rv_is_on, "on again, the settings as they were"),
    CASE("rendering: the top bar's Render list: floor, shadows, a backdrop"),
    DO(close_all), DO(rv_on), DO(bg_white_set), WAIT(2), AT_TIP("Toolbar", "Render options"), CLICK, WAIT(2), EXPECT(toolbar_popup, "the list opens"),
    AT_POPUP("Toolbar", 0.3f, 0.055f), CLICK, WAIT(2), EXPECT(floor_off, "the Floor box turns the floor off"), DO(floor_on),
    AT_POPUP("Toolbar", 0.3f, 0.43f), CLICK, WAIT(2), EXPECT(bg_plain_closed, "the first backdrop, plain, is picked; the list closes"),
    DO(bg_white_set),
    CASE("modern widgets: the Lighting segments pick, the slider drags and takes a typed value, a switch, chips"),
    DO(modern_on), DO(close_all), DO(render_open), DO(rv_on), DO(look_flat), WAIT(2),
    AT_TIP_X("Scene", "Flat: exact colours", 0.85f), CLICK, WAIT(2), EXPECT(look_studio, "the studio segment: the studio look, no list"),
    AT_TIP_X("Scene", "Flat: exact colours", 0.15f), CLICK, WAIT(2), EXPECT(look_flat_is, "the flat segment: flat"),
    DO(exposure_low), WAIT(2), AT_TIP_X("Scene", "The light's scale", 0.2f), PRESS, AT_TIP_X("Scene", "The light's scale", 0.95f), RELEASE, WAIT(2),
    EXPECT(exposure_dragged, "a drag along the exposure slider sets it"),
    DO(mods_ctrl), AT_TIP("Scene", "The light's scale"), CLICK, DO(mods_none), WAIT(2), TYPE("1.25"), DO(key_enter), WAIT(3),
    EXPECT(exposure_typed, "Ctrl+click: the value typed"), DO(exposure_one),
    AT_TIP("Scene", "A floor under the model"), CLICK, WAIT(2), EXPECT(floor_off, "the Floor switch turns the floor off"), DO(floor_on),
    DO(layers_open), WAIT(3), AT_TIP("Scene", "Supports of the step on screen"), CLICK, WAIT(2), EXPECT(bc_off, "the Supports chip hides them"),
    CLICK, WAIT(2), EXPECT(bc_on, "and shows them"),
    AT_TIP("Inspector", "A click picks a face of an element"), CLICK, WAIT(2), EXPECT(pick_face_on, "the face chip picks faces"),
    CLICK, WAIT(2), EXPECT(pick_face_off, "and stops"),
    DO(sections_open), WAIT(2), PANELS_ANSWER,
    CASE("modern widgets: the Settings switch turns them off (check boxes again) and on"),
    DO(modern_on), DO(settings_open), WAIT(3), AT_TIP("Settings", "Phone-like widgets"), CLICK, WAIT(3), EXPECT(modern_is_off, "off"),
    AT_TIP("Settings", "Phone-like widgets"), CLICK, WAIT(3), EXPECT(modern_is_on, "the check box turns them on again"),
    DO(settings_close), DO(sections_open), WAIT(2), PANELS_ANSWER,
    CASE("rendering (modern widgets off): the section's Lighting list picks the studio"),
    DO(modern_off), DO(close_all), DO(render_open), DO(rv_on), DO(look_flat), WAIT(2), AT_TIP("Scene", "Flat: exact colours"), CLICK, WAIT(2),
    EXPECT(look_popup, "the Lighting list opens"),
    AT_POPUP("Scene", 0.5f, 0.85f), CLICK, WAIT(2), EXPECT(look_studio, "studio: shading on, the studio look"),
    AT_TIP("Scene", "On: the studio settings"), CLICK, WAIT(2), EXPECT(rv_is_off, "the section's box turns the render view off"),
    AT_TIP("Scene", "On: the studio settings"), CLICK, WAIT(2), EXPECT(rv_is_on, "and on"),
    DO(layers_open), WAIT(3), AT_TIP("Scene", "Supports of the step on screen"), CLICK, WAIT(2), EXPECT(bc_off, "the Supports box"),
    CLICK, WAIT(2), EXPECT(bc_on, "and on"),
    DO(modern_on), DO(sections_open), WAIT(2), PANELS_ANSWER,
    CASE("rendering: the Backdrop list, the Floor and Shadows boxes"),
    DO(close_all), DO(render_open), DO(rv_on), DO(bg_plain), WAIT(3),
    AT_TIP("Scene", "The view's background"), CLICK, WAIT(2), EXPECT(bg_popup, "the Backdrop list opens"),
    AT_POPUP("Scene", 0.5f, 0.88f), CLICK, WAIT(2), EXPECT(bg_white, "the last preset, white, is picked"),
    AT_TIP("Scene", "A floor under the model"), CLICK, WAIT(2), EXPECT(floor_off, "the Floor box turns the floor off"), DO(floor_on),
    AT_TIP("Scene", "The key light's shadows"), CLICK, WAIT(2), EXPECT(shadow_off, "the Shadows box turns the shadows off"), DO(floor_on),
    CASE("rendering: Render image opens the Export picture, Rendered; its look the render view (off in the view), Esc stops it and puts it back"),
    DO(close_all), DO(render_open), DO(rv_off), DO(render_16), WAIT(3), AT_TIP("Scene", "The Export picture window, Rendered"), CLICK, WAIT(3),
    EXPECT(pic_window_rendered, "the Export picture window, Rendered picked"), DO(pic_look_render), WAIT(2),
    AT_TIP("Export picture", "Take the picture"), CLICK, WAIT(6),
    EXPECT(rv_during_render, "rendering, the render view on for it"), DO(render_stop), WAIT(3), EXPECT(rv_restored, "stopped, the render view off again"),
    DO(pic_end), DO(rv_on), DO(sections_open), WAIT(2), PANELS_ANSWER,
    CASE("view cube: a click on the +X face looks from +X; the cube is the gizmo (Settings > Display switches it for the axes)"),
    DO(close_all), DO(cube_on), WAIT(3), AT_TIP("axes", "#cube 22"), CLICK, WAIT(3), EXPECT(looks_from_px, "the camera looks along -X"),
    DO(fit_view), WAIT(2),
    CASE("gizmo: right-click it for the menu; Balls picked, a ball click looks along its axis, the menu's views and Reset position"),
    DO(close_all), DO(gizmo_axes), WAIT(3), AT_WIN("axes", 0.5f, 0.3f), RCLICK, WAIT(3), EXPECT(gizmo_menu_shown, "the gizmo menu opens"),
    AT_TIP("Gizmo menu", "#gizmo menu Balls"), CLICK, WAIT(3), EXPECT(gizmo_is_balls, "Balls picked, the menu closed"),
    AT_TIP("axes", "#ball X"), CLICK, WAIT(3), EXPECT(looks_from_px, "a click on the +X ball looks from +X"),
    DO(fit_view), AT_WIN("axes", 0.5f, 0.3f), RCLICK, WAIT(3), AT_TIP("Gizmo menu", "#gizmo menu Right"), CLICK, WAIT(3),
    EXPECT(looks_from_px, "the menu's Right view looks from +X"),
    AT_TIP("Gizmo menu", "#gizmo menu reset"), CLICK, WAIT(3), DO(gizmo_axes), WAIT(2), EXPECT(gizmo_is_axes, "the axes back, the menu closed"),
    CASE("gizmo: an axis tip of the axes looks along it; the cube is moved by its grip, not by a drag on it"),
    DO(close_all), DO(gizmo_axes), WAIT(3), AT_TIP("axes", "#ball Z"), CLICK, WAIT(3), EXPECT(looks_from_pz, "a click on the +Z tip looks from +Z"),
    DO(cube_on), WAIT(3), AT_TIP("axes", "#gizmo grip"), PRESS, WAIT(2), AT_VIEW(0.5f, 0.5f), WAIT(3), RELEASE, WAIT(3),
    EXPECT(gizmo_moved, "a drag on the grip moves the gizmo"), DO(gizmo_axes), WAIT(2),
    CASE("view cube: the arrows turn the view 90 degrees and roll it; a drag on the cube turns the model; Home goes back to the home view set from the menu"),
    DO(close_all), DO(cube_on), DO(go_front), WAIT(3), DO(rec_cam), AT_TIP("axes", "#gizmo turn left"), CLICK, WAIT(3), EXPECT(turned_left, "the left arrow brings the right side to the front"),
    DO(cube_on), WAIT(3), DO(rec_cam), AT_TIP("axes", "#gizmo roll right"), CLICK, WAIT(3), EXPECT(rolled_cw, "the clockwise roll turns the picture a quarter"),
    DO(cube_on), WAIT(3), DO(rec_cam), AT_TIP("axes", "#cube 22"), PRESS, WAIT(2), AT_VIEW(0.5f, 0.2f), WAIT(3), RELEASE, WAIT(3),
    EXPECT(orbited, "a drag on the cube turns the model"),
    DO(iso_clear_home), DO(cube_on), WAIT(3), DO(rec_cam), AT_WIN("axes", 0.5f, 0.3f), RCLICK, WAIT(3),
    AT_TIP("Gizmo menu", "#gizmo menu sethome"), CLICK, WAIT(3), EXPECT(home_saved, "the current view kept as home"),
    DO(go_front), WAIT(3), AT_TIP("axes", "#gizmo home"), CLICK, WAIT(3), EXPECT(home_back, "Home goes back to it"),
    DO(iso_clear_home), DO(gizmo_axes), WAIT(2),
    CASE("gizmo: moved away from its corner, it keeps its place when the menu switches it to the cube"),
    DO(close_all), DO(gizmo_moved_axes), WAIT(3), AT_WIN("axes", 0.5f, 0.3f), RCLICK, WAIT(3), EXPECT(gizmo_menu_shown, "the gizmo menu opens"),
    AT_TIP("Gizmo menu", "#gizmo menu Cube"), CLICK, WAIT(3), EXPECT(gizmo_kept_centre, "the cube is centred where the axes were"),
    DO(gizmo_axes), WAIT(2),
    CASE("export picture: the legend and the axes left out on a white page, saved, the view put back; Rendered accumulates first"),
    DO(close_all), DO(fit_view), DO(pic_open), WAIT(3), EXPECT(pic_shown, "the Export picture window opens"),
    AT_TIP("Export picture", "Take the picture"), CLICK, WAIT(10), EXPECT(pic_saved, "a PNG saved, the legend, axes and backdrop back"),
    DO(pic_rendered), WAIT(3), AT_TIP("Export picture", "Take the picture"), CLICK, WAIT(6), EXPECT(pic_rendering, "Rendered: the samples, the overlays left out meanwhile"),
    WAIT(60), EXPECT(pic_saved, "its average saved, the view put back"),
    DO(pic_end), DO(sections_open), WAIT(2), PANELS_ANSWER,
    CASE("export: the All steps (ParaView) button writes the .pvd and a .vtu per increment"),
    DO(close_all), DO(note_clear), AT_TIP(NULL, "Export: pictures"), CLICK, WAIT(3), AT_TIP(NULL, "Every increment as a .vtu"), CLICK, WAIT(10),
    EXPECT(pvd_saved, "the .pvd saved beside the model"), PANELS_ANSWER,
    CASE("inspect: the pick boxes: a face ticked and clicked, then the same click's edge with the node, the element alone, back"),
    DO(close_all), DO(fit_view), WAIT(2), AT_TIP("Inspector", "A click picks a face"), CLICK, WAIT(2), AT_MODEL, CLICK, WAIT(3),
    EXPECT(face_picked, "a face: its nodes, the status bar"),
    AT_TIP("Inspector", "A click picks a face"), CLICK, WAIT(2),
    AT_TIP("Inspector", "A click picks the element's edge"), CLICK, WAIT(3), EXPECT(edge_picked, "the edge of the same click, the node ticked too"),
    AT_TIP("Inspector", "A click picks the element's edge"), CLICK, WAIT(2),
    AT_TIP("Inspector", "A click picks a node"), CLICK, WAIT(3), EXPECT(elem_picked, "the element alone"),
    AT_TIP("Inspector", "A click picks a node"), CLICK, WAIT(3), EXPECT(node_kind, "back to the node"),
    DO(probe_close), WAIT(2), PANELS_ANSWER,

    CASE("inspect: the probe's tag in the view, off and on by its box, dragged without turning the view, a group put on it"),
    DO(close_all), DO(fit_view), DO(tag_reset), WAIT(2), AT_MODEL, CLICK, WAIT(3), EXPECT(tag_shown, "the tag beside the node"),
    AT_TIP("Inspector", "A tag in the view beside"), CLICK, WAIT(2), EXPECT(tag_hidden, "tag in view off: gone"),
    AT_TIP("Inspector", "A tag in the view beside"), CLICK, WAIT(2), EXPECT(tag_shown, "on again"),
    DO(at_tag), WAIT(1), DO(snapshot), PRESS, WAIT(1), DO(nudge), WAIT(1), DO(nudge), WAIT(1), RELEASE, WAIT(2),
    EXPECT(tag_dragged, "the tag moved by the drag, the view kept"),
    DO(at_node_on_tag), WAIT(2), CLICK, WAIT(3), EXPECT(tag_node_on, "the node group's 'on tag': its lines on the tag"),
    DO(at_node_on_tag), WAIT(2), CLICK, WAIT(3), EXPECT(tag_node_off, "off again: the tag as it was"),
    DO(tag_reset), DO(probe_close), WAIT(2), PANELS_ANSWER,

    CASE("measure tab: its tab shows it, an angle armed there, another tab cancels it"),
    DO(close_all), DO(meas_clear), WAIT(2), AT_TIP("Inspector", "Measure: distances"), CLICK, WAIT(2), EXPECT(measure_shown, "the Measure tab"),
    AT_TIP("Inspector", "#meas new angle"), CLICK, WAIT(2), EXPECT(meas_angle_armed, "an angle waits for its first node"),
    AT_TIP("Inspector", "Inspect: what a click"), CLICK, WAIT(2), EXPECT(measure_left, "Inspect: the angle cancelled"),
    PANELS_ANSWER,

    CASE("measurements: armed from the probe, a second click on the model makes a distance"),
    DO(close_all), DO(meas_clear), DO(fit_view), WAIT(2), AT_MODEL, CLICK, WAIT(2),
    AT_TIP("Inspector", "#probe measure distance"), CLICK, WAIT(2), EXPECT(meas_dist_armed, "a distance waits for its second node"),
    DO(meas_turn), WAIT(2), AT_MODEL, CLICK, WAIT(3), EXPECT(meas_dist_made, "a distance between two nodes"),
    EXPECT(meas_labelled, "it is there with no label kind on"),
    DO(fit_view), WAIT(2),

    CASE("measurements: a circle armed from the menu, Esc cancels it"),
    DO(close_all), DO(meas_clear), WAIT(2), AT_MODEL, RCLICK, WAIT(2), EXPECT(menu_open, "the menu opens"),
    AT_TIP("Menu", "#menu measure circle"), CLICK, WAIT(2), EXPECT(meas_circle_armed, "the circle waits for two more nodes, the menu closed"),
    DO(meas_cancel), WAIT(2), EXPECT(meas_not_armed, "Esc cancels it"), PANELS_ANSWER,

    CASE("measurements: the window arms one, its list picks what the labels show, a row is deleted"),
    DO(close_all), DO(meas_add_ids), DO(open_measure), WAIT(3), EXPECT(measure_shown, "the window opens"),
    AT_TIP("Inspector", "#meas new angle"), CLICK, WAIT(2), EXPECT(meas_angle_armed, "an angle waits for its first node"),
    DO(meas_cancel), WAIT(2),
    AT_TIP("Inspector", "What the labels in the view give"), WAIT(30), CLICK, WAIT(2), EXPECT(measure_popup, "the list opens"),
    AT_POPUP("Inspector", 0.5f, 0.85f), CLICK, WAIT(2), EXPECT(meas_shows_def, "the labels show one value"),
    AT_TIP("Inspector", "Save them as"), CLICK, WAIT(2), EXPECT(meas_csv_saved, "the CSV holds both states"),
    AT_TIP("Inspector", "#meas delete 1"), CLICK, WAIT(2), EXPECT(meas_none, "the row is deleted"),
    DO(meas_clear), DO(close_all), WAIT(2), PANELS_ANSWER,
    CLOSED_THEN_PANELS("Integrals", open_integrals, integrals_gone),

    CASE("integrals: opened from Fields, the kind list picks the nodes, closed again"),
    DO(close_all), DO(fields_open), WAIT(3), AT_TIP("Scene", "The field integrated over the shown elements"), CLICK, WAIT(3),
    EXPECT(integrals_shown, "the Integrals window opens with rows"),
    AT_TIP("Integrals", "Volume: the elements' volume"), CLICK, WAIT(2), EXPECT(integrals_popup, "the kind list opens"),
    AT_POPUP("Integrals", 0.5f, 0.85f), CLICK, WAIT(3), EXPECT(integrals_nodes, "a sum over the nodes"),
    DO(integrals_close), WAIT(2),

    CASE("integrals: a right click on an element set integrates over it"),
    DO(groups_open), WAIT(3), AT_TIP("Scene", "#set menu"), RCLICK, WAIT(2), EXPECT(scene_popup, "the set's menu opens"),
    AT_POPUP("Scene", 0.5f, 0.08f), CLICK, WAIT(3), EXPECT(integrals_set, "the volume of set EALL"),
    DO(integrals_close), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("selection: a right click on an element set selects it"),
    DO(sel_none), DO(groups_open), WAIT(3), AT_TIP("Scene", "#set menu"), RCLICK, WAIT(2), EXPECT(scene_popup, "the set's menu opens"),
    AT_POPUP("Scene", 0.5f, 0.6f), CLICK, WAIT(3), EXPECT(sel_all, "set EALL selected"),
    DO(sel_none), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("integrals: from the probe over a box selection, and from the menu over a set"),
    DO(close_all), DO(fit_view), WAIT(2), DO(arm_box), AT_VIEW(0.3f, 0.3f), PRESS, AT_VIEW(0.5f, 0.5f), AT_VIEW(0.7f, 0.7f), RELEASE, WAIT(2),
    AT_TIP("Inspector", "The field integrated over the selected elements"), CLICK, WAIT(3), EXPECT(integrals_sel, "over the selection"),
    DO(integrals_close), DO(app_sel_clear_ctx), DO(fit_view), WAIT(2), AT_MODEL, RCLICK, WAIT(2), AT_TIP("Menu", "#menu Integrate over set"), CLICK, WAIT(3),
    EXPECT(integrals_set, "the volume of the element's set"),
    DO(integrals_end), WAIT(2), PANELS_ANSWER,
    CLOSED_THEN_PANELS("Deck", open_deck, deck_gone),

    CASE("contact: the subgroup in Fields lists the .cel's iterations, one picked; the model see-through from its settings"),
    DO(close_all), DO(open_contact), WAIT(3), EXPECT(contact_listed, "the .cel's 11 iterations, the subgroup shown"),
    AT_TIP("Scene", "Which contact elements of the .cel"), CLICK, WAIT(2), EXPECT(scene_popup, "the list opens"),
    AT_POPUP("Scene", 0.5f, 0.45f), CLICK, WAIT(3), EXPECT(contact_picked, "an iteration is drawn"),
    AT_TIP("Scene", "Contact settings: true scale"), CLICK, WAIT(3), EXPECT(settings_shown, "more... opens Contact settings"),
    AT_TIP("Contact settings", "The model's opacity: less to see into it"), CLICK, WAIT(3), EXPECT(see_through, "the model is see-through"),
    DO(contact_end), WAIT(2), PANELS_ANSWER,
    CASE("contact: drawn as links, as ccx elements, as the layer; at true scale; show off and on"),
    DO(close_all), DO(open_contact), WAIT(3),
    AT_TIP("Scene", "Links: a line from each open slave node"), CLICK, WAIT(2), EXPECT(cdraw_links, "links drawn"),
    AT_TIP("Scene", "ccx elements: the elements as CalculiX wrote them"), CLICK, WAIT(2), EXPECT(cdraw_ccx, "the .cel's elements drawn"),
    AT_TIP("Scene", "Layer: an interface layer like an adhesive"), CLICK, WAIT(2), EXPECT(cdraw_layer, "the layer drawn"),
    DO(open_contact_settings), WAIT(3),
    AT_TIP("Contact settings", "With the shape exaggerated (deformation scale not 1)"), CLICK, WAIT(2), EXPECT(ctrue_on, "at true scale"),
    AT_TIP("Scene", "Draw the contact: the slave nodes"), CLICK, WAIT(2), EXPECT(cshow_off, "nothing of it drawn"),
    AT_TIP("Scene", "Draw the contact: the slave nodes"), CLICK, WAIT(2), EXPECT(cshow_on, "drawn again"),
    DO(contact_end), WAIT(2), PANELS_ANSWER,
    CASE("contact: coloured by another value from its list; closed nodes off; the layer see-through, not outlined"),
    DO(close_all), DO(open_contact), WAIT(3),
    AT_TIP("Scene", "What colours the drawing"), CLICK, WAIT(2), EXPECT(scene_popup, "its list opens"),
    AT_POPUP("Scene", 0.5f, 0.5f), CLICK, WAIT(3), EXPECT(cby_changed, "coloured by another value"),
    AT_TIP("Scene", "The closed slave nodes as filled balls"), CLICK, WAIT(2), EXPECT(closed_off, "the closed nodes off"),
    AT_TIP("Scene", "The interface layer's opacity"), CLICK, WAIT(2), EXPECT(clayer_alpha, "the layer see-through"),
    DO(open_contact_settings), WAIT(3),
    AT_TIP("Contact settings", "The interface layer's edges outlined"), CLICK, WAIT(2), EXPECT(clayer_no_edges, "its outline off"),
    DO(contact_end), WAIT(2), PANELS_ANSWER,
    CLOSED_THEN_PANELS("Contact settings", open_contact_settings, contact_gone),
    CASE("contact: the subgroup folds and unfolds, its show tick stays"),
    DO(close_all), DO(contact_end), DO(open_contact), WAIT(3),
    AT_TIP("Scene", "#Contact header"), CLICK, WAIT(2), EXPECT(contact_folded, "Contact folded, still shown"),
    AT_TIP("Scene", "#Contact header"), CLICK, WAIT(2), EXPECT(contact_unfolded, "Contact open again"),
    DO(contact_end), WAIT(2), PANELS_ANSWER,
    CASE("3D mouse: the subgroup opens, a reverse tick toggles, the panels still answer"),
    DO(close_all), DO(ndof_open), WAIT(3), DO(settings_end), WAIT(3),
    AT_TIP("Settings", "Reverse the zoom direction"), CLICK, WAIT(2), EXPECT(ndof_flip_set, "reverse zoom ticked"),
    AT_TIP("Settings", "Reverse the zoom direction"), CLICK, WAIT(2), EXPECT(ndof_flip_clear, "reverse zoom clear again"),
    DO(ndof_end), WAIT(2), PANELS_ANSWER,
    CASE("field options: STRESS's options fold open, the glyph list picks, the subgroup folds"),
    DO(close_all), DO(select_stress), DO(stress_options_open), WAIT(3), EXPECT(options_open, "STRESS > options open"),
    DO(snapshot), AT_TIP("Scene", "#tensor style"), CLICK, EXPECT(scene_popup, "the glyph list opens"),
    AT_POPUP("Scene", 0.5f, 0.85f), CLICK, EXPECT(tensor_picked, "the style changes, the glyphs show"),
    AT_TIP("Scene", "#STRESS options"), CLICK, WAIT(2), EXPECT(options_closed, "options folded"),
    DO(tensor_off), DO(stress_options_close), WAIT(2), PANELS_ANSWER,
    CASE("field options: DISP's arrows ticked while STRESS is shown show DISP with its arrows"),
    DO(close_all), DO(disp_options_open), WAIT(3), AT_TIP("Scene", "The field as arrows at the nodes"), CLICK, WAIT(3),
    EXPECT(disp_arrows, "DISP shown, its arrows on"), DO(disp_options_close), WAIT(2), PANELS_ANSWER,
    CASE("layers: the opacity slider makes the model see-through"),
    DO(close_all), DO(layers_first), WAIT(3), AT_TIP("Scene", "Opacity of the faces: less to see into the model"),
    CLICK, WAIT(3), EXPECT(see_through, "the model is see-through"), DO(layers_alpha), WAIT(2), PANELS_ANSWER,

    CASE("menu: a right click on the model opens it, an item acts and closes it"),
    DO(close_all), DO(fit_view), WAIT(2), AT_MODEL, RCLICK, WAIT(2), EXPECT(menu_open, "the menu opens"),
    DO(snapshot), AT_TIP("Menu", "#menu Centre the view here"), CLICK, WAIT(2), EXPECT(menu_closed_turned, "the view centres, the menu closes"),

    CASE("menu: a click beside it only closes it"),
    DO(fit_view), WAIT(2), AT_MODEL, RCLICK, WAIT(2), EXPECT(menu_open, "the menu opens"),
    AT_VIEW(0.03f, 0.5f), CLICK, WAIT(2), EXPECT(menu_closed, "the menu closes"), PANELS_ANSWER,

    CASE("menu: hide an element, then show all from empty space"),
    DO(fit_view), WAIT(2), AT_MODEL, RCLICK, WAIT(2), AT_TIP("Menu", "#menu Hide element"), CLICK, WAIT(10), EXPECT(one_hidden, "one element hidden"),
    AT_VIEW(0.04f, 0.06f), RCLICK, WAIT(2), EXPECT(menu_open, "the menu opens on empty space"),
    AT_TIP("Menu", "#menu Show all"), CLICK, WAIT(10), EXPECT(all_shown, "everything shown again"),

    CASE("menu: hide this element type, then show all"),
    DO(fit_view), WAIT(2), AT_MODEL, RCLICK, WAIT(2), AT_TIP("Menu", "#menu hide every"), CLICK, WAIT(10), EXPECT(menu_closed, "the menu closes"),
    AT_VIEW(0.04f, 0.06f), RCLICK, WAIT(2), AT_TIP("Menu", "#menu Show all"), CLICK, WAIT(10), EXPECT(all_shown, "everything shown again"),

    CASE("menu: clip here"),
    DO(fit_view), WAIT(2), AT_MODEL, RCLICK, WAIT(2), AT_TIP("Menu", "#menu Clip here"), CLICK, WAIT(3), EXPECT(clipped, "the clip plane is on"),
    DO(unclip), WAIT(2),

    CASE("clip plane: edges on the cut, through a node, through three nodes"),
    DO(clip_panel), WAIT(3), AT_TIP("Scene", "Draw the element edges on the filled cut"), CLICK, WAIT(2), EXPECT(clip_edges_on, "the cut's edges on"),
    AT_TIP("Scene", "Pick one node: the next click"), CLICK, WAIT(2), EXPECT(clip_arm_one, "a click on the model will place the plane"),
    AT_TIP("Scene", "Pick three nodes: click them"), CLICK, WAIT(2), EXPECT(clip_arm_three, "three clicks wait"),
    DO(clip_three_now), WAIT(3), EXPECT(clip_is_free, "the plane through three nodes, the circle known"),
    AT_TIP("Scene", "Back to a plane along the axis"), CLICK, WAIT(2), EXPECT(clip_is_axis, "an axis plane again"),
    DO(clip_done), WAIT(2),

    CASE("clip plane: saved under a name, ticked off and on, kept in the .ccxview, deleted"),
    DO(clip_panel), DO(clip_node_x), WAIT(3), AT_TIP("Scene", "#clip save"), CLICK, WAIT(2), EXPECT(csv_one, "plane 1 saved through the node, shown"),
    DO(clip_nudge), WAIT(2), EXPECT(csv_not_shown, "the plane moved: the saved one is not ticked"),
    AT_TIP("Scene", "#clip plane plane 1"), CLICK, WAIT(2), EXPECT(csv_shown, "ticked: back at the saved plane"),
    AT_TIP("Scene", "#clip plane plane 1"), CLICK, WAIT(2), EXPECT(csv_off, "unticked: the clip off, the plane kept"),
    EXPECT(csv_in_file, "in the model's .ccxview"), DO(csv_reread), WAIT(10), EXPECT(csv_back, "read back from it"),
    AT_TIP("Scene", "#clip del plane 1"), CLICK, WAIT(2), EXPECT(csv_none, "deleted"),
    DO(clip_done), WAIT(2),

    CASE("menu: look from +X"),
    AT_VIEW(0.04f, 0.06f), RCLICK, WAIT(2), DO(snapshot), AT_TIP("Menu", "#menu look +X"), CLICK, WAIT(2),
    EXPECT(menu_closed_turned, "the view turns, the menu closes"),
    AT_VIEW(0.04f, 0.06f), RCLICK, WAIT(2), AT_TIP("Menu", "#menu Fit"), CLICK, WAIT(2),

    CASE("menu: a box selection hidden from the menu"),
    DO(arm_box), AT_VIEW(0.3f, 0.3f), PRESS, AT_VIEW(0.5f, 0.5f), AT_VIEW(0.7f, 0.7f), RELEASE, WAIT(2), EXPECT(box_window, "a selection"),
    AT_VIEW(0.04f, 0.06f), RCLICK, WAIT(2), AT_TIP("Menu", "#menu Save the selection"), CLICK, WAIT(2), EXPECT(csv_saved, "the CSV holds the selection"),
    AT_VIEW(0.04f, 0.06f), RCLICK, WAIT(2), AT_TIP("Menu", "#menu Hide the"), CLICK, WAIT(10), EXPECT(sel_hidden, "the selection is hidden"),
    AT_VIEW(0.04f, 0.06f), RCLICK, WAIT(2), AT_TIP("Menu", "#menu Show all"), CLICK, WAIT(10), EXPECT(all_shown, "everything shown again"),
    PANELS_ANSWER,

    CASE("groups: the eye hides an element set, a second click shows it again"),
    DO(groups_open), WAIT(3), AT_TIP("Scene", "Hide this element set"), CLICK, WAIT(10), EXPECT(set_hidden, "the set is hidden"),
    AT_TIP("Scene", "Hidden: click to show"), CLICK, WAIT(10), EXPECT(sets_shown, "every set shown again"),
    DO(groups_close), WAIT(2), PANELS_ANSWER,

    CASE("groups: an element type's eye hides it, its second click shows it"),
    DO(groups_open), WAIT(3), AT_TIP("Scene", "Hide this element type"), CLICK, WAIT(10), EXPECT(type_hidden, "the type and its elements hidden"),
    AT_TIP("Scene", "Hidden: click to show this element type"), CLICK, WAIT(10), EXPECT(type_shown, "every element back"),

    CASE("groups: 'only' on an element set, then the panel's Show all"),
    DO(groups_open), WAIT(3), AT_TIP("Scene", "Show only the sets marked"), CLICK, WAIT(10), EXPECT(one_only, "one set marked 'only'"),
    AT_TIP("Scene", "Every element shown again"), CLICK, WAIT(10), EXPECT(nothing_hidden, "Show all clears it"),

    CASE("menu: 'only' on a set marks it in Groups, nothing hidden by hand; Show all from the menu"),
    DO(close_all), DO(fit_view), WAIT(2), AT_MODEL, RCLICK, WAIT(2), AT_TIP("Menu", "#menu only set"), CLICK, WAIT(10),
    EXPECT(one_only, "the set marked 'only', not an isolation by hand"),
    AT_VIEW(0.04f, 0.06f), RCLICK, WAIT(2), AT_TIP("Menu", "#menu Show all"), CLICK, WAIT(10), EXPECT(nothing_hidden, "the menu offers Show all and it clears the set"),

    CASE("show all: one click undoes every kind of hiding"),
    DO(hide_every_way), WAIT(10), DO(groups_open), WAIT(3), AT_TIP("Scene", "Every element shown again"), CLICK, WAIT(10),
    EXPECT(nothing_hidden, "types, sets 'only' and hidden, by hand: all back"),
    DO(close_all), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("labels: everywhere, the selection or the probed element, one at a time"),
    DO(labels_probe_only), WAIT(3), AT_TIP("Scene", "Only the box selection's nodes"), CLICK, WAIT(2),
    EXPECT(labels_on_selection, "the selection, the probed element's off"),
    AT_TIP("Scene", "Labels on every shown node"), CLICK, WAIT(2), EXPECT(labels_everywhere, "everywhere"),
    DO(ids_off), DO(close_all), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("colour by: a field picked in the tree takes the faces from the material colours (#26)"),
    DO(faces_by_material), WAIT(3), EXPECT(faces_still_material, "the faces by material"),
    AT_TIP("Scene", "#comp DISP"), CLICK, WAIT(3), EXPECT(faces_field_disp, "DISP picked: the faces show it"),
    DO(faces_by_material), WAIT(3), AT_TIP("Scene", "#comp STRESS von Mises"), CLICK, WAIT(3),
    EXPECT(faces_field_mises, "the field already chosen, clicked again: back on the faces"),
    DO(faces_by_material), WAIT(3), AT_TIP("Scene", "The faces show the groups' colours"), CLICK, WAIT(3),
    EXPECT(faces_field_mises, "the note's button shows the field"),

    CASE("colour by: a field from the top bar takes the faces from the group colours (#26)"),
    DO(picker_off), DO(faces_by_group), WAIT(3), AT_TIP("Toolbar", "The result field shown"), CLICK, WAIT(2), EXPECT(toolbar_popup, "the field list opens"),
    AT_POPUP("Toolbar", 0.5f, 0.15f), CLICK, WAIT(3), EXPECT(faces_field, "the field shows on the faces"),

    CASE("colour by: a mesh quality measure picked in material view shows (#26)"),
    DO(faces_by_material), DO(open_mesh), WAIT(3), AT_TIP("Mesh quality", "Longest over shortest edge"), CLICK, WAIT(3),
    EXPECT(faces_field_mesh, "aspect ratio on the faces"),
    DO(faces_end), WAIT(3), PANELS_ANSWER,

    CASE("linearization: a line kept, another shown, the kept one picked from the list, forgotten"),
    DO(lin_open), WAIT(3), AT_TIP("Path", "Keep this line"), CLICK, WAIT(2), EXPECT(lin_kept, "the line is kept, the list shows it"),
    DO(lin_other), WAIT(3), EXPECT(lin_other_shown, "another line is not a kept one"),
    AT_TIP("Path", "Kept stress classification lines"), CLICK, WAIT(2), EXPECT(lin_list_open, "the list of kept lines opens"),
    AT_POPUP("Path", 0.5f, 0.3f), CLICK, WAIT(3), EXPECT(lin_back, "the kept line is shown again"),
    AT_TIP("Path", "Forget this kept line"), CLICK, WAIT(2), EXPECT(lin_forgotten, "forgotten, the line still shown"),
    DO(lin_close), WAIT(2), PANELS_ANSWER,

    CASE("display: the UI size buttons shrink the interface and reset it"),
    DO(settings_open), WAIT(3), AT_TIP("Settings", "The whole interface a step smaller"), CLICK, WAIT(4), EXPECT(ui_smaller, "the UI shrinks"),
    AT_TIP("Settings", "Click: back to 100 %"), CLICK, WAIT(4), EXPECT(ui_normal, "back to 100 %"), DO(settings_close), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("glass panels: the switch shows the opacity slider, the slider moves it, the panels still answer"),
    DO(glass_reset), DO(settings_open), WAIT(3), AT_TIP("Settings", "The 3D view drawn behind"), CLICK, WAIT(3),
    EXPECT(glass_on, "glass panels on"), AT_TIP("Settings", "How opaque the panels are"), CLICK, WAIT(3),
    EXPECT(glass_slid, "the opacity follows the slider"),
    DO(glass_box_high), WAIT(2), AT_TIP("Settings", "How opaque the panels' fields"), CLICK, WAIT(3), EXPECT(glass_box_slid, "the fields' opacity follows"),
    AT_TIP("Settings", "How opaque the panels' buttons"), CLICK, WAIT(3), EXPECT(glass_btn_slid, "the buttons' opacity follows"),
    AT_TIP("Settings", "How opaque the section headers"), CLICK, WAIT(3), EXPECT(glass_hdr_slid, "the headers' opacity follows"),
    EXPECT(float_on, "floating panels by default"), DO(settings_close), DO(sections_open), WAIT(3), PANELS_ANSWER,
    DO(settings_open), WAIT(3), AT_TIP("Settings", "The panes as floating cards"), CLICK, WAIT(3),
    EXPECT(float_off, "floating panels off: the panes docked"), DO(settings_close), DO(sections_open), WAIT(3), PANELS_ANSWER,
    DO(settings_open), WAIT(3), AT_TIP("Settings", "The 3D view drawn behind"), CLICK, WAIT(3),
    EXPECT(glass_off, "glass panels off"), DO(glass_defaults), DO(settings_close), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("symbol sizes: thin crowded symbols"),
    DO(symbols_open), WAIT(3), AT_TIP("Scene", "Where supports or loads crowd"), CLICK, EXPECT(thin_on, "thinning turns on"),
    DO(thin_off), WAIT(2), PANELS_ANSWER,

    CASE("symbol sizes: masses and couplings coloured by the field"),
    DO(symbols_open), WAIT(3), AT_TIP("Scene", "Masses, springs and coupling lines coloured"), CLICK, EXPECT(symcol_off, "the symbols go back to their fixed colours"),
    DO(symcol_on), WAIT(2), PANELS_ANSWER,

    CASE("tips: the status bar's switch turns the tooltips off and on"),
    AT_TIP("Status", "Tooltips like this one"), CLICK, WAIT(2), EXPECT(tips_off, "tooltips are off"),
    CLICK, WAIT(2), EXPECT(tips_on, "tooltips are on again"), PANELS_ANSWER,

    CASE("about: opened from the status bar"),
    AT_TIP("Status", "Who made ccxview"), CLICK, WAIT(2), EXPECT(about_shown, "the About window opens"),
    AT_CLOSE("About"), CLICK, WAIT(2), EXPECT(about_gone, "About is closed"), PANELS_ANSWER,

    CASE("deck: opened from Groups, its steps listed"),
    DO(close_all), DO(groups_first), WAIT(3), AT_TIP("Scene", "The deck's steps and their times"), CLICK, WAIT(3),
    EXPECT(deck_shown, "the Deck window opens"),
    AT_CLOSE("Deck"), CLICK, WAIT(2), EXPECT(deck_gone, "Deck is closed"), DO(layers_first), WAIT(3), PANELS_ANSWER,

    CASE("mesh quality: the limits open, a limit answers"),
    DO(open_mesh), WAIT(5), AT_TIP("Mesh quality", "Set your own limits"), CLICK, WAIT(2),
    AT_TIP_X("Mesh quality", "The limit for every element type", 0.95f), CLICK, EXPECT(mesh_limit_set, "the aspect limit changes"),
    DO(mesh_limits_usual), WAIT(3), PANELS_ANSWER,

    CASE("imported geometry: listed in Groups; shown, opacity, scale list, colour, removed"),
    DO(stl_add), WAIT(3), EXPECT(stl_listed, "the STL is listed and shown"),
    AT_TIP("Scene", "Show this imported file"), CLICK, WAIT(2), EXPECT(stl_hidden, "its box hides it"),
    DO(stl_faint), WAIT(2), AT_TIP_X("Scene", "Opacity: 1 solid", 0.95f), CLICK, WAIT(2), EXPECT(stl_more_opaque, "the opacity slider answers"),
    AT_TIP("Scene", "Its lengths times this"), WAIT(30), CLICK, EXPECT(scene_popup, "the scale list opens"),
    AT_POPUP("Scene", 0.5f, 0.92f), CLICK, WAIT(2), EXPECT(stl_scaled, "a larger scale picked, the list closed"),
    AT_TIP("Scene", "Its colour"), CLICK, WAIT(2), EXPECT(scene_popup, "the colour picker opens"),
    AT_TIP("Scene", "Its colour"), CLICK, WAIT(2),
    AT_TIP("Scene", "Remove this file"), CLICK, WAIT(2), EXPECT(stl_gone, "the remove button takes it out"),
    DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("import STL (#23): the Groups button opens the browser for an STL, a pick adds a layer"),
    DO(stl_tree_open), WAIT(3), AT_TIP("Scene", "Add an STL file"), CLICK, WAIT(3), EXPECT(browser_for_stl, "the built-in browser opens to import an STL"),
    DO(browse_model_dir), WAIT(4), EXPECT(browser_lists_stl_only, "it lists the .stl, not the model's files"),
    AT_TIP("Open file", "#file tet.stl"), CLICK, WAIT(2), AT_TIP("Open file", "#browser open"), CLICK, WAIT(3),
    EXPECT(stl_picked, "the picked STL is listed as imported geometry, the browser closed"),
    DO(stl_tree_open), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("export tab: the File group's Compare button opens the browser for a second result"),
    DO(tab_export), WAIT(3), AT_TIP("Scene", "Open a second .frd of the same mesh"), CLICK, WAIT(3),
    EXPECT(browser_for_compare, "the built-in browser opens to pick the comparison"),
    AT_CLOSE("Open file"), CLICK, WAIT(2), EXPECT(browser_gone, "it closes"),
    DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("imported geometry under the cursor: the view turns about it and centres on it; the menu hides it"),
    DO(close_all), DO(pin_layer), WAIT(3), EXPECT(pin_under_cursor, "the point under the cursor lies on the pin"),
    EXPECT(pin_centred, "centre here (middle click, C) puts the pin's point in the middle"),
    DO(fit_view), WAIT(2), DO(at_pin), WAIT(2), RCLICK, WAIT(3), EXPECT(pin_menu, "the menu there offers to hide the pin"),
    DO(pin_hide), WAIT(2), EXPECT(pin_hidden_misses, "hidden, it is not under the cursor any more"),
    DO(pin_clear), WAIT(3), PANELS_ANSWER,
    CASE("file: forget post-processing deletes the model's .ccxview and opens it afresh"),
    DO(file_open), WAIT(3), AT_TIP("Scene", "Forget what was set up"), CLICK, WAIT(20), EXPECT(sidecar_gone, "the file is gone, the model open"),
    DO(file_close), WAIT(2), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("formulas: a formula is saved under a name, picked from the list and deleted"),
    DO(formulas_open), WAIT(3), AT_TIP("Scene", "A name for the formula above"), CLICK, WAIT(2), TYPE("t1"),
    AT_TIP("Scene", "Keep the formula in the box above"), CLICK, WAIT(3), EXPECT(formulas_one, "the library holds t1"),
    DO(formulas_other_formula), WAIT(2), AT_TIP("Scene", "S1 - S3"), CLICK, WAIT(3), EXPECT(formulas_picked, "the list applies it"),
    AT_TIP("Scene", "Remove the picked formula"), CLICK, WAIT(3), EXPECT(formulas_none, "Delete empties the library"),
    DO(formulas_end), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("export: the animation format is MP4, GIF or a PNG sequence; the report as .md and .pdf"),
    DO(export_open), WAIT(3), AT_TIP("Scene", "Animated GIF, 256 fixed colours"), CLICK, WAIT(2), EXPECT(export_gif, "GIF chosen"),
    AT_TIP("Scene", "Animated WebP: full colour"), CLICK, WAIT(2), EXPECT(export_webp, "WebP chosen"),
    AT_TIP("Scene", "One PNG per frame"), CLICK, WAIT(2), EXPECT(export_png, "PNG sequence chosen"),
    AT_TIP("Scene", "H.264 video: small files"), CLICK, WAIT(2), EXPECT(export_mp4, "MP4 chosen"),
    AT_TIP("Scene", "The model definition as a Markdown report"), CLICK, WAIT(3), EXPECT(report_saved, "the report is written beside the model"),
    AT_TIP("Scene", "The same report as a PDF"), CLICK, WAIT(3), EXPECT(report_pdf_saved, "and as a PDF"),
    DO(export_end), DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("report builder: a part left out, the isometric and three axis views in the PDF, the view put back"),
    DO(close_all), DO(rep_open), WAIT(3), EXPECT(rep_shown, "the Report builder opens"),
    AT_TIP("Report builder", "Node and element counts, the bounding box"), CLICK, WAIT(1), EXPECT(rep_mesh_off, "Mesh unticked"),
    AT_TIP("Report builder", "To <model>_report.pdf"), CLICK, WAIT(40), EXPECT(rep_pdf_pictures, "the PDF has the four pictures, no Mesh part"),
    DO(rep_end), WAIT(2), PANELS_ANSWER,

    CASE("ParaView export: a progress box, Cancel stops it and leaves no files"),
    DO(close_all), DO(pvd_start_held), WAIT(4), EXPECT(pvd_box, "the box shows while it runs"),
    AT_TIP("Exporting for ParaView", "Cancel: stop"), CLICK, WAIT(3), EXPECT(pvd_cancelled, "Cancel: the box is gone, no files"),
    DO(pvd_start_held), WAIT(4), EXPECT(pvd_box, "started again"),
    DO(key_esc), WAIT(3), EXPECT(pvd_cancelled, "Esc cancels too"),
    DO(pvd_end), PANELS_ANSWER,

    CASE("ParaView export: left alone it writes every increment and the .pvd"),
    DO(close_all), DO(pvd_start_free), WAIT(60), EXPECT(pvd_done, "the .pvd and the first increment exist"),
    DO(pvd_end), PANELS_ANSWER,

    CASE("a window closed by the program (OK, Escape), the panels still answer"),
    DO(open_formula), WAIT(3), AT_TITLE("Formula"), CLICK, DO(close_all), WAIT(1), PANELS_ANSWER,
    DO(open_units), WAIT(3), AT_TITLE("Units"), CLICK, DO(close_all), AT_TIP("Scene", TIP_EDGES),
    DO(snapshot), CLICK, EXPECT(edges_toggled, "the Edges box toggles at once"),

    CASE("a window dragged over the sidebar and closed there: the sidebar under it answers at once"),
    DO(open_units), WAIT(3), AT_TITLE("Units"), PRESS, AT_WIN("Scene", 0.6f, 0.3f), AT_WIN("Scene", 0.5f, 0.25f), RELEASE,
    EXPECT(units_over_sidebar, "Units follows the drag over the sidebar"),
    AT_CLOSE("Units"), CLICK, WAIT(1), EXPECT(units_gone, "Units is closed"),
    DO(snapshot), JUMP_TIP("Scene", TIP_EDGES), CLICK, EXPECT(edges_toggled, "the Edges box toggles"),
    DO(open_messages), WAIT(3), AT_TITLE("Messages"), PRESS, AT_WIN("Scene", 0.6f, 0.7f), AT_WIN("Scene", 0.5f, 0.65f), RELEASE,
    DO(snapshot), JUMP_TIP("Scene", TIP_MARKERS), CLICK, EXPECT(markers_toggled, "the Min / max box toggles beside the open window"),
    DO(close_all), DO(snapshot), JUMP_TIP("Scene", TIP_MARKERS), CLICK, EXPECT(markers_toggled, "the Min / max box toggles the frame it closed"),

    CASE("the view after a window closed over it: a drag turns the model at once"),
    DO(open_units), WAIT(3), AT_CLOSE("Units"), CLICK, EXPECT(units_gone, "Units is closed"),
    DO(snapshot), AT_VIEW(0.45f, 0.08f), PRESS, AT_VIEW(0.6f, 0.55f), AT_VIEW(0.7f, 0.6f), RELEASE, EXPECT(turned, "the camera turns"),

    CASE("two windows: closing the top one leaves the other and the panels usable"),
    DO(open_messages), WAIT(3), DO(open_units), WAIT(3), AT_CLOSE("Units"), CLICK, WAIT(2), EXPECT(units_gone, "Units is closed"),
    AT_CLOSE("Messages"), CLICK, WAIT(2), EXPECT(messages_gone, "Messages is closed"),
    PANELS_ANSWER,

    CASE("a window closed while a list of the toolbar is open"),
    DO(open_units), WAIT(3), AT_TIP("Toolbar", TIP_CMAP), CLICK, EXPECT(toolbar_popup, "the colour map list opens"),
    DO(close_all), WAIT(3), AT_VIEW(0.5f, 0.6f), CLICK,
    PANELS_ANSWER,

    CASE("a model and an STL dropped together: the model opens, the STL joins it as imported geometry"),
    DO(drop_model_and_pin), WAIT(10), EXPECT(pin_joined, "the model is open with pin.stl listed"),
    DO(pin_clear), WAIT(3), PANELS_ANSWER,

    CASE("contact: a model with a contact pair: its tick draws it or not; CONTACT CPRESS and the colouring agree"),
    DO(open_pair_model), WAIT(30), EXPECT(pair_model_open, "the contact sample is open with its pair"),
    DO(pair_fields_open), WAIT(3), EXPECT(pair_on, "the pair's slave nodes drawn"),
    AT_TIP("Scene", "Contact pair"), CLICK, WAIT(3), EXPECT(pair_off, "unticked: none drawn"),
    AT_TIP("Scene", "Contact pair"), CLICK, WAIT(3), EXPECT(pair_on, "ticked: drawn again"),
    DO(pick_cpress), WAIT(3), EXPECT(by_cpress, "CONTACT CPRESS in the tree colours the contact by pressure"),
    AT_TIP("Scene", "What colours the drawing"), CLICK, WAIT(2), EXPECT(scene_popup, "its list opens"),
    AT_POPUP("Scene", 0.5f, 0.1f), CLICK, WAIT(3), EXPECT(field_follows, "the model's CONTACT component follows the colouring"),
    DO(sections_open), WAIT(2), PANELS_ANSWER,

    CASE("reinforcement: REBAR's options in Fields, the cover answers"),
    DO(open_rebar_model), WAIT(30), EXPECT(rebar_model_open, "the shells sample is open with REBAR"),
    DO(rebar_usual), DO(rebar_options_open), WAIT(3),
    AT_TIP_X("Scene", "c: from each face", 0.95f), CLICK, WAIT(2), EXPECT(rebar_cover_up, "the cover changes"),
    DO(rebar_usual), DO(close_all), DO(sections_open), WAIT(3), PANELS_ANSWER,

    CASE("mesh quality on shells: measured on the .inp's quad8, not CalculiX's expanded hex20"),
    DO(open_shell_model), WAIT(30), EXPECT(shell_model_open, "the shellplate sample is open with its deck"),
    DO(shell_aspect), WAIT(5), EXPECT(shell_measured, "every element measured on its shell: aspect 1, quality 1, no shape factor"),
    DO(shell_done), DO(close_all), DO(sections_open), WAIT(3), PANELS_ANSWER,

    CASE("element-nodal results: Stress is one entry, the shell side and the averaging in Fields answer"),
    DO(open_en_model), WAIT(30), EXPECT(en_model_open, "the generated model is open, Stress shown with each element's own values"),
    EXPECT(en_one_entry, "STRESS, STRPOS and STRNEG are one Stress entry in the lists"),
    DO(en_options_open), WAIT(3),
    AT_TIP("Scene", "#shell side"), WAIT(30), CLICK, EXPECT(scene_popup, "the side list opens"),
    AT_POPUP("Scene", 0.5f, 0.5f), CLICK, WAIT(3), EXPECT(en_side_top, "top on both faces, the legend says so"),
    AT_TIP("Scene", "#elem avg"), WAIT(30), CLICK, EXPECT(scene_popup, "the averaging list opens"),
    AT_POPUP("Scene", 0.5f, 0.5f), CLICK, WAIT(3), EXPECT(en_avg_scalar, "averaging asked: no .inp, so not averaged, and Messages says why"),
    DO(en_end), WAIT(3), PANELS_ANSWER,

    CASE("element-nodal results: the top bar's shell side"),
    DO(en_tb_sides), WAIT(5),
    AT_TIP("Toolbar", "Shell stress side"), WAIT(30), CLICK, EXPECT(toolbar_popup, "the side list opens"),
    AT_POPUP("Toolbar", 0.5f, 0.9f), CLICK, WAIT(3), EXPECT(en_side_bottom, "bottom on both faces"),
    DO(en_tb_end), WAIT(3), PANELS_ANSWER,

    CASE("element-nodal results: the setting turns them off and on, found by search"),
    DO(search_clean), DO(key_ctrl_k), WAIT(3), TYPE("element-nodal"), WAIT(3),
    AT_TIP("Scene", "Offer and show results written per element"), CLICK, WAIT(4), EXPECT(en_is_off, "off: the file's fields are not offered"),
    AT_TIP("Scene", "Offer and show results written per element"), CLICK, WAIT(4), EXPECT(en_is_on, "on again: Stress shows"),
    DO(en_end), DO(search_clean), DO(close_all), DO(sections_open), WAIT(3), PANELS_ANSWER,

    CASE("samples: one opens with its field, deck and steps; the window generates it again with the same parameters"),
    DO(smp_open), WAIT(6), EXPECT(smp_is_open, "the lattice is open on its last increment"),
    AT_TIP("Scene", "Built-in models with their own parameters"), CLICK, WAIT(3), EXPECT(samples_shown, "the Samples button opens the window"),
    DO(open_samples), WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_again, "Generate builds it anew, the parameters kept"), PANELS_ANSWER,
    CLOSED_THEN_PANELS("Samples", open_samples, samples_gone),

    CASE("samples: every model of the window is generated by a click"),
    DO(close_all), DO(open_samples), WAIT(3),
    AT_TIP("Samples", "#sample gears"), CLICK, WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_on_gears, "gears is open"),
    AT_TIP("Samples", "#sample turbine"), CLICK, WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_on_turbine, "turbine is open"),
    AT_TIP("Samples", "#sample flange"), CLICK, WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_on_flange, "flange is open"),
    AT_TIP("Samples", "#sample crush"), CLICK, WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_on_crush, "crush is open"),
    AT_TIP("Samples", "#sample debond"), CLICK, WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_on_debond, "debond is open"),
    AT_TIP("Samples", "#sample wing"), CLICK, WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_on_wing, "wing is open"),
    AT_TIP("Samples", "#sample bridge"), CLICK, WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_on_bridge, "bridge is open"),
    AT_TIP("Samples", "#sample plate"), CLICK, WAIT(2), AT_TIP("Samples", "Build this model and open it"), CLICK, WAIT(6), EXPECT(smp_on_plate, "plate is open"),
    DO(close_all), WAIT(2), PANELS_ANSWER,

    CASE("Play: the view turns under the mouse while the steps run"),
    DO(close_all), DO(play_gears), WAIT(6), EXPECT(smp_on_gears, "the gears are open"), DO(play_go), WAIT(10), EXPECT(play_moved, "the steps run"),
    AT_VIEW(0.5f, 0.5f), PRESS, WAIT(1), AT_VIEW(0.6f, 0.55f), WAIT(2), EXPECT(play_turned, "the drag turns the view, still playing"), RELEASE, WAIT(1),
    DO(play_stop), WAIT(2), PANELS_ANSWER,

    CASE("samples: the setting hides them, found by search"),
    DO(search_clean), DO(key_ctrl_k), WAIT(3), TYPE("samples in the empty"), WAIT(3),
    AT_TIP("Scene", "The sample models offered in the empty"), CLICK, WAIT(3), EXPECT(smp_list_off, "off"),
    DO(settings_to_samples), WAIT(3), AT_TIP("Settings", "The sample models offered in the empty"), CLICK, WAIT(3), EXPECT(smp_list_on, "on again"),
    DO(search_clean), DO(close_all), WAIT(2), PANELS_ANSWER,

    { OP_END }
};

/* ---- the run ---------------------------------------------------------------------- */
void ui_test_start(const char* dir, void (*send_event)(const sapp_event*)) {
    T.on = true; T.dir = dir; T.send = send_event;
}
bool ui_test_on(void) { return T.on; }
int  ui_test_result(void) { return T.done ? T.failed : -1; }
const char* ui_test_shot(void) {
    if (!T.shot) return NULL;
    T.shot = false;
    return T.shot_path;
}

/* the point a step aims at; false when its window or widget is not there */
static bool target(struct nk_context* ctx, const step* s, float* x, float* y) {
    const struct nk_style* st = &ctx->style;
    if (s->op == OP_AT_VIEW) { *x = G.vp_x + s->x * G.vp_w; *y = G.vp_y + s->y * G.vp_h; return true; }
    if (s->op == OP_AT_MODEL) {                 /* a point of the view that lies on the model, the nearest to its middle */
        float best = 1e30f;
        for (int j = 1; j < 16; j++) for (int i = 1; i < 16; i++) {
            float px = G.vp_x + G.vp_w * i / 16.f, py = G.vp_y + G.vp_h * j / 16.f, d2 = (i - 8.f) * (i - 8.f) + (j - 8.f) * (j - 8.f);
            v3 p; bool on = false;
            if (d2 < best && app_cursor_point(px, py, &p, &on) && on) { best = d2; *x = px; *y = py; }
        }
        if (best > 1e29f) fail("no point of the view lies on the model");
        return best < 1e29f;
    }
    if (s->op == OP_AT_TIP) {
        const mark* m = find_mark(s->a, s->b);
        struct nk_window* w = m ? win_of(ctx, m->win) : NULL;
        if (!w) { fail("no widget with the tooltip '%s' in '%s'", s->b, s->a ? s->a : "any window"); return false; }
        *x = m->r.x + m->r.w * (s->x > 0 ? s->x : 0.5f); *y = m->r.y + m->r.h * 0.5f;
        struct nk_rect wb = m->pop && w->popup.win && w->popup.active ? w->popup.win->bounds : w->bounds;
        if (!NK_INBOX(*x, *y, wb.x, wb.y, wb.w, wb.h)) {
            fail("the widget '%s' is scrolled out of '%s'", s->b, m->win);
            return false;
        }
        return true;
    }
    struct nk_window* w = win_of(ctx, s->a);
    if (!w) { fail("no window '%s'", s->a); return false; }
    struct nk_rect b = w->bounds;
    if (s->op == OP_AT_POPUP) {
        if (!w->popup.win || !w->popup.active) { fail("no open list in '%s'", s->a); return false; }
        b = w->popup.win->bounds;
    }
    if (s->op == OP_AT_CLOSE || s->op == OP_AT_TITLE) {     /* the header: its close button at the right end, its title */
        float h = st->font->height + 2 * st->window.header.padding.y + 2 * st->window.header.label_padding.y;
        *x = s->op == OP_AT_CLOSE ? b.x + b.w - st->window.header.padding.x - h * 0.5f : b.x + b.w * 0.3f;
        *y = b.y + h * 0.5f;
        return true;
    }
    *x = b.x + s->x * b.w; *y = b.y + s->y * b.h;
    return true;
}

/* UI_TEST_ONLY="part|part": only the cases whose name holds one of the parts (a rerun of the failed ones) */
static bool case_wanted(const char* name) {
    static char buf[4096];
    const char* f = cv_getenv("UI_TEST_ONLY", buf, sizeof buf);
    if (!f || !*f) return true;
    while (*f) {
        const char* e = strchr(f, '|');
        size_t n = e ? (size_t)(e - f) : strlen(f);
        for (const char* p = name; n && *p; p++) if (!strncmp(p, f, n)) return true;
        if (!e) break;
        f = e + 1;
    }
    return false;
}

/* UI_TEST_SHARD="2/8": the second of eight runs of consecutive cases (scripts/ui-test.sh runs them side by side) */
static bool case_in_shard(const step* at) {
    static int k, n, total;
    if (!n) {
        char buf[64];
        const char* e = cv_getenv("UI_TEST_SHARD", buf, sizeof buf);
        if (!e || sscanf(e, "%d/%d", &k, &n) != 2 || n < 1 || k < 1 || k > n) { k = n = 1; }
        for (const step* s = script; s->op != OP_END; s++) total += s->op == OP_CASE;
    }
    int i = 0;
    for (const step* s = script; s != at; s++) i += s->op == OP_CASE;
    return i * n / total == k - 1;
}

static void next_case(void) {
    while (script[T.pc].op != OP_CASE && script[T.pc].op != OP_END) T.pc++;
}

/* Once a frame, before the frame's input goes to Nuklear: check the frame before,
   then send the next step's events. ctx is NULL until the first frame is drawn. */
void ui_test_frame(struct nk_context* ctx) {
    if (!T.on || T.done || !ctx || !G.loaded || app_busy()) return;
    T.frame++;
    g_ctx = ctx;
    check_always(ctx);
    if (T.case_failed && script[T.pc].op != OP_CASE) next_case();
    while (T.wait == 0) {
        const step* s = &script[T.pc];
        float x = 0, y = 0;
        if (T.case_failed && s->op != OP_CASE && s->op != OP_END) { next_case(); continue; }
        switch (s->op) {
        case OP_END:
            if (T.name && !T.case_failed) fprintf(stderr, "ok    %s\n", T.name);
            fprintf(stderr, "ui-test: %d cases, %d failed\n", T.cases, T.failed);
            T.done = true;
            n_marks = 0;
            return;
        case OP_CASE:                           /* every case starts from the same state */
            if (!T.resetting && !(case_wanted(s->a) && case_in_shard(s))) {
                if (T.name && !T.case_failed) fprintf(stderr, "ok    %s\n", T.name);
                T.name = NULL; T.pc++; next_case(); continue;
            }
            if (!T.resetting) {
                if (T.name && !T.case_failed) fprintf(stderr, "ok    %s\n", T.name);
                T.name = s->a; T.cases++; T.case_failed = false; T.phase = 0;
            }
            for (int b = 0; b < 3; b++) release(b);
            close_all(ctx);
            G.panel_tab = CV_PTAB_MODEL; G.show_settings = false;      /* the panel's first tab; a case switches */
            if (!cv_has_env("UI_TEST_RENDER")) G.render_view = false;       /* the plain view: shadows and AO cost most of a software-drawn frame */
            G.ui_rail = G.ui_field_picker = true;                      /* as by default; a case turns them off */
            move_to(G.vp_x + G.vp_w * 0.5f, G.vp_y + G.vp_h * 0.6f);
            if (!T.resetting && any_popup(ctx)) {       /* a list left open: a click beside it closes it */
                press(0); T.pressed = false; T.resetting = true; n_marks = 0;
                return;
            }
            T.resetting = false; T.wait = 4;
            break;
        case OP_AT_TIP: case OP_AT_WIN: case OP_AT_POPUP: case OP_AT_CLOSE: case OP_AT_TITLE: case OP_AT_VIEW: case OP_AT_MODEL:
            if (target(ctx, s, &x, &y)) { move_to(x, y); T.wait = s->n ? 0 : 2; }    /* n: the next step in the same frame */
            break;
        case OP_CLICK:                          /* down in one frame, up in the next, as a hand does */
            if (T.phase == 0) { press(s->n); T.phase = 1; n_marks = 0; return; }
            release(s->n); T.phase = 0; T.wait = 2;
            break;
        case OP_PRESS:   press(s->n); T.wait = 1; break;
        case OP_RELEASE: release(s->n); T.wait = 2; break;
        case OP_WHEEL:   send(SAPP_EVENTTYPE_MOUSE_SCROLL, 0, s->y); T.wait = 1; break;
        case OP_TYPE:                           /* one character a frame */
            if (s->b[T.phase]) {
                char ch = s->b[T.phase];
                sapp_event ev = { .type = SAPP_EVENTTYPE_CHAR, .frame_count = T.frame, .char_code = (uint32_t)(unsigned char)ch,
                                  .mouse_x = T.mx, .mouse_y = T.my, .window_width = sapp_width(), .window_height = sapp_height(),
                                  .framebuffer_width = sapp_width(), .framebuffer_height = sapp_height() };
                if (ch == '\n' || ch == '\b') {      /* Enter, Backspace: as keys */
                    ev.type = SAPP_EVENTTYPE_KEY_DOWN; ev.char_code = 0;
                    ev.key_code = ch == '\n' ? SAPP_KEYCODE_ENTER : SAPP_KEYCODE_BACKSPACE;
                    T.send(&ev);
                    ev.type = SAPP_EVENTTYPE_KEY_UP;
                }
                T.send(&ev);
                T.phase++;
                n_marks = 0;
                return;
            }
            T.phase = 0; T.wait = 2;
            break;
        case OP_WAIT:    T.wait = s->n; break;
        case OP_DO:      s->fn(ctx); break;
        case OP_EXPECT:  if (!s->ok(ctx)) fail("expected: %s", s->b); break;
        }
        T.pc++;
    }
    T.wait--;
    n_marks = 0;                                /* the frame about to be laid out reports them again */
}
