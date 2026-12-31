/* app_settings.c -- what survives a restart: window size, UI zoom and theme,
   the layer, colour, camera and export choices, which panel sections are open,
   the last folder and the recent files. One INI (see cfg.h) beside the
   executable, written in sections with a comment header each. Every key has a
   default, so a missing file or a hand-edited one just falls back; a value out
   of range keeps the default.

   What belongs to one model (camera, mirror, replicate, clip, crop, the chosen
   field, sets, paths, kept lines) is in its <model>.ccxview instead (app_sidecar.c). */
#include <stdarg.h>
#include <math.h>
#include "app_int.h"
#include "web.h"
#include "cfg.h"
#include "ui.h"
#include "quality.h"
#include "app_fail.h"
#include "cpal.h"
#include "tbtext.h"

static cv_cfg C;
static bool   loaded;

/* ---- the settings that map one-to-one onto fields of G, in file order -------- */

typedef struct {
    const char* key;       /* the section title for kind '#' */
    char        kind;      /* 'b' bool, 'i' int, 'f' float, 'a' corner anchor (anchor.h), 's' text (hi: its size),
                              't' the title block's text: escaped (tbtext.h), over key, key_2 ... when long, '#' section header */
    void*       p;
    float       lo, hi;    /* accepted range (lo < hi); outside it the default stays */
} setting;

#define SEC(t)            { t, '#', NULL, 0, 0 }
#define B(k)              { #k, 'b', &G.k, 0, 0 }
#define I(k, a, b)        { #k, 'i', &G.k, a, b }
#define F(k, a, b)        { #k, 'f', &G.k, a, b }
#define TREE(name, t)     { "open_" name, 'i', &G.tree[t], 0, 1 }
#define TB(name, k)       { "title_" name, 'b', &G.title_line[k], 0, 0 }
#define TBFREE(i)         { "title_label" #i, 's', G.title_free[i - 1][0], 0, 64 }, { "title_text" #i, 's', G.title_free[i - 1][1], 0, 64 }
#define UNIT(name, q)     { "unit_in_" name, 'i', &G.unit_in[q], -1, 64 }, { "unit_" name, 'i', &G.unit_show[q], -1, 64 }

