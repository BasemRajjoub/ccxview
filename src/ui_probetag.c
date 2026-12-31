/* ui_probetag.c -- the probe's tag, pinned tags, and hover-preview highlight in the view:
   2-column left-aligned table layout with vertical column separator, thin row/section
   dividers, word/token line wrapping, colormap value coloring with swatch & contrast guard,
   per-node color matching (distinct palette or colormap by value), extra multi-field rows,
   undeformed box anchor (steady during animation while leader follows deformed point),
   hover highlight, optional pin icon, mouse dragging and top-left-anchored resizing. */
#include "app.h"
#include "pickinfo.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include "ui_int.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TAG_MAX = 128, TAG_W = 200, WRAP_MAX = 16 };

/* "node 123, element 65" (or "node 123" / "element 65" when id_only), "face S2 of element 76", "edge 484 - 531" */
static void what_text_for(const cv_pick* pr, uint32_t face, const uint32_t edge[3], int kinds, bool id_only, char* out, size_t n) {
    const cv_frd* f = &G.frd;
    int h = app_pick_head_of(kinds, face, edge ? edge[0] : UINT32_MAX);
    if (h == CV_PK_FACE && face != UINT32_MAX && (face >> 3) < f->n_elems)
        snprintf(out, n, "face S%u of element %u", (face & 7) + 1, f->elem_id[face >> 3]);
    else if (h == CV_PK_EDGE && edge && edge[0] < f->n_nodes && edge[1] < f->n_nodes)
        snprintf(out, n, "edge %u - %u", f->node_id[edge[0]], f->node_id[edge[1]]);
    else if (h == CV_PK_ELEM) {
        if (id_only) snprintf(out, n, "element %u", f->elem_id[pr->elem]);
        else snprintf(out, n, "element %u, node %u", f->elem_id[pr->elem], f->node_id[pr->node]);
    } else {
        if (id_only) snprintf(out, n, "node %u", f->node_id[pr->node]);
        else snprintf(out, n, "node %u, element %u", f->node_id[pr->node], f->elem_id[pr->elem]);
    }
}

/* nudge rgb slightly away from bg luminance so colored text stays legible on dark or light themes */
static struct nk_color legible_color(float r, float g, float b, struct nk_color bg) {
    float bg_lum = (0.299f * bg.r + 0.587f * bg.g + 0.114f * bg.b) / 255.f;
    float c_lum = 0.299f * r + 0.587f * g + 0.114f * b;
    if (bg_lum < 0.5f && c_lum < 0.44f) {
        float mix = (0.44f - c_lum) / 0.44f * 0.65f;
        r += (1.f - r) * mix; g += (1.f - g) * mix; b += (1.f - b) * mix;
    } else if (bg_lum >= 0.5f && c_lum > 0.62f) {
        float mix = (c_lum - 0.62f) / 0.38f * 0.55f;
        r *= (1.f - mix); g *= (1.f - mix); b *= (1.f - mix);
    }
    return nk_rgb((int)(r * 255.f + 0.5f), (int)(g * 255.f + 0.5f), (int)(b * 255.f + 0.5f));
}

/* colormap color for value v; also returns a contrast-safe text color against bg */
static bool value_cmap_colors(float v, struct nk_color bg, struct nk_color* swatch, struct nk_color* text_out) {
    if (!G.probe_tag_val_color || !G.has_field || v != v) return false;
    float span = G.rmax - G.rmin;
    float t = span > 0.f ? (v - G.rmin) / span : 0.5f;
    t = CV_MIN(CV_MAX(t, 0.f), 1.f);
    if (G.bands > 0) t = cv_band_center(t, G.bands);
    float c[3];
    app_cmap_rgb(t, c);
    *swatch = nk_rgb((int)(c[0] * 255.f + 0.5f), (int)(c[1] * 255.f + 0.5f), (int)(c[2] * 255.f + 0.5f));
    *text_out = legible_color(c[0], c[1], c[2], bg);
    return true;
}

/* consistent color for a node circle & its matching node ID in the tag table:
   uses the node's own colormap value when node_val_color is on, else a distinct 8-color palette */
static void node_match_colors(uint32_t node, int slot, bool node_val_color, struct nk_color bg,
                              struct nk_color* dot_out, struct nk_color* text_out) {
    static const float pal[8][3] = {
        { 0.00f, 0.86f, 1.00f }, { 1.00f, 0.45f, 0.38f }, { 0.42f, 0.92f, 0.46f }, { 0.78f, 0.55f, 1.00f },
        { 0.35f, 0.72f, 1.00f }, { 1.00f, 0.70f, 0.32f }, { 0.28f, 0.95f, 0.76f }, { 1.00f, 0.48f, 0.78f },
    };
    if (node_val_color && G.has_field && G.scalar && !G.elem_mode && node < G.frd.n_nodes) {
        float v = G.scalar[node];
        if (v == v) {
            float span = G.rmax - G.rmin;
            float t = span > 0.f ? (v - G.rmin) / span : 0.5f;
            t = CV_MIN(CV_MAX(t, 0.f), 1.f);
            if (G.bands > 0) t = cv_band_center(t, G.bands);
            float c[3];
            app_cmap_rgb(t, c);
            *dot_out = nk_rgb((int)(c[0] * 255.f + 0.5f), (int)(c[1] * 255.f + 0.5f), (int)(c[2] * 255.f + 0.5f));
            *text_out = legible_color(c[0], c[1], c[2], bg);
            return;
        }
    }
    const float* c = pal[slot & 7];
    *dot_out = nk_rgb((int)(c[0] * 255.f + 0.5f), (int)(c[1] * 255.f + 0.5f), (int)(c[2] * 255.f + 0.5f));
    *text_out = legible_color(c[0], c[1], c[2], bg);
}