static const setting S[] = {
    SEC("Layers"),
    B(show_faces), I(faces_mode, 0, FM_N - 1), B(show_edges), B(edges_field), B(edges_auto), B(show_outline), F(outline_angle, 0.1f, 180), B(mid_faces),
    B(show_nodes), B(nodes_field), F(point_size, 0.5f, 64), B(gp_colored), F(gp_size, 0.5f, 256), B(nodal_recovery), F(avg_pct, 0, 100), B(avg_across_materials), B(en_on), I(en_avg, 0, CV_EN_AVG_N - 1), I(en_side, 0, CV_EN_SIDE_N - 1),
    B(show_bc), B(show_loads), F(bc_scale, 0.01f, 100), F(load_scale, 0.01f, 100),
    B(sym_auto), F(sym_size, 0, 1e30f), F(sym_thick, 0.1f, 10), B(sym_thin), B(sym_field),
    B(show_disc), B(show_links), B(show_hl), F(hl_size, 0.5f, 64), B(show_removed), F(model_alpha, 0, 1),
    B(cel_show), B(cel_master), B(cel_surfs), B(cel_front), I(cel_pick, -1, 100000),
    I(cel_draw, 0, CV_CDRAW_N - 1), I(cel_by, 0, CV_CBY_N - 1), B(cel_closed), B(cel_open), B(cel_true),
    F(cel_gap_max, 0, 1e30f), F(cel_pen_max, 0, 1e30f), F(cel_tol, 0, 1e30f), F(cel_near, 0, 1e30f), F(cel_lo, 0, 1e30f), F(cel_hi, 0, 1e30f),
    F(cel_alpha, 0, 1), F(cel_ccx_alpha, 0, 1), F(cel_min, 0, 1e30f), B(cel_edges), I(tie_nodes, 0, 3), B(contact_key), { "ckey_pos", 'a', &G.ckey_pos, 0, 0 },
    B(vec_colored), F(vec_pct, 0.01f, 100),
    I(tensor_style, 0, CV_GLYPH_N - 1), B(tensor_colored), F(tensor_scale, 0.01f, 100),
    I(traj_which, 0, 2), F(traj_spacing, 0.2f, 50), F(geo_size, 0.5f, 64), B(show_markers), B(show_ghost), { "oor_above", 'i', &G.oor_mode[0], 0, 3 }, { "oor_below", 'i', &G.oor_mode[1], 0, 3 },
    { "oor_above_r", 'f', &G.oor_rgb[0][0], 0, 1 }, { "oor_above_g", 'f', &G.oor_rgb[0][1], 0, 1 }, { "oor_above_b", 'f', &G.oor_rgb[0][2], 0, 1 },
    { "oor_below_r", 'f', &G.oor_rgb[1][0], 0, 1 }, { "oor_below_g", 'f', &G.oor_rgb[1][1], 0, 1 }, { "oor_below_b", 'f', &G.oor_rgb[1][2], 0, 1 },
    SEC("Colours and legend"),
    I(cmap, 0, CV_CMAP_N - 1), I(bands, 0, 64), B(center_zero), B(legend_reverse), B(legend_grey),
    I(legend_fmt, 0, 2), I(legend_decimals, 0, 9), B(hide_legend), B(legend_box),
    SEC("Units: the model's system; each quantity in the file (unit_in_, -1: the system's) and shown in (unit_, -1: as input)"),
    I(units, 0, CV_SYS_N - 1),
    UNIT("length", CV_Q_LEN), UNIT("stress", CV_Q_STRESS), UNIT("force", CV_Q_FORCE), UNIT("temperature", CV_Q_TEMP),
    UNIT("strain", CV_Q_STRAIN), UNIT("velocity", CV_Q_VELO), UNIT("acceleration", CV_Q_ACC),
    UNIT("energy_density", CV_Q_ENERGY_D), UNIT("heat_flux", CV_Q_FLUX), UNIT("power", CV_Q_POWER),
    UNIT("energy", CV_Q_ENERGY), UNIT("mass_flow", CV_Q_MASSFLOW), UNIT("volume", CV_Q_VOLUME), UNIT("mass", CV_Q_MASS),
    UNIT("force_per_width", CV_Q_FORCE_LEN), UNIT("moment_per_width", CV_Q_MOMENT_LEN),
    UNIT("area_per_width", CV_Q_AREA_LEN),
    SEC("Failure field: criterion (0 max stress .. 6 LaRC05, 7 von Mises, 8 Tresca, 9 Mohr), shown (0 exposure, 1 RF, 2 FI, 3 mode, 4 angle, 5 fibre, 6 matrix)"),
    I(fail_crit, 0, CV_FC_N - 1), I(fail_out, 0, CV_FO_N - 1),
    SEC("Reinforcement of concrete shells (the REBAR field), in the model's units: fcd and fyd (MPa with N, mm), the cover to the bars' centroid (mm)"),
    F(rebar_fcd, 1e-12f, 1e30f), F(rebar_fyd, 1e-12f, 1e30f), F(rebar_cover, 1e-12f, 1e30f),
    SEC("Mesh quality field: 0 size, 1 shortest edge, 2 longest edge, 3 aspect ratio, 4 scaled Jacobian, 5 Jacobian ratio, 6 skewness, 7 smallest angle, 8 largest angle, 9 warpage, 10 shape factor"),
    I(mesh_q, 0, CV_MQ_N - 1), F(mesh_warn_pct, 0, 100), B(mesh_deformed),
    SEC("Labels on the model: the kinds as bits (2 node id, 4 element id, 8 node value, 16 element value, 32 sets, 64 couplings, 128 loads, 256 supports, 512 materials, 1024 Gauss value, 2048 Gauss id), size px, gap px, colours; measurements' labels (meas_show: 0 undeformed -> deformed, 1 undeformed, 2 deformed)"),
    { "label_kinds", 'i', &G.label_kinds, 0, (1 << CV_LABEL_N) - 1 }, I(minmax_n, 1, 100), F(label_px, 6, 48), F(label_spacing, 0, 400), B(label_sel_only), B(label_probe_only), B(label_front),
    { "label_r", 'f', &G.label_rgb[0], 0, 1 }, { "label_g", 'f', &G.label_rgb[1], 0, 1 }, { "label_b", 'f', &G.label_rgb[2], 0, 1 },
    { "label_box_r", 'f', &G.label_box_rgba[0], 0, 1 }, { "label_box_g", 'f', &G.label_box_rgba[1], 0, 1 },
    { "label_box_b", 'f', &G.label_box_rgba[2], 0, 1 }, { "label_box_a", 'f', &G.label_box_rgba[3], 0, 1 },
    I(meas_show, 0, 2),
    SEC("Mesh quality limits, for every element type (0: the usual one per type)"),
    { "mq_lim_aspect", 'f', &G.mq_lim[CV_MQ_ASPECT], 0, 1000 }, { "mq_lim_sjac", 'f', &G.mq_lim[CV_MQ_SJAC], -1, 1 },
    { "mq_lim_jratio", 'f', &G.mq_lim[CV_MQ_JRATIO], 0, 1 }, { "mq_lim_skew", 'f', &G.mq_lim[CV_MQ_SKEW], 0, 1 },
    { "mq_lim_anglemin", 'f', &G.mq_lim[CV_MQ_ANGLE_MIN], 0, 90 }, { "mq_lim_anglemax", 'f', &G.mq_lim[CV_MQ_ANGLE_MAX], 0, 180 },
    { "mq_lim_warp", 'f', &G.mq_lim[CV_MQ_WARP], 0, 90 }, { "mq_lim_shape", 'f', &G.mq_lim[CV_MQ_SHAPE], 0, 1 },
    SEC("Legend and axes gizmo: view corner (tl tr bl br), gap x, gap y; auto = default place"),
    { "legend_pos", 'a', &G.legend_pos, 0, 0 }, { "gizmo_pos", 'a', &G.gizmo_pos, 0, 0 },
    SEC("Title block: on, its lines (1 shown), the date of the result file (0: today), three free lines, its place, "
        "the date's strftime format, the text edited by hand (1) and that text (\\n between lines, in title_text, title_text_2 ...)"),
    B(title_on), TB("heading", CV_TB_TITLE), TB("file", CV_TB_FILE), TB("solver", CV_TB_SOLVER), TB("analysis", CV_TB_ANALYSIS),
    TB("step", CV_TB_STEP), TB("scale", CV_TB_SCALE), TB("units", CV_TB_UNITS), TB("user", CV_TB_USER), TB("date", CV_TB_DATE),
    B(title_file_date), TBFREE(1), TBFREE(2), TBFREE(3), { "title_pos", 'a', &G.title_pos, 0, 0 },
    { "title_date_fmt", 's', G.title_date_fmt, 0, sizeof G.title_date_fmt }, B(title_hand),
    { "title_text", 't', G.title_text, 0, sizeof G.title_text },
    SEC("Camera"),
    B(up_z), B(orbit_free), B(orbit_cursor), B(orbit_box), B(zoom_cursor), B(wheel_invert), B(show_pivot),
    { "cam_ortho", 'b', &G.cam.ortho, 0, 0 }, F(fly_speed, 0.005f, 10),
    I(fly_clip, 0, 2), F(fly_clip_depth, 0, 0.2f), B(tips), B(sel_visible), B(sel_mark_max), B(sel_mark_min), B(sel_filters),
    { "sel_open_pick", 'b', &G.sel_open[CV_SELG_PICK], 0, 0 }, { "sel_open_names", 'b', &G.sel_open[CV_SELG_NAMES], 0, 0 },
    { "sel_open_use", 'b', &G.sel_open[CV_SELG_USE], 0, 0 }, { "sel_open_named", 'b', &G.sel_open[CV_SELG_NAMED], 0, 0 },
    SEC("Each model's post-processing (views, sets, paths, lines) kept in <model>.ccxview beside it: 1 on, 0 off"),
    B(sidecar),
    SEC("Draw only when something changes (0: every frame, if a driver misbehaves)"),
    B(idle_redraw), B(edit_blink), I(max_fps, 0, 1000), I(panel_tab, 0, CV_PTAB_N - 1),
    SEC("Glass panels: the 3D view behind the panels too, their opacity 0.2..1, their fields', buttons' and"),
    SEC("headers' opacity; floating: the panes as cards with a gap round them"),
    B(ui_glass), B(tidy_ui), F(ui_glass_alpha, 0.2f, 1), F(ui_glass_boxes, 0.2f, 1), F(ui_glass_buttons, 0.2f, 1),
    F(ui_glass_headers, 0.2f, 1), B(ui_float),
    SEC("Command palette: Ctrl+K opens it in the middle of the window (0: Ctrl+K goes to the panel's search box)"),
    B(ui_palette),
    SEC("Icon rail: the left panel's tabs as icons at the window's edge (0: a text strip); field picker: the top"),
    SEC("bar's field and component as one button with search (0: two lists)"),
    B(ui_rail), B(ui_field_picker),
    SEC("Modern widgets: switches, segmented choices, chips, sliders with their value inside (0: Nuklear's own)"),
    B(ui_modern),
    SEC("3D mouse (SpaceMouse): on, sensitivity, 1: lift / push down zooms (0: forward / back), reverse per axis"),
    SEC("(pan x, pan y, zoom, tilt, spin, roll), lock rotation / pan and zoom, dominant axis only, dead zone in %"),
    B(ndof_on), F(ndof_speed, 0.05f, 20), B(ndof_zoom_lift),
    { "ndof_flip_panx", 'b', &G.ndof_flip[0], 0, 0 }, { "ndof_flip_pany", 'b', &G.ndof_flip[1], 0, 0 },
    { "ndof_flip_zoom", 'b', &G.ndof_flip[2], 0, 0 }, { "ndof_flip_tilt", 'b', &G.ndof_flip[3], 0, 0 },
    { "ndof_flip_spin", 'b', &G.ndof_flip[4], 0, 0 }, { "ndof_flip_roll", 'b', &G.ndof_flip[5], 0, 0 },
    B(ndof_lock_rot), B(ndof_lock_pan), B(ndof_dominant), F(ndof_dead, 0, 30),
    SEC("Display"),
    B(render_view), B(plain_shading), B(shading), B(hide_axes), I(gizmo_style, 0, CV_GIZMO_N - 1), F(gizmo_size, 0.5f, 2.5f), F(gizmo_opacity, 0.2f, 1), B(gizmo_cube_axes), B(clip_cap), B(clip_edges),
    I(look, 0, 1), I(render_samples, 1, 4096), B(look_ao), B(look_ao_moving), B(look_smooth), B(look_floor), B(look_shadow), F(look_ao_radius, 0.001f, 0.5f), F(look_ao_strength, 0, 1),
    F(look_exposure, 0.2f, 4), { "look_mats", 's', G.look_mats, 0, sizeof G.look_mats },
    I(bg_mode, 0, 4),
    { "bgr", 'f', &G.bg[0], 0, 1 }, { "bgg", 'f', &G.bg[1], 0, 1 }, { "bgb", 'f', &G.bg[2], 0, 1 },
    SEC("Deformation and animation"),
    B(deform_auto), B(t0_frame), B(view_anim), F(view_anim_sec, 0.1f, 1.5f), I(anim_mode, 0, 1), F(anim_period, 0.2f, 20), F(fps, 0.1f, 60), I(play_mode, 0, 2), B(play_all_frames),
    B(smooth_steps), B(sample_list), B(wheel_steps), I(interp_n, 1, 60), F(interp_sec, 0.1f, 10), B(interp_snap), B(interp_ticks), B(interp_modes),
    SEC("Export"),
    I(exp_kind, 0, 1), B(exp_video), B(exp_gif), B(exp_webp), I(exp_webp_q, 1, 100), B(pic_webp), I(exp_cycles, 1, 20), I(exp_fps, 1, 60), B(exp_lock_range),
    I(pic_quality, 0, 1), I(pic_look, 0, 2), B(pic_floor), B(pic_shadow), B(pic_ao), I(pic_backdrop, 0, 4), I(pic_bg, 0, 2),
    B(pic_legend), B(pic_axes), B(pic_title), B(pic_tags), B(pic_markers),
    I(rep_skip, 0, 511), I(rep_pics, 0, 31), B(rep_pdf),
    SEC("Panes: the Scene (left) and the Inspector (right) shown, their widths in pixels at scale 1"),
    B(scene_on), F(scene_w, 120, 2000), B(insp_on), F(insp_w, 120, 2000),
    SEC("What a click in the view probes and a pick selects, a bit each: 1 a node, 2 an element, 4 a face, 8 an edge; its tag in the view (what, the value); "
        "the Inspect groups on the tag, a bit each: 1 face, 2 edge, 4 components, 8 node, 16 element, 32 failure and mesh, "
        "64 element nodes, 128 selection"),
    I(pick_kinds, 1, (1 << CV_PK_N) - 1), B(probe_tag), B(probe_avg), B(probe_id_only), B(probe_show_avg_nodes), B(probe_node_val_color), B(probe_hover_preview), B(probe_tag_pin_icon), B(probe_tag_val_color), I(tag_groups, 0, (1 << CV_TAG_N) - 1),
    SEC("Panel sections: open (1) or closed (0)"),
    TREE("layers", CV_TREE_LAYERS), TREE("groups", CV_TREE_GROUPS), TREE("fields", CV_TREE_FIELDS),
    TREE("view", CV_TREE_VIEW), TREE("camera", CV_TREE_CAMERA), TREE("colours", CV_TREE_COLOURS),
    TREE("display", CV_TREE_DISPLAY), TREE("mirror", CV_TREE_MIRROR), TREE("replicate", CV_TREE_REPLICATE),
    TREE("clip", CV_TREE_CLIP), TREE("file", CV_TREE_FILE), TREE("export", CV_TREE_EXPORT),
    TREE("symbols", CV_TREE_SYMBOLS), TREE("cyclic", CV_TREE_CYCLIC), TREE("labels", CV_TREE_LABELS), TREE("import", CV_TREE_IMPORT),
    TREE("contact", CV_TREE_CONTACT), TREE("render", CV_TREE_RENDER), TREE("keys", CV_TREE_KEYS),
    SEC("Feature search: the features pinned to the top bar (ids, comma separated) and the last ones used, newest first"),
    { "toolbar_pins", 's', G.toolbar_pins, 0, sizeof G.toolbar_pins }, { "cmd_recent", 's', G.cmd_recent, 0, sizeof G.cmd_recent },
};
enum { NS = sizeof S / sizeof S[0] };