/* draw colored circles on the 3D model for every node of the inspected element/face/edge/1-ring */
static void draw_entity_nodes(struct nk_command_buffer* cv, float s, struct nk_color bg,
                              const uint32_t* nd, int n, bool node_val_color) {
    struct nk_color rim = nk_rgba(0, 0, 0, 200);
    float r = 3.4f * s, ro = 4.6f * s;
    for (int i = 0; i < n; i++) {
        float p[3], sx, sy;
        if (!app_node_shown_pos(nd[i], p) || !app_project(v3_make(p[0], p[1], p[2]), &sx, &sy)) continue;
        struct nk_color dot, tc;
        node_match_colors(nd[i], i, node_val_color, bg, &dot, &tc);
        nk_fill_circle(cv, nk_rect(sx - ro, sy - ro, 2 * ro, 2 * ro), rim);
        nk_fill_circle(cv, nk_rect(sx - r, sy - r, 2 * r, 2 * r), dot);
    }
}

/* hover-preview highlight in the 3D view before clicking (node ring, element/face/edge outline + tiny label) */
static void draw_hover_preview(struct nk_command_buffer* cv, const struct nk_user_font* f, float s, struct nk_color bg) {
    if (!G.loaded || !G.hover_on || !G.probe_hover_preview || app_picture_busy()) return;
    int head = app_pick_head();
    struct nk_color hi = nk_rgba(0, 225, 255, 220), shade = nk_rgba(0, 0, 0, 140);
    char lab[64] = "";
    float lx = 0, ly = 0;
    bool have_l = false;

    if (head == CV_PK_NODE && G.hover.node < G.frd.n_nodes) {
        float p[3], sx, sy;
        if (app_node_shown_pos(G.hover.node, p) && app_project(v3_make(p[0], p[1], p[2]), &sx, &sy)) {
            nk_stroke_circle(cv, nk_rect(sx - 6.5f * s, sy - 6.5f * s, 13 * s, 13 * s), 3.f * s, shade);
            nk_stroke_circle(cv, nk_rect(sx - 6.5f * s, sy - 6.5f * s, 13 * s, 13 * s), 1.6f * s, hi);
            snprintf(lab, sizeof lab, "node %u", G.frd.node_id[G.hover.node]);
            lx = sx + 10 * s; ly = sy - f->height - 6 * s; have_l = true;
        }
    } else if (head == CV_PK_ELEM && G.hover.elem < G.frd.n_elems) {
        uint32_t ed[32][3];
        int ne = cv_elem_edges(&G.frd, G.hover.elem, ed, 32);
        float sumx = 0, sumy = 0; int cnt = 0;
        for (int i = 0; i < ne; i++) {
            float pa[3], pb[3], ax, ay, bx, by;
            if (!app_node_shown_pos(ed[i][0], pa) || !app_node_shown_pos(ed[i][1], pb)) continue;
            if (!app_project(v3_make(pa[0], pa[1], pa[2]), &ax, &ay) ||
                !app_project(v3_make(pb[0], pb[1], pb[2]), &bx, &by)) continue;
            nk_stroke_line(cv, ax, ay, bx, by, 2.8f * s, shade);
            nk_stroke_line(cv, ax, ay, bx, by, 1.4f * s, hi);
            sumx += ax + bx; sumy += ay + by; cnt += 2;
        }
        if (cnt > 0) {
            snprintf(lab, sizeof lab, "element %u", G.frd.elem_id[G.hover.elem]);
            lx = sumx / cnt + 10 * s; ly = sumy / cnt - f->height - 6 * s; have_l = true;
        }
    } else if (head == CV_PK_FACE && G.hover_face != UINT32_MAX && (G.hover_face >> 3) < G.frd.n_elems) {
        uint32_t r[8];
        int n = cv_face_ring(&G.frd, G.hover_face >> 3, (int)(G.hover_face & 7), r);
        float sumx = 0, sumy = 0; int cnt = 0;
        for (int i = 0; i < n; i++) {
            float pa[3], pb[3], ax, ay, bx, by;
            if (!app_node_shown_pos(r[i], pa) || !app_node_shown_pos(r[(i + 1) % n], pb)) continue;
            if (!app_project(v3_make(pa[0], pa[1], pa[2]), &ax, &ay) ||
                !app_project(v3_make(pb[0], pb[1], pb[2]), &bx, &by)) continue;
            nk_stroke_line(cv, ax, ay, bx, by, 3.0f * s, shade);
            nk_stroke_line(cv, ax, ay, bx, by, 1.6f * s, hi);
            sumx += ax; sumy += ay; cnt++;
        }
        if (cnt > 0) {
            snprintf(lab, sizeof lab, "face S%u el %u", (G.hover_face & 7) + 1, G.frd.elem_id[G.hover_face >> 3]);
            lx = sumx / cnt + 10 * s; ly = sumy / cnt - f->height - 6 * s; have_l = true;
        }
    } else if (head == CV_PK_EDGE && G.hover_edge[0] < G.frd.n_nodes && G.hover_edge[1] < G.frd.n_nodes) {
        float pa[3], pb[3], ax, ay, bx, by;
        if (app_node_shown_pos(G.hover_edge[0], pa) && app_node_shown_pos(G.hover_edge[1], pb) &&
            app_project(v3_make(pa[0], pa[1], pa[2]), &ax, &ay) &&
            app_project(v3_make(pb[0], pb[1], pb[2]), &bx, &by)) {
            nk_stroke_line(cv, ax, ay, bx, by, 3.4f * s, shade);
            nk_stroke_line(cv, ax, ay, bx, by, 1.8f * s, hi);
            snprintf(lab, sizeof lab, "edge %u-%u", G.frd.node_id[G.hover_edge[0]], G.frd.node_id[G.hover_edge[1]]);
            lx = (ax + bx) * 0.5f + 10 * s; ly = (ay + by) * 0.5f - f->height - 6 * s; have_l = true;
        }
    }

    if (have_l && lab[0]) {
        float pad = 3 * s;
        float tw = f->width(f->userdata, f->height, lab, (int)strlen(lab)) + 2 * pad;
        float th = f->height + 2 * pad;
        lx = CV_MIN(CV_MAX(lx, G.vp_x + 4 * s), G.vp_x + G.vp_w - 4 * s - tw);
        ly = CV_MIN(CV_MAX(ly, G.vp_y + 4 * s), G.vp_y + G.vp_h - 4 * s - th);
        bg.a = 210;
        nk_fill_rect(cv, nk_rect(lx, ly, tw, th), 2 * s, bg);
        nk_stroke_rect(cv, nk_rect(lx, ly, tw, th), 2 * s, 1.f * s, hi);
        nk_draw_text(cv, nk_rect(lx + pad, ly + pad, tw - 2 * pad, f->height), lab, (int)strlen(lab), f, bg, hi);
    }
}