#undef SEC
#undef B
#undef I
#undef F
#undef TREE
#undef TB
#undef TBFREE
#undef UNIT

/* keys written apart from the table; settings_ver records the migrations below as run */
static const char* const OTHER[] = { "window_w", "window_h", "ui_zoom", "ui_font", "ui_pixel_font", "ui_theme", "last_dir", "settings_ver" };
enum { CFG_VERSION = 1 };     /* bump when an old saved default must be cleared once */

static bool in_range(const setting* e, float v) { return e->kind == 's' || !(e->lo < e->hi) || (v >= e->lo && v <= e->hi); }

static bool parse_bool(const char* v) {
    return atoi(v) != 0 || !strcmp(v, "true") || !strcmp(v, "yes") || !strcmp(v, "on");
}

/* value text -> the field; false when out of range (the field keeps its value) */
static bool set_from_text(const setting* e, const char* v) {
    switch (e->kind) {
    case 'b': *(bool*)e->p = parse_bool(v); return true;
    case 'i': { int x = atoi(v); if (!in_range(e, (float)x)) return false; *(int*)e->p = x; return true; }
    case 'f': { float x = (float)atof(v); if (x != x || !in_range(e, x)) return false; *(float*)e->p = x; return true; }
    case 'a': return cv_anchor_parse(v, (cv_anchor*)e->p, 10);
    case 's': snprintf((char*)e->p, (size_t)e->hi, "%s", v); return true;
    case 't': cv_tb_unescape(v, (char*)e->p, (size_t)e->hi); G.title_hand = true; return true;     /* typed: --opt */
    }
    return false;
}

enum { PIECE = 1000 };     /* a 't' value's piece per key, under the ini's 1024 */

/* a 't' key's pieces joined: key, key_2, key_3 ...; NULL when absent (malloc'd) */
static char* get_pieces(const char* key) {
    const char* v = cv_cfg_get(&C, key, NULL);
    if (!v) return NULL;
    size_t n = strlen(v);
    char* s = malloc(n + 1);
    if (!s) return NULL;
    memcpy(s, v, n + 1);
    for (int k = 2;; k++) {
        char kk[80];
        snprintf(kk, sizeof kk, "%s_%d", key, k);
        const char* p = cv_cfg_get(&C, kk, NULL);
        if (!p) break;
        size_t m = strlen(p);
        char* t = realloc(s, n + m + 1);
        if (!t) break;
        s = t; memcpy(s + n, p, m + 1); n += m;
    }
    return s;
}

static void get_one(const setting* e) {
    if (e->kind == 't') {
        char* v = get_pieces(e->key);
        if (v) cv_tb_unescape(v, (char*)e->p, (size_t)e->hi);
        free(v);
        return;
    }
    const char* v = cv_cfg_get(&C, e->key, NULL);
    if (v) set_from_text(e, v);
}

static void put_one(const setting* e) {
    switch (e->kind) {
    case 'b': cv_cfg_set_bool(&C, e->key, *(bool*)e->p || (G.render_view_forced && e->p == &G.render_view)); break;
    case 'i': cv_cfg_set_int(&C, e->key, *(int*)e->p); break;
    case 'f': cv_cfg_set_float(&C, e->key, *(float*)e->p); break;
    case 's': cv_cfg_set(&C, e->key, (const char*)e->p); break;
    case 't': {                     /* escaped, in pieces that the ini neither trims nor cuts */
        size_t cap = 2 * (size_t)e->hi + 8;
        char* t = malloc(cap);
        if (!t) break;
        cv_tb_escape((const char*)e->p, t, cap);
        const char* p = t;
        int k = 1;
        do {
            size_t m = cv_tb_cut(p, PIECE);
            char kk[80], piece[PIECE + 1];
            if (k == 1) snprintf(kk, sizeof kk, "%s", e->key); else snprintf(kk, sizeof kk, "%s_%d", e->key, k);
            snprintf(piece, sizeof piece, "%.*s", (int)m, p);
            cv_cfg_set(&C, kk, piece);
            p += m; k++;
        } while (*p);
        for (;; k++) {              /* the tail of a longer text saved before */
            char kk[80];
            snprintf(kk, sizeof kk, "%s_%d", e->key, k);
            if (!cv_cfg_get(&C, kk, NULL)) break;
            cv_cfg_unset(&C, kk);
        }
        free(t);
        break;
    }
    case 'a': {
        char t[64];
        cv_anchor_format((const cv_anchor*)e->p, t, sizeof t);
        cv_cfg_set(&C, e->key, t);
        break;
    }
    }
}