/* a tiny pushpin icon inside rect (x, y, w, h): gold when pinned, dim when not */
static void draw_pin_icon(struct nk_command_buffer* cv, const float b[4], float s, bool pinned) {
    struct nk_color gold = nk_rgba(255, 214, 0, 255);
    struct nk_color c = pinned ? gold : P.dim;
    if (pinned) nk_fill_rect(cv, nk_rect(b[0], b[1], b[2], b[3]), 2 * s, nk_rgba(255, 214, 0, 42));
    float cx = b[0] + b[2] * 0.62f, cy = b[1] + b[3] * 0.36f, r = 2.6f * s;
    nk_stroke_line(cv, cx - 1.2f * s, cy + 1.2f * s, b[0] + b[2] * 0.22f, b[1] + b[3] * 0.80f, 1.3f * s, c);
    if (pinned) nk_fill_circle(cv, nk_rect(cx - r, cy - r, 2 * r, 2 * r), c);
    else nk_stroke_circle(cv, nk_rect(cx - r, cy - r, 2 * r, 2 * r), 1.2f * s, c);
}

/* split a row into a 2-column table (key, value) when it has ": " or " = " */
static bool split_kv(const char* line, const char** k, int* kl, const char** v, int* vl) {
    const char* p = strstr(line, ": ");
    int sep = 2;
    if (!p) { p = strstr(line, " = "); sep = 3; }
    if (!p || p == line) return false;
    if (sep == 3 && strstr(p + sep, " = ")) return false;
    *k = line;
    *kl = (int)(p - line);
    *v = p + sep;
    *vl = (int)strlen(*v);
    return *vl > 0;
}

static bool is_node_list_key(const char* k, int kl) {
    return (kl >= 6 && !strncmp(k, "nodes ", 6)) || (kl >= 10 && !strncmp(k, "its nodes ", 10));
}

typedef struct { const char* s; int n; } wrap_slice;

/* word/token wrap text[0..len) into slices fitting within max_w (first line may use first_w) */
static int wrap_text(const struct nk_user_font* f, const char* text, int len, float first_w, float max_w,
                     wrap_slice* out, int cap) {
    if (len <= 0 || cap <= 0) return 0;
    first_w = CV_MAX(first_w, 16.f);
    max_w = CV_MAX(max_w, 16.f);
    int n = 0, pos = 0;
    while (pos < len && n < cap) {
        while (pos < len && text[pos] == ' ') pos++;
        if (pos >= len) break;
        float lim = n == 0 ? first_w : max_w;
        int end = pos, last_brk = -1;
        while (end < len) {
            int next = end + 1;
            while (next < len && ((unsigned char)text[next] & 0xC0) == 0x80) next++;
            float w = f->width(f->userdata, f->height, text + pos, next - pos);
            if (w > lim && end > pos) break;
            if (text[end] == ' ' || text[end] == ',') last_brk = end + (text[end] == ',' ? 1 : 0);
            end = next;
        }
        int take = end;
        if (end < len && last_brk > pos) take = last_brk;
        int trim = take;
        while (trim > pos && text[trim - 1] == ' ') trim--;
        if (trim == pos) trim = take;
        out[n].s = text + pos;
        out[n].n = trim - pos;
        n++;
        pos = take;
    }
    return n;
}