static const setting* find(const char* key) {
    for (int i = 0; i < NS; i++) if (S[i].kind != '#' && !strcmp(S[i].key, key)) return &S[i];
    return NULL;
}

static void pal_load(void);

void settings_load(void) {
    char path[1024];
    if (!cv_cfg_default_path(path, sizeof path)) return;
    loaded = cv_cfg_load(&C, path);
    if (!loaded) return;
    /* glyph sizes as a percent of the model diagonal, before the mesh-based size: dropped */
    cv_cfg_unset(&C, "glyph_pct"); cv_cfg_unset(&C, "bc_pct"); cv_cfg_unset(&C, "load_pct");
    if (cv_cfg_get(&C, "export_open", NULL))             /* before the panel sections were all kept */
        G.tree[CV_TREE_EXPORT] = cv_cfg_get_bool(&C, "export_open", false);
    cv_cfg_unset(&C, "export_open");
    if (cv_cfg_get(&C, "pick_kind", NULL)) {            /* before several kinds could be ticked: one */
        int k = cv_cfg_get_int(&C, "pick_kind", 0);
        if (k >= 0 && k < CV_PK_N) G.pick_kinds = 1 << k;
    }
    cv_cfg_unset(&C, "pick_kind");
    if (cv_cfg_get_bool(&C, "png_alpha", false) && !cv_cfg_get(&C, "pic_bg", NULL)) G.pic_bg = 1;   /* before the Export picture */
    cv_cfg_unset(&C, "png_alpha");
    /* before the gizmo had a style: view_cube=1 was the cube, 0 the axes (hide_axes still hides it) */
    if (cv_cfg_get(&C, "view_cube", NULL) && !cv_cfg_get(&C, "gizmo_style", NULL) && cv_cfg_get_bool(&C, "view_cube", false))
        G.gizmo_style = CV_GIZMO_CUBE;
    cv_cfg_unset(&C, "view_cube");
    /* Files before CFG_VERSION carry every default. Smooth steps' "snap on release"
       was on by default until v0.2.6 (interp_snap = true), so an old file would keep
       the old default; clear it once and mark the file migrated. */
    if (!cv_cfg_get(&C, "settings_ver", NULL)) {
        if (cv_cfg_get_bool(&C, "interp_snap", false)) cv_cfg_set_bool(&C, "interp_snap", false);
        cv_cfg_set_int(&C, "settings_ver", CFG_VERSION);
    }
    for (int i = 0; i < NS; i++) if (S[i].kind != '#') get_one(&S[i]);
    ui_set_zoom(cv_cfg_get_float(&C, "ui_zoom", 1.f));
    ui_set_font_size(cv_cfg_get_float(&C, "ui_font", ui_get_font_size()));
    ui_set_pixel_font(cv_cfg_get_bool(&C, "ui_pixel_font", false));
    ui_set_theme(cv_cfg_get(&C, "ui_theme", NULL));
    fail_cfg_load(&C);
    pal_load();
}

/* the headless --integrate-csv: the unit keys alone (and whether the model's own file
   is read), nothing of the window */
void settings_load_units(void) {
    char path[1024];
    cv_cfg c;
    if (!cv_cfg_default_path(path, sizeof path) || !cv_cfg_load(&c, path)) return;
    cv_cfg keep = C;
    bool was = loaded;
    C = c; loaded = true;
    for (int i = 0; i < NS; i++) if (S[i].kind != '#' && (!strncmp(S[i].key, "unit", 4) || !strcmp(S[i].key, "sidecar"))) get_one(&S[i]);
    cv_cfg_free(&C);
    C = keep; loaded = was;
}