/* render a wrapped list of node IDs in col 2, each with a tiny colored dot & text matching its 3D circle;
   pass cv == NULL to measure the number of wrapped lines without drawing */
static int layout_colored_nodes(struct nk_command_buffer* cv, const struct nk_user_font* f, float s,
                                struct nk_color bg, struct nk_color fallback,
                                const char* v, int vl, float x0, float y0, float col_w, float line_h, float max_y,
                                const uint32_t* ent_nd, int n_ent, bool show_dots, bool node_val_color) {
    float dot_r = 2.6f * s, dot_gap = show_dots ? (2 * dot_r + 3.f * s) : 0.f, tok_gap = 7.f * s;
    float cx = x0, cy = y0;
    int rows = 1, p = 0;
    while (p < vl) {
        while (p < vl && (v[p] == ' ' || v[p] == ',')) p++;
        if (p >= vl) break;
        int e = p;
        while (e < vl && v[e] != ' ' && v[e] != ',') e++;
        int tl = e - p;
        float tw = f->width(f->userdata, f->height, v + p, tl);
        uint32_t fid = (uint32_t)strtoul(v + p, NULL, 10);
        int match = -1;
        for (int k = 0; k < n_ent; k++)
            if (ent_nd[k] < G.frd.n_nodes && G.frd.node_id[ent_nd[k]] == fid) { match = k; break; }
        float item_w = (match >= 0 ? dot_gap : 0.f) + tw;
        if (cx > x0 && cx + item_w > x0 + col_w) {
            cx = x0;
            cy += line_h;
            rows++;
        }
        if (cv && cy + f->height * 0.5f <= max_y) {
            struct nk_color dc = fallback, tc = fallback;
            if (match >= 0 && (show_dots || node_val_color)) {
                node_match_colors(ent_nd[match], match, node_val_color, bg, &dc, &tc);
                if (show_dots) {
                    float dy = cy + f->height * 0.5f;
                    nk_fill_circle(cv, nk_rect(cx, dy - dot_r, 2 * dot_r, 2 * dot_r), dc);
                }
                nk_draw_text(cv, nk_rect(cx + dot_gap, cy, tw + 2.f, f->height), v + p, tl, f, bg, tc);
            } else {
                nk_draw_text(cv, nk_rect(cx, cy, tw + 2.f, f->height), v + p, tl, f, bg, tc);
            }
        }
        cx += item_w + tok_gap;
        p = e;
    }
    return rows;
}

/* append checked extra fields (from tag_fields bitmask) as 2-column rows */
static int append_extra_fields(uint32_t mask, uint32_t node, uint32_t elem, uint32_t face, const uint32_t edge[3],
                               int head, bool avg, char (*buf)[TAG_W], const char** line, bool* hd, int nl, int max) {
    if (!mask || !G.loaded || G.frd.n_steps <= 0 || G.step < 0 || G.step >= G.frd.n_steps) return 0;
    const cv_step* st = &G.frd.steps[G.step];
    int added = 0;
    for (int fi = 0; fi < st->nfields && fi < 32 && nl + added < max; fi++) {
        if (!(mask & (1u << fi))) continue;
        /* skip if it is already the active plotted field */
        if (G.has_field && G.field_src == 0 && !strcmp(st->fields[fi].name, G.field_name)) continue;
        char fname[96], num[32];
        float v = NAN;
        if (!app_extra_field_val(fi, node, elem, face, edge, head, avg, fname, sizeof fname, &v)) continue;
        fmt_num(num, sizeof num, v);
        snprintf(buf[nl + added], TAG_W, "%s = %s", fname, num);
        line[nl + added] = buf[nl + added];
        hd[nl + added] = false;
        added++;
    }
    return added;
}

/* draw a tag box positioned relative to undeformed (ax0, ay0) so it stays rock-steady during
   animation, while the leader line connects to the live deformed (ax, ay) */
static void draw_tag_box(struct nk_command_buffer* cv, const struct nk_user_font* f, float s,
                         struct nk_color bg, struct nk_color text_col,
                         float ax0, float ay0, float ax, float ay, float* off, const float size[2],
                         const char* const* line, const bool* hd, int nl,
                         int val_rows, float field_val,
                         const uint32_t* ent_nd, int n_ent, bool show_dots, bool node_val_color,
                         bool show_pin, bool show_grip, bool pinned, bool hovered,
                         float out_box[4], float out_btn[4]) {
    float pad = 6 * s, line_h = f->height + 2.f * s, row_pad = 3.f * s;
    float col_pad = 7 * s;
    float btn_s = show_pin ? 14 * s : 0, btn_gap = show_pin ? 5 * s : 0;
    struct nk_color sw_col = text_col, val_tc = text_col;
    bool has_swatch = val_rows > 0 && value_cmap_colors(field_val, bg, &sw_col, &val_tc);
    float sw_w = has_swatch ? (8 * s + 5 * s) : 0.f;

    float max_k = 0, max_v = 0, max_full = 0;
    bool has_kv = false;
    for (int i = 0; i < nl; i++) {
        const char *k, *v; int kl, vl;
        if (i > 0 && !hd[i] && split_kv(line[i], &k, &kl, &v, &vl)) {
            has_kv = true;
            max_k = CV_MAX(max_k, f->width(f->userdata, f->height, k, kl));
            float vw = f->width(f->userdata, f->height, v, vl) + ((val_rows > 0 && i == 1) ? sw_w : 0.f);
            if (n_ent > 0 && show_dots && is_node_list_key(k, kl)) vw += (float)n_ent * 9.f * s;
            max_v = CV_MAX(max_v, vw);
        } else {
            float lw = f->width(f->userdata, f->height, line[i], (int)strlen(line[i]));
            if (i == 0) lw += btn_s + btn_gap;
            max_full = CV_MAX(max_full, lw);
        }
    }
    float max_auto_w = CV_MIN(360 * s, G.vp_w - 8 * s);
    float nat_w = CV_MAX(max_full, has_kv ? max_k + 2 * col_pad + max_v : 0.f) + 2 * pad;
    float w = size && size[0] > 0.f ? CV_MAX(size[0] * s, 100 * s) : CV_MIN(nat_w, max_auto_w);
    w = CV_MIN(w, G.vp_w - 8 * s);

    float inner_w = CV_MAX(w - 2 * pad, 40 * s);
    float col1_w = has_kv ? CV_MIN(max_k, inner_w * 0.44f) : inner_w;
    float col2_x_off = col1_w + 2 * col_pad;
    float col2_w = has_kv ? CV_MAX(inner_w - col2_x_off, 24 * s) : inner_w;

    float row_h[TAG_MAX];
    float auto_h = 2 * pad;
    for (int i = 0; i < nl; i++) {
        wrap_slice ws[WRAP_MAX];
        const char *k, *v; int kl, vl;
        int nlines = 1;
        if (i > 0 && !hd[i] && split_kv(line[i], &k, &kl, &v, &vl)) {
            int nk = wrap_text(f, k, kl, col1_w, col1_w, ws, WRAP_MAX);
            int nv;
            if (n_ent > 0 && is_node_list_key(k, kl))
                nv = layout_colored_nodes(NULL, f, s, bg, text_col, v, vl, 0, 0, col2_w, line_h, 1e9f, ent_nd, n_ent, show_dots, node_val_color);
            else {
                float v_first = (val_rows > 0 && i == 1) ? CV_MAX(col2_w - sw_w, 16 * s) : col2_w;
                nv = wrap_text(f, v, vl, v_first, col2_w, ws, WRAP_MAX);
            }
            nlines = CV_MAX(1, CV_MAX(nk, nv));
        } else {
            float fw = i == 0 ? CV_MAX(inner_w - btn_s - btn_gap, 24 * s) : inner_w;
            nlines = CV_MAX(1, wrap_text(f, line[i], (int)strlen(line[i]), fw, inner_w, ws, WRAP_MAX));
        }
        row_h[i] = nlines * line_h + row_pad;
        auto_h += row_h[i];
    }

    float h = size && size[1] > 0.f ? CV_MAX(size[1] * s, 34 * s) : auto_h;
    h = CV_MIN(h, G.vp_h - 8 * s);

    /* box anchored to undeformed (ax0, ay0) so animation never shakes the label */
    float x = ax0 + (24 + off[0]) * s, y = ay0 - h - (24 - off[1]) * s;
    float x0 = G.vp_x + 4 * s, y0 = G.vp_y + 4 * s, x1 = G.vp_x + G.vp_w - 4 * s - w, y1 = G.vp_y + G.vp_h - 4 * s - h;
    float cx = CV_MIN(CV_MAX(x, x0), CV_MAX(x1, x0)), cy = CV_MIN(CV_MAX(y, y0), CV_MAX(y1, y0));
    if (app_label_dragging() && (cx != x || cy != y)) {
        off[0] += (cx - x) / s; off[1] += (cy - y) / s;
    }
    x = cx; y = cy;
    out_box[0] = x; out_box[1] = y; out_box[2] = w; out_box[3] = h;
    out_btn[0] = x + w - pad - btn_s; out_btn[1] = y + pad + (f->height - btn_s) * 0.5f;
    out_btn[2] = btn_s; out_btn[3] = btn_s;

    struct nk_color gold = nk_rgba(255, 214, 0, 255), shade = nk_rgba(0, 0, 0, 150);
    struct nk_color border = hovered ? nk_rgba(0, 220, 255, 255) : gold;
    struct nk_color sep = nk_rgba(255, 255, 255, 40), sep_soft = nk_rgba(255, 255, 255, 18);
    /* leader connects the steady box to the LIVE deformed point (ax, ay) */
    float lx = CV_MIN(CV_MAX(ax, x), x + w), ly = CV_MIN(CV_MAX(ay, y), y + h);
    if (fabsf(lx - ax) + fabsf(ly - ay) > 2 * s) {
        nk_stroke_line(cv, ax, ay, lx, ly, 3.f * s, shade);
        nk_stroke_line(cv, ax, ay, lx, ly, 1.2f * s, border);
    }
    nk_fill_circle(cv, nk_rect(ax - 2.5f * s, ay - 2.5f * s, 5 * s, 5 * s), border);

    bg.a = 238;
    nk_fill_rect(cv, nk_rect(x, y, w, h), 3 * s, bg);
    nk_stroke_rect(cv, nk_rect(x, y, w, h), 3 * s, (hovered ? 1.8f : 1.f) * s, border);

    float ry = y + pad;
    float max_y = y + h - pad;
    float vsep_x = x + pad + col1_w + col_pad;
    for (int i = 0; i < nl; i++) {
        if (ry + f->height * 0.5f > max_y) break;
        float row_top = ry - row_pad * 0.5f;
        float row_bot = CV_MIN(ry + row_h[i] - row_pad * 0.5f, max_y);
        if (i == 1 || (i > 1 && (hd[i] || (val_rows > 0 && i == 1 + val_rows))))
            nk_stroke_line(cv, x + pad, row_top, x + w - pad, row_top, 1.f * s, sep);
        else if (i > 1)
            nk_stroke_line(cv, x + pad, row_top, x + w - pad, row_top, 0.8f * s, sep_soft);

        wrap_slice wk[WRAP_MAX], wv[WRAP_MAX];
        const char *k, *v; int kl, vl;
        if (i > 0 && !hd[i] && split_kv(line[i], &k, &kl, &v, &vl)) {
            nk_stroke_line(cv, vsep_x, row_top, vsep_x, row_bot, 1.f * s, sep);
            int nk = wrap_text(f, k, kl, col1_w, col1_w, wk, WRAP_MAX);
            for (int r = 0; r < nk; r++) {
                float ly0 = ry + r * line_h;
                if (ly0 + f->height * 0.5f > max_y) break;
                nk_draw_text(cv, nk_rect(x + pad, ly0, col1_w, f->height), wk[r].s, wk[r].n, f, bg, P.dim);
            }
            float col2_x = x + pad + col2_x_off;
            if (n_ent > 0 && is_node_list_key(k, kl)) {
                layout_colored_nodes(cv, f, s, bg, text_col, v, vl, col2_x, ry, col2_w, line_h, max_y, ent_nd, n_ent, show_dots, node_val_color);
            } else {
                bool is_val = val_rows > 0 && i == 1;
                struct nk_color vc = (is_val && has_swatch) ? val_tc : text_col;
                float v_first = is_val ? CV_MAX(col2_w - sw_w, 16 * s) : col2_w;
                int nv = wrap_text(f, v, vl, v_first, col2_w, wv, WRAP_MAX);
                if (is_val && has_swatch) {
                    float sw_sz = 8 * s;
                    float sy0 = ry + (f->height - sw_sz) * 0.5f;
                    nk_fill_rect(cv, nk_rect(col2_x, sy0, sw_sz, sw_sz), 1.5f * s, sw_col);
                    nk_stroke_rect(cv, nk_rect(col2_x, sy0, sw_sz, sw_sz), 1.5f * s, 0.8f * s, nk_rgba(255, 255, 255, 90));
                }
                for (int r = 0; r < nv; r++) {
                    float ly0 = ry + r * line_h;
                    if (ly0 + f->height * 0.5f > max_y) break;
                    float tx = col2_x + (is_val && r == 0 ? sw_w : 0.f);
                    float tw = (r == 0 ? v_first : col2_w);
                    nk_draw_text(cv, nk_rect(tx, ly0, tw, f->height), wv[r].s, wv[r].n, f, bg, vc);
                }
            }
        } else {
            float fw = i == 0 ? CV_MAX(inner_w - btn_s - btn_gap, 24 * s) : inner_w;
            int nr = wrap_text(f, line[i], (int)strlen(line[i]), fw, inner_w, wk, WRAP_MAX);
            struct nk_color tc = (!i || hd[i]) ? P.accent : (val_rows > 0 && i == 1 && has_swatch) ? val_tc : text_col;
            for (int r = 0; r < nr; r++) {
                float ly0 = ry + r * line_h;
                if (ly0 + f->height * 0.5f > max_y) break;
                float tw = (i == 0 && r == 0) ? fw : inner_w;
                nk_draw_text(cv, nk_rect(x + pad, ly0, tw, f->height), wk[r].s, wk[r].n, f, bg, tc);
            }
        }
        ry += row_h[i];
    }
    if (show_pin) draw_pin_icon(cv, out_btn, s, pinned);

    if (show_grip) {
        struct nk_color grip = nk_rgba(255, 255, 255, 75);
        for (int g = 0; g < 3; g++) {
            float d = (3.5f + g * 3.f) * s;
            nk_stroke_line(cv, x + w - d, y + h - 2 * s, x + w - 2 * s, y + h - d, 1.f * s, grip);
        }
    }
}