/* --opt key=value: any settings key, applied on top of the file */
bool settings_apply(const char* kv) {
    const char* eq = strchr(kv, '=');
    if (!eq || eq == kv) return false;
    char key[64];
    snprintf(key, sizeof key, "%.*s", (int)CV_MIN(eq - kv, 63), kv);
    const char* val = eq + 1;
    /* the contact display by name: contact_draw=layer|links|ccx (shown), contact_by=gap|cpress|
       cslip|cshear|status, contact_show=0|1; the cel_ keys take the names too */
    if (!strcmp(key, "contact_draw") || !strcmp(key, "cel_draw")) {
        int d = app_cdraw_parse(val);
        if (d < 0) return false;
        G.cel_draw = d;
        if (key[1] == 'o') G.cel_show = true;
        return true;
    }
    if (!strcmp(key, "contact_by") || !strcmp(key, "cel_by")) {
        int b = app_cby_parse(val);
        if (b < 0) return false;
        G.cel_by = b;
        return true;
    }
    if (!strcmp(key, "gizmo_style")) {        /* by name too: axes, cube, both (axes + cube), balls, off */
        static const char* const nm[CV_GIZMO_N] = { "axes", "cube", "both", "balls", "off" };
        for (int i = 0; i < CV_GIZMO_N; i++) if (!strcasecmp(val, nm[i])) { G.gizmo_style = i; return true; }
    }
    if (!strcmp(key, "gizmo_menu")) {         /* the gizmo's right-click menu open (screenshots, tests) */
        G.gizmo_menu = parse_bool(val); G.gizmo_menu_x = 380; G.gizmo_menu_y = 300;
        return true;
    }
    if (!strcmp(key, "fields_open")) {      /* a subgroup of Fields (CONTACT, STRESS ...) opened and scrolled to */
        snprintf(G.fields_open, sizeof G.fields_open, "%s", val);
        G.tree[CV_TREE_FIELDS] = 1;
        return true;
    }
    if (!strcmp(key, "pick_kind")) { int k = atoi(val); if (k >= 0 && k < CV_PK_N) G.pick_kinds = 1 << k; return true; }   /* the old key: one kind */
    if (!strcmp(key, "contact_show")) { G.cel_show = parse_bool(val); return true; }
    const setting* e = find(key);
    if (e) { set_from_text(e, val); return true; }
    if (!strcmp(key, "ui_zoom")) { ui_set_zoom((float)atof(val)); return true; }
    if (!strcmp(key, "ui_font")) { ui_set_font_size((float)atof(val)); return true; }
    if (!strcmp(key, "ui_pixel_font")) { ui_set_pixel_font(parse_bool(val)); return true; }
    if (!strcmp(key, "ui_theme")) { ui_set_theme(val); return true; }
    if (!strcmp(key, "export_open")) { G.tree[CV_TREE_EXPORT] = parse_bool(val); return true; }
    /* per-model things that are never saved here (the view file has them), but handy on the command line */
    if (!strcmp(key, "rep_follow")) { G.rep_follow = parse_bool(val); return true; }
    if (!strncmp(key, "rep", 3)) {           /* rep0..2, rep_n0..2, rep_gap0..2: replicate along X, Y, Z */
        size_t n = strlen(key);
        int k = key[n - 1] - '0';
        if (k >= 0 && k < 3 && n >= 4) {
            if (!strncmp(key, "rep_n", 5)) { G.rep_n[k] = CV_MAX(2, CV_MIN(atoi(val), 100)); return true; }
            if (!strncmp(key, "rep_gap", 7)) { G.rep_gap[k] = (float)atof(val); return true; }
            if (n == 4) { G.rep[k] = O.rep[k] = parse_bool(val); return true; }
        }
    }
    if (!strcmp(key, "clip_on")) { G.clip_on = parse_bool(val); return true; }
    if (!strcmp(key, "clip_axis")) { G.clip_axis = atoi(val) % 3; return true; }
    if (!strcmp(key, "clip_flip")) { G.clip_flip = parse_bool(val); return true; }
    if (!strcmp(key, "clip_pos")) { G.clip_pos = (float)atof(val); return true; }
    if (!strcmp(key, "watch")) { G.watch = parse_bool(val); return true; }
    if (!strcmp(key, "elem_mode")) { G.elem_mode = parse_bool(val); return true; }
    if (!strcmp(key, "deform")) { G.deform = parse_bool(val); return true; }
    if (!strcmp(key, "deform_scale")) {       /* a fixed scale, shown */
        float x = (float)atof(val);
        if (!(x >= 0) || isinf(x)) return false;
        G.deform_scale = x; G.deform_auto = false; G.deform = x > 0;
        return true;
    }
    if (!strcmp(key, "contact_mode") || !strcmp(key, "cel_mode")) {   /* before 0.1.11: links,status,gap,solids,layer or the bits */
        if (!app_cdisp_parse_mode(val, &G.cel_draw, &G.cel_by)) return false;
        if (key[1] == 'o') G.cel_show = true;
        return true;
    }
    if (!strcmp(key, "settings_open")) { G.show_settings = parse_bool(val); return true; }   /* the Settings window open */
    if (!strcmp(key, "tbar_edit")) { G.tbar_edit = parse_bool(val); return true; }       /* the Customize toolbar window open */
    if (!strcmp(key, "title_edit")) { G.title_edit = parse_bool(val); return true; }     /* its settings window open */
    return false;
}

/* What a model's load sets afresh (the deformation, from the file and its view; the
   cut and the like, from the view): the --opt keys for them applied again after it,
   so the command line wins as it does for the settings. */