/* numeric value for the live probe (used for colormap coloring) */
static float live_probe_scalar(void) {
    if (!G.has_field) return NAN;
    int h = app_pick_head();
    if (G.probe_avg || h == CV_PK_FACE || h == CV_PK_EDGE)
        return app_avg_value(G.probe.node, G.probe.elem, G.probe_face, G.probe_edge, h);
    if (app_nrec_active()) return nrec_value(G.probe.elem, G.probe.node);
    if (app_en_active()) return app_en_probe(G.probe.elem, G.probe.node);
    if (G.probe_ip) return G.probe_value;
    if ((G.elem_mode || G.field_src == 1) && G.elem_val) return G.elem_val[G.probe.elem];
    return G.scalar ? G.scalar[G.probe.node] : NAN;
}

void uii_window_probe_tag(struct nk_context* ctx, float s) {
    float p[3], p0[3], ax, ay, ax0, ay0;
    bool draw_tag = G.probe_tag && app_pick_anchor(p) && app_project(v3_make(p[0], p[1], p[2]), &ax, &ay);
    bool draw_hov = G.loaded && G.hover_on && G.probe_hover_preview && !app_picture_busy();
    if (!draw_tag) app_probe_tag_box(NULL, NULL);
    if (!draw_tag && !draw_hov) return;

    struct nk_rect wr = nk_rect(G.vp_x, G.vp_y, G.vp_w, G.vp_h);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_color(nk_rgba(0, 0, 0, 0)));
    nk_style_push_float(ctx, &ctx->style.window.border, 0);
    if (nk_begin(ctx, "probetag", wr, NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT | NK_WINDOW_BACKGROUND)) {
        nk_window_set_bounds(ctx, "probetag", wr);
        struct nk_command_buffer* cv = nk_window_get_canvas(ctx);
        if (draw_hov) draw_hover_preview(cv, ctx->style.font, s, ctx->style.window.background);
        if (draw_tag) {
            if (!app_pick_anchor_undeformed(p0) || !app_project(v3_make(p0[0], p0[1], p0[2]), &ax0, &ay0)) { ax0 = ax; ay0 = ay; }
            static char more[TAG_MAX][TAG_W];
            char l1[128], l2[200];
            const char* line[TAG_MAX] = { l1, l2 };
            bool hd[TAG_MAX] = { 0 };
            what_text_for(&G.probe, G.probe_face, G.probe_edge, G.pick_kinds, G.probe_id_only, l1, sizeof l1);
            uii_probe_value_text(l2, sizeof l2);
            int head = app_pick_head();
            int nl = G.has_field ? 2 : 1;
            int n_extra = append_extra_fields(G.tag_fields, G.probe.node, G.probe.elem, G.probe_face, G.probe_edge,
                                              head, G.probe_avg, more, line, hd, nl, TAG_MAX);
            nl += n_extra;
            int nm = uii_details_tag(line + nl, hd + nl, TAG_MAX - nl);
            for (int i = nl; i < nl + nm; i++) {
                snprintf(more[i], sizeof more[i], "%s", line[i]);
                line[i] = more[i];
            }
            nl += nm;
            bool pic = app_picture_busy();
            bool show_pin = G.probe_tag_pin_icon && !pic;
            bool hovered = !pic && app_label_hovered_tag() == -1;
            uint32_t ent_nd[64];
            int n_ent = (head == CV_PK_ELEM || head == CV_PK_FACE || head == CV_PK_EDGE || G.probe_avg)
                      ? app_avg_nodes(G.probe.node, G.probe.elem, G.probe_face, G.probe_edge, head, ent_nd, 64) : 0;
            if (n_ent > 0 && (G.probe_show_avg_nodes || hovered))
                draw_entity_nodes(cv, s, ctx->style.window.background, ent_nd, n_ent, G.probe_node_val_color);
            float box[4], btn[4];
            draw_tag_box(cv, ctx->style.font, s, ctx->style.window.background, ctx->style.text.color,
                         ax0, ay0, ax, ay, G.probe_tag_off, G.probe_tag_size, line, hd, nl,
                         (G.has_field ? 1 : 0) + n_extra, live_probe_scalar(), ent_nd, n_ent,
                         G.probe_show_avg_nodes, G.probe_node_val_color,
                         show_pin, !pic, app_pin_find_probe() >= 0, hovered, box, btn);
            app_probe_tag_box(box, show_pin ? btn : NULL);
        }
    }
    nk_end(ctx);
    nk_style_pop_float(ctx);
    nk_style_pop_style_item(ctx);
}