void settings_apply_model(void) {
    /* exact keys, and prefixes (rep0 .. rep_gap2, the contact display's cel_*) */
    static const char* const keys[] = { "deform", "deform_scale", "deform_auto", "clip_on", "clip_axis", "clip_flip",
                                        "clip_pos", "clip_edges", "elem_mode" };
    static const char* const pre[] = { "rep", "cel_", "contact_" };
    for (int i = 0; i < O.nopts; i++) {
        const char* o = O.opts[i];
        const char* eq = strchr(o, '=');
        if (!eq) continue;
        size_t n = (size_t)(eq - o);
        bool hit = false;
        for (size_t k = 0; k < sizeof keys / sizeof keys[0]; k++) hit |= strlen(keys[k]) == n && !strncmp(o, keys[k], n);
        for (size_t k = 0; k < sizeof pre / sizeof pre[0]; k++) hit |= !strncmp(o, pre[k], strlen(pre[k]));
        if (hit) settings_apply(o);
    }
}

/* the window size is needed before there is a window: read it on its own */
void settings_window_size(int* w, int* h) {
    char path[1024];
    cv_cfg c;
    if (!cv_cfg_default_path(path, sizeof path) || !cv_cfg_load(&c, path)) return;
    int cw = cv_cfg_get_int(&c, "window_w", *w), ch = cv_cfg_get_int(&c, "window_h", *h);
    if (cw >= 400 && cw <= 16384 && ch >= 300 && ch <= 16384) { *w = cw; *h = ch; }
    cv_cfg_free(&c);
}

/* Another ccxview may have opened files since we loaded the file: take its
   recent list from disk, then ours on top, so neither instance loses the other's. */
static void merge_disk_recent(void) {
    cv_cfg d;
    if (!cv_cfg_load(&d, C.path)) return;
    const char* p[CV_CFG_RECENT];
    char mine[CV_CFG_RECENT][1024];
    int n = cv_cfg_recent(&C, p, CV_CFG_RECENT);
    for (int i = 0; i < n; i++) snprintf(mine[i], sizeof mine[i], "%s", p[i]);
    int m = cv_cfg_recent(&d, p, CV_CFG_RECENT);
    for (int i = m - 1; i >= 0; i--) cv_cfg_add_recent(&C, p[i]);    /* oldest first: each goes to the front */
    for (int i = n - 1; i >= 0; i--) cv_cfg_add_recent(&C, mine[i]);
    cv_cfg_free(&d);
}

/* growing text buffer for the file layout */
typedef struct { char* s; size_t n, cap; } sbuf;

static void sb_add(sbuf* b, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char tmp[1200];
    int k = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (k < 0) return;
    if ((size_t)k >= sizeof tmp) k = sizeof tmp - 1;
    if (b->n + (size_t)k + 1 > b->cap) {
        size_t cap = CV_MAX(b->cap * 2, b->n + (size_t)k + 1024);
        char* p = realloc(b->s, cap);
        if (!p) return;
        b->s = p; b->cap = cap;
    }
    memcpy(b->s + b->n, tmp, (size_t)k + 1);
    b->n += (size_t)k;
}

/* key_2, key_3 ... of a 't' setting: its owner, else NULL */
static const setting* piece_of(const char* key) {
    for (int i = 0; i < NS; i++) {
        size_t n = strlen(S[i].key);
        if (S[i].kind == 't' && !strncmp(key, S[i].key, n) && key[n] == '_' && atoi(key + n + 1) >= 2) return &S[i];
    }
    return NULL;
}

/* ---- the user's colour palettes (cpal.h): paletteN = name|bands|#rrggbb ..., and which
   one the legend uses (cmap_palette; cmap alone holds a built-in map) */
static bool pal_key(const char* key) {
    if (strncmp(key, "palette", 7) || !key[7]) return false;
    for (const char* p = key + 7; *p; p++) if (*p < '0' || *p > '9') return false;
    return true;
}

static void pal_load(void) {
    cv_pal_clear();
    for (int i = 0; i < CV_PAL_MAX; i++) {
        char k[16];
        snprintf(k, sizeof k, "palette%d", i);
        const char* v = cv_cfg_get(&C, k, NULL);
        if (!v) break;
        const char* bar = strchr(v, '|');
        cv_pal p;
        if (!bar || bar == v || !cv_pal_parse(bar + 1, &p)) continue;
        snprintf(p.name, sizeof p.name, "%.*s", (int)CV_MIN((size_t)(bar - v), sizeof p.name - 1), v);
        cv_pal_add(&p);
    }
    const char* cp = cv_cfg_get(&C, "cmap_palette", NULL);
    int k = cp && cp[0] ? cv_pal_find(cp) : -1;
    if (k >= 0) G.cmap = CV_CMAP_N + k;
}

static void pal_save(void) {
    char k[16], v[1024], t[960];
    int i;
    for (i = 0; i < cv_pal_count(); i++) {
        const cv_pal* p = cv_pal_at(i);
        snprintf(k, sizeof k, "palette%d", i);
        cv_pal_format(p, t, sizeof t);
        snprintf(v, sizeof v, "%s|%s", p->name, t);
        cv_cfg_set(&C, k, v);
    }
    for (;; i++) {                                   /* the ones since deleted */
        snprintf(k, sizeof k, "palette%d", i);
        if (!cv_cfg_get(&C, k, NULL)) break;
        cv_cfg_unset(&C, k);
    }
    const cv_pal* cur = G.cmap >= CV_CMAP_N ? cv_pal_at(G.cmap - CV_CMAP_N) : NULL;
    if (cur) { cv_cfg_set(&C, "cmap_palette", cur->name); cv_cfg_set_int(&C, "cmap", CV_CMAP_FAST); }
    else cv_cfg_unset(&C, "cmap_palette");
}

static bool known_key(const char* key) {
    if (find(key) || piece_of(key)) return true;
    for (size_t i = 0; i < sizeof OTHER / sizeof OTHER[0]; i++) if (!strcmp(OTHER[i], key)) return true;
    return !strncmp(key, "recent", 6) || fail_cfg_key(key) || pal_key(key) || !strcmp(key, "cmap_palette");
}

/* a key's line, if it has a value to fill in */
static void sb_key(sbuf* b, const char* key) {
    if (cv_cfg_get(&C, key, NULL)) sb_add(b, "%s = _\n", key);
}

/* The file in sections, the same order every time; a key this version does
   not know (a newer ccxview's, a typo) is kept at the end. Values are filled
   in by cv_cfg_save; "_" is only a placeholder. */
static void write_layout(void) {
    sbuf b = { 0 };
    sb_add(&b, "# ccxview settings, written on exit. Values may be edited by hand;\n"
               "# any key also works for one run on the command line: --opt key=value\n");
    sb_add(&b, "\n# ---- Settings file version: migrations for old files have run\n");
    sb_key(&b, "settings_ver");
    sb_add(&b, "\n# ---- Window\n");
    for (int i = 0; i < 4; i++) sb_key(&b, OTHER[i]);
    for (int i = 0; i < NS; i++) {
        if (S[i].kind == '#') sb_add(&b, "\n# ---- %s\n", S[i].key);
        else sb_key(&b, S[i].key);
        for (int k = 2; S[i].kind == 't'; k++) {
            char kk[80];
            snprintf(kk, sizeof kk, "%s_%d", S[i].key, k);
            if (!cv_cfg_get(&C, kk, NULL)) break;
            sb_key(&b, kk);
        }
    }
    sb_add(&b, "\n# ---- Strength materials (fmatN = name|kind=ud key=value ..., MPa, N/mm, deg)\n"
               "#      and which deck material uses which (fassignN = DECKMAT=name, * for any)\n");
    for (int i = 0; i < C.n; i++) if (!strncmp(C.a[i].key, "fmat", 4) && fail_cfg_key(C.a[i].key)) sb_add(&b, "%s = _\n", C.a[i].key);
    for (int i = 0; i < C.n; i++) if (!strncmp(C.a[i].key, "fassign", 7) && fail_cfg_key(C.a[i].key)) sb_add(&b, "%s = _\n", C.a[i].key);
    sb_add(&b, "\n# ---- Legend colour palettes (paletteN = name|bands or blend|#rrggbb ..., the lowest values first)\n"
               "#      and the one in use (cmap_palette)\n");
    sb_key(&b, "cmap_palette");
    for (int i = 0; i < C.n; i++) if (pal_key(C.a[i].key)) sb_add(&b, "%s = _\n", C.a[i].key);
    sb_add(&b, "\n# ---- Files, the most recent first\n");
    sb_key(&b, "last_dir");
    for (int i = 0; i < CV_CFG_RECENT; i++) { char k[16]; snprintf(k, sizeof k, "recent%d", i); sb_key(&b, k); }
    bool other = false;
    for (int i = 0; i < C.n; i++) {
        if (known_key(C.a[i].key)) continue;
        if (!other) sb_add(&b, "\n# ---- Not used by this version\n");
        other = true;
        sb_add(&b, "%s = _\n", C.a[i].key);
    }
    if (b.s) cv_cfg_set_layout(&C, b.s);
    free(b.s);
}

/* win_w / win_h <= 0: keep the stored window size */
void settings_save(int win_w, int win_h) {
    if (!loaded) return;
    merge_disk_recent();
    bool shown = G.cel_show;
    G.cel_show = app_sample_contact_saved();
    for (int i = 0; i < NS; i++) if (S[i].kind != '#') put_one(&S[i]);
    G.cel_show = shown;
    cv_cfg_set_float(&C, "ui_zoom", ui_get_zoom());
    cv_cfg_set_float(&C, "ui_font", ui_get_font_size());
    cv_cfg_set_bool(&C, "ui_pixel_font", ui_get_pixel_font());
    cv_cfg_set(&C, "ui_theme", ui_get_theme());
    cv_cfg_set_int(&C, "settings_ver", CFG_VERSION);
    if (win_w > 0 && win_h > 0) { cv_cfg_set_int(&C, "window_w", win_w); cv_cfg_set_int(&C, "window_h", win_h); }
    fail_cfg_save(&C);
    pal_save();
    write_layout();
    if (cv_cfg_save(&C)) CV_SETTINGS_SAVED(C.path);
}

void settings_add_recent(const char* path) {
    if (!loaded || !path || !path[0]) return;
    char abs[1024];
    if (!cv_abs_path(path, abs, sizeof abs)) snprintf(abs, sizeof abs, "%s", path);
    cv_cfg_add_recent(&C, abs);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", abs);
    char* s = cv_last_sep(dir);
    if (s) { *s = 0; cv_cfg_set(&C, "last_dir", dir); }
    /* written now, not only on a clean exit: closing the console, Ctrl+C or a
       crash would otherwise lose it. Scripted runs leave the file alone. */
    if (!O.shot_path && !O.report && !O.nopts && !O.ui_test) settings_save(0, 0);
}

int settings_recent(const char** out, int max) { return loaded ? cv_cfg_recent(&C, out, max) : 0; }
const char* settings_last_dir(void) { return loaded ? cv_cfg_get(&C, "last_dir", "") : ""; }
void settings_free(void) { if (loaded) cv_cfg_free(&C); loaded = false; }