/* the pinned probes: each renders its own kind, average, id_only, extra fields, size and detail groups */
void uii_window_pin_tags(struct nk_context* ctx, float s) {
    app_pin_tag_clear();
    if (!G.probe_tag || !G.loaded || G.n_pins <= 0) return;
    int live = app_pin_find_probe();
    bool pic = app_picture_busy();
    bool show_pin = G.probe_tag_pin_icon && !pic;
    int hov = pic ? -2 : app_label_hovered_tag();
    struct nk_rect wr = nk_rect(G.vp_x, G.vp_y, G.vp_w, G.vp_h);
    nk_style_push_style_item(ctx, &ctx->style.window.fixed_background, nk_style_item_color(nk_rgba(0, 0, 0, 0)));
    nk_style_push_float(ctx, &ctx->style.window.border, 0);
    if (nk_begin(ctx, "pintags", wr, NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_NO_INPUT | NK_WINDOW_BACKGROUND)) {
        nk_window_set_bounds(ctx, "pintags", wr);
        struct nk_command_buffer* cv = nk_window_get_canvas(ctx);
        for (int i = 0; i < G.n_pins; i++) {
            if (i == live) continue;                /* already shown by the live probe tag with its pin lit */
            cv_pin* pin = &G.pins[i];
            float p[3], p0[3], ax, ay, ax0, ay0;
            if (!app_pin_anchor(i, p) || !app_project(v3_make(p[0], p[1], p[2]), &ax, &ay)) continue;
            if (!app_pin_anchor_undeformed(i, p0) || !app_project(v3_make(p0[0], p0[1], p0[2]), &ax0, &ay0)) { ax0 = ax; ay0 = ay; }
            int head = app_pick_head_of(pin->pick_kinds, pin->face, pin->edge[0]);
            static char more[TAG_MAX][TAG_W];
            char l1[128], l2[200], num[32];
            const char* line[TAG_MAX] = { l1, l2 };
            bool hd[TAG_MAX] = { 0 };
            what_text_for(&pin->probe, pin->face, pin->edge, pin->pick_kinds, pin->id_only, l1, sizeof l1);
            float v = app_pin_value(i);
            fmt_num(num, sizeof num, v);
            if (G.has_field && app_field_category(v)) snprintf(num, sizeof num, "%s", app_field_category(v));
            bool is_avg = pin->avg || head == CV_PK_FACE || head == CV_PK_EDGE;
            if (G.has_field) snprintf(l2, sizeof l2, is_avg ? "%s (averaged) = %s" : "%s = %s", G.field_label, num);
            else snprintf(l2, sizeof l2, "no field");
            int nl = G.has_field ? 2 : 1;
            int n_extra = append_extra_fields(pin->tag_fields, pin->probe.node, pin->probe.elem, pin->face, pin->edge,
                                              head, pin->avg, more, line, hd, nl, TAG_MAX);
            nl += n_extra;
            if (pin->tag_groups) {
                cv_pick sp = G.probe; uint32_t sf = G.probe_face, se[3]; memcpy(se, G.probe_edge, sizeof se);
                int sk = G.pick_kinds, sg = G.tag_groups; bool son = G.probe_on;
                G.probe = pin->probe; G.probe_face = pin->face; memcpy(G.probe_edge, pin->edge, sizeof G.probe_edge);
                G.pick_kinds = pin->pick_kinds; G.tag_groups = pin->tag_groups; G.probe_on = true;
                int nm = uii_details_tag(line + nl, hd + nl, TAG_MAX - nl);
                for (int k = nl; k < nl + nm; k++) {
                    snprintf(more[k], sizeof more[k], "%s", line[k]);
                    line[k] = more[k];
                }
                nl += nm;
                G.probe = sp; G.probe_face = sf; memcpy(G.probe_edge, se, sizeof G.probe_edge);
                G.pick_kinds = sk; G.tag_groups = sg; G.probe_on = son;
            }
            uint32_t ent_nd[64];
            int n_ent = (head == CV_PK_ELEM || head == CV_PK_FACE || head == CV_PK_EDGE || pin->avg)
                      ? app_avg_nodes(pin->probe.node, pin->probe.elem, pin->face, pin->edge, head, ent_nd, 64) : 0;
            bool is_hov = (hov == i);
            if (n_ent > 0 && (pin->show_avg_nodes || is_hov))
                draw_entity_nodes(cv, s, ctx->style.window.background, ent_nd, n_ent, pin->node_val_color);
            float box[4], btn[4];
            draw_tag_box(cv, ctx->style.font, s, ctx->style.window.background, ctx->style.text.color,
                         ax0, ay0, ax, ay, pin->off, pin->size, line, hd, nl,
                         (G.has_field ? 1 : 0) + n_extra, v, ent_nd, n_ent,
                         pin->show_avg_nodes, pin->node_val_color,
                         show_pin, !pic, true, is_hov, box, btn);
            app_pin_tag_box(i, box, show_pin ? btn : NULL);
        }
    }
    nk_end(ctx);
    nk_style_pop_float(ctx);
    nk_style_pop_style_item(ctx);
}

/* centered confirmation dialog for Delete all pinned tags */
void uii_window_pins_confirm(struct nk_context* ctx, float s, float row, float W, float H) {
    if (!G.pins_del_confirm || G.n_pins <= 0) { G.pins_del_confirm = false; return; }
    float w = 280 * s, h = 104 * s;
    struct nk_rect r = nk_rect((W - w) * 0.5f, (H - h) * 0.5f, w, h);
    if (nk_begin(ctx, "Delete all pinned tags?", r, NK_WINDOW_BORDER | NK_WINDOW_TITLE | NK_WINDOW_NO_SCROLLBAR)) {
        nk_window_set_bounds(ctx, "Delete all pinned tags?", r);
        char msg[64];
        snprintf(msg, sizeof msg, "Delete all %d pinned tag%s?", G.n_pins, G.n_pins == 1 ? "" : "s");
        nk_layout_row_dynamic(ctx, row, 1);
        nk_label(ctx, msg, NK_TEXT_CENTERED);
        nk_layout_row_dynamic(ctx, row, 2);
        if (nk_button_label(ctx, "Delete all")) { app_pin_clear(); G.pins_del_confirm = false; }
        if (nk_button_label(ctx, "Cancel")) G.pins_del_confirm = false;
    }
    nk_end(ctx);
}
