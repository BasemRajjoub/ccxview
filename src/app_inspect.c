/* app_inspect.c -- what a click probes besides the node (G.pick_kinds, several at
   once): the element, the face of it under the cursor, the element's edge nearest
   the cursor; each kind ticked outlined in the view as the selection is (its faces
   toned, its lines), the nodes of the face or edge and the field over them for the
   Inspector. */
#include "app_int.h"
#include "pickinfo.h"
#include "seltopo.h"
#include <math.h>

void app_pick_clear(void) { G.probe_face = G.probe_edge[0] = G.probe_edge[1] = G.probe_edge[2] = UINT32_MAX; }

/* a node where it is drawn: displaced as the shape is on screen */
static void shown_at(uint32_t n, float p[3]) {
    float sc = G.deform ? G.deform_scale * G.anim_factor : 0.f, sc2 = G.deform ? G.deform_scale * G.anim_factor2 : 0.f;
    for (int q = 0; q < 3; q++)
        p[q] = G.frd.xyz[3 * n + q] + (G.disp ? sc * G.disp[3 * n + q] : 0) + (G.disp2 ? sc2 * G.disp2[3 * n + q] : 0);
}

/* the squared distance from h to the segment a b (as drawn) */
static float seg_d2(const float h[3], uint32_t a, uint32_t b) {
    float A[3], B[3], d[3], t = 0, l = 0, e = 0;
    shown_at(a, A); shown_at(b, B);
    for (int q = 0; q < 3; q++) { d[q] = B[q] - A[q]; t += (h[q] - A[q]) * d[q]; l += d[q] * d[q]; }
    t = l > 0 ? CV_MIN(CV_MAX(t / l, 0.f), 1.f) : 0.f;
    for (int q = 0; q < 3; q++) { float x = A[q] + t * d[q] - h[q]; e += x * x; }
    return e;
}

void app_pick_face_edge(const cv_pick* p, const float o[3], const float d[3], uint32_t* face, uint32_t edge[3]) {
    *face = edge[0] = edge[1] = edge[2] = UINT32_MAX;
    if (!p->hit || p->elem >= G.frd.n_elems) return;
    if (p->tri != UINT32_MAX) {
        uint32_t k = cv_skin_face_of_tri(&G.frd, &G.skin, p->tri);
        if (k != UINT32_MAX) *face = G.skin.face[k];
    }
    /* the element's edge nearest the point clicked */
    float h[3] = { o[0] + d[0] * p->t, o[1] + d[1] * p->t, o[2] + d[2] * p->t };
    uint32_t ed[32][3], ring[8];
    int n = cv_elem_edges(&G.frd, p->elem, ed, 32), best = -1;
    int nr = *face != UINT32_MAX ? cv_face_ring(&G.frd, *face >> 3, (int)(*face & 7), ring) : 0;
    float bd = INFINITY;
    for (int i = 0; i < n; i++) {
        int on = 0;                                  /* one of the face clicked: not one running away behind it */
        for (int j = 0; j < nr; j++) on += ring[j] == ed[i][0] || ring[j] == ed[i][1];
        if (nr && on < 2) continue;
        float e = ed[i][2] == UINT32_MAX ? seg_d2(h, ed[i][0], ed[i][1])
                : CV_MIN(seg_d2(h, ed[i][0], ed[i][2]), seg_d2(h, ed[i][2], ed[i][1]));
        if (e < bd) { bd = e; best = i; }
    }
    if (best >= 0) memcpy(edge, ed[best], sizeof ed[best]);
}

void app_pick_kind_apply(const float o[3], const float d[3]) {
    app_pick_clear();
    /* both, whatever the kinds: another kind ticked in the Inspector shows at once */
    if (G.probe_on) app_pick_face_edge(&G.probe, o, d, &G.probe_face, G.probe_edge);
}

int app_pick_head(void) {
    if (app_pk(CV_PK_FACE) && G.probe_face != UINT32_MAX) return CV_PK_FACE;
    if (app_pk(CV_PK_EDGE) && G.probe_edge[0] != UINT32_MAX) return CV_PK_EDGE;
    if (app_pk(CV_PK_NODE)) return CV_PK_NODE;
    if (app_pk(CV_PK_ELEM)) return CV_PK_ELEM;
    return app_pk(CV_PK_FACE) ? CV_PK_FACE : CV_PK_EDGE;   /* the face or edge ticked, none picked */
}

int app_pick_nodes_of(int kind, uint32_t out[8]) {
    if (!G.probe_on) return 0;
    if (kind == CV_PK_FACE && G.probe_face != UINT32_MAX && (G.probe_face >> 3) < G.frd.n_elems)
        return cv_face_ring(&G.frd, G.probe_face >> 3, (int)(G.probe_face & 7), out);
    if (kind == CV_PK_EDGE && G.probe_edge[0] < G.frd.n_nodes) {
        int n = 0;
        out[n++] = G.probe_edge[0];
        if (G.probe_edge[2] != UINT32_MAX) out[n++] = G.probe_edge[2];
        out[n++] = G.probe_edge[1];
        return n;
    }
    return 0;
}

int app_pick_nodes(uint32_t out[8]) { return app_pick_nodes_of(app_pick_head(), out); }

float app_pick_average_of(int kind) {
    uint32_t nd[8];
    int n = app_pick_nodes_of(kind, nd);
    if (!n || !G.has_field) return NAN;
    if (app_en_active()) {                          /* the probed element's own values at those nodes */
        double s = 0;
        for (int i = 0; i < n; i++) s += app_en_probe(G.probe.elem, nd[i]);
        return (float)(s / n);
    }
    if (G.elem_mode || G.field_src == 1) return G.elem_val ? G.elem_val[G.probe.elem] : NAN;
    if (!G.scalar) return NAN;
    double s = 0;
    for (int i = 0; i < n; i++) s += G.scalar[nd[i]];
    return (float)(s / n);
}

float app_pick_average(void) { return app_pick_average_of(app_pick_head()); }

bool app_pick_anchor_undeformed(float p[3]) {
    if (!G.loaded || !G.probe_on || G.probe.elem >= G.frd.n_elems || G.probe.node >= G.frd.n_nodes) return false;
    uint32_t r[32];
    int h = app_pick_head(), n = app_pick_nodes(r);
    if (!n && (h == CV_PK_FACE || h == CV_PK_EDGE)) return false;
    if (!n && h == CV_PK_ELEM) {
        uint32_t a = G.frd.eoff[G.probe.elem];
        n = (int)CV_MIN(G.frd.eoff[G.probe.elem + 1] - a, 32u);
        for (int i = 0; i < n; i++) r[i] = G.frd.conn[a + i];
    }
    if (!n) { r[0] = G.probe.node; n = 1; }
    p[0] = p[1] = p[2] = 0;
    for (int i = 0; i < n; i++) {
        const float* q = G.frd.xyz + 3 * r[i];
        for (int k = 0; k < 3; k++) p[k] += q[k] / (float)n;
    }
    return true;
}

bool app_pick_anchor(float p[3]) {
    if (!G.loaded || !G.probe_on || G.probe.elem >= G.frd.n_elems || G.probe.node >= G.frd.n_nodes) return false;
    uint32_t r[32];
    int h = app_pick_head(), n = app_pick_nodes(r);
    if (!n && (h == CV_PK_FACE || h == CV_PK_EDGE)) return false;
    if (!n && h == CV_PK_ELEM) {                     /* the element: the centre of its nodes */
        uint32_t a = G.frd.eoff[G.probe.elem];
        n = (int)CV_MIN(G.frd.eoff[G.probe.elem + 1] - a, 32u);
        for (int i = 0; i < n; i++) r[i] = G.frd.conn[a + i];
    }
    if (!n) { r[0] = G.probe.node; n = 1; }
    p[0] = p[1] = p[2] = 0;
    for (int i = 0; i < n; i++) { float q[3]; shown_at(r[i], q); for (int k = 0; k < 3; k++) p[k] += q[k] / n; }
    return true;
}

static void push_node(cv_fvec* pos, cv_fvec* disp, uint32_t i) {
    float d6[6];
    app_node_disp6(i, d6);
    if (cv_reserve(*pos, pos->n + 3)) for (int q = 0; q < 3; q++) pos->a[pos->n++] = G.frd.xyz[3 * i + q];
    if (cv_reserve(*disp, disp->n + 6)) for (int q = 0; q < 6; q++) disp->a[disp->n++] = d6[q];
}

static void push_val(cv_fvec* val, uint32_t node) {
    float v = !G.has_field ? 0.f : app_en_active() ? app_en_probe(G.probe.elem, node)
            : G.elem_mode && G.elem_val ? G.elem_val[G.probe.elem] : G.scalar ? G.scalar[node] : 0.f;
    if (cv_reserve(*val, val->n + 1)) val->a[val->n++] = v;
}

/* a line along a ring of nodes, closed or not, as vertex pairs */
static void push_ring(cv_fvec* pos, cv_fvec* disp, const uint32_t* r, int n, bool closed) {
    for (int i = 0; i + 1 < n + closed; i++) { push_node(pos, disp, r[i]); push_node(pos, disp, r[(i + 1) % n]); }
}

/* the outline and toned faces of what is probed, each kind ticked: the element (its
   edges, its skin triangles), the face (its ring, its skin triangles), the edge (its
   line); a node has its ball already (app_path.c) */
static void refresh(void) {
    cv_render_aux(CV_AUX_PICKLN, NULL, NULL, NULL, 0);
    cv_render_aux(CV_AUX_PICKTRI, NULL, NULL, NULL, 0);
    cv_render_aux(CV_AUX_PICKDOT, NULL, NULL, NULL, 0);
    if (!G.loaded || !G.probe_on || G.probe.elem >= G.frd.n_elems) return;
    cv_fvec pos = {0}, disp = {0}, tp = {0}, td = {0}, val = {0};
    bool vals = G.has_field, el = app_pk(CV_PK_ELEM);
    uint32_t e = G.probe.elem, r[8];
    if (el) {
        uint32_t ed[32][3];
        int n = cv_elem_edges(&G.frd, e, ed, 32);
        for (int i = 0; i < n; i++) {
            bool m = ed[i][2] != UINT32_MAX && G.mid_faces;
            uint32_t q[3] = { ed[i][0], m ? ed[i][2] : ed[i][1], ed[i][1] };
            push_ring(&pos, &disp, q, m ? 3 : 2, false);
        }
        for (size_t t = 0; t < G.skin.n_tri; t++)
            if (G.skin.tri_elem[t] == e)
                for (int j = 0; j < 3; j++) { push_node(&tp, &td, G.skin.tri[3 * t + j]); push_val(&val, G.skin.tri[3 * t + j]); }
    }
    if (app_pk(CV_PK_FACE) && G.probe_face != UINT32_MAX) {
        int n = G.mid_faces ? app_pick_nodes_of(CV_PK_FACE, r) : cv_elem_face_corners(&G.frd, G.probe_face >> 3, (int)(G.probe_face & 7), r);
        push_ring(&pos, &disp, r, n, true);
        for (size_t t = 0; t < G.skin.n_tri && !el; t++) {   /* the face's own skin triangles: toned, not redrawn (the element's hold them) */
            if (G.skin.tri_elem[t] != e) continue;
            uint32_t k = cv_skin_face_of_tri(&G.frd, &G.skin, (uint32_t)t);
            if (k == UINT32_MAX || G.skin.face[k] != G.probe_face) continue;
            for (int j = 0; j < 3; j++) { push_node(&tp, &td, G.skin.tri[3 * t + j]); push_val(&val, G.skin.tri[3 * t + j]); }
        }
    }
    if (app_pk(CV_PK_EDGE)) {
        int n = app_pick_nodes_of(CV_PK_EDGE, r);
        if (n == 3 && !G.mid_faces) { r[1] = r[2]; n = 2; }   /* drawn straight between the corners, as the mesh is */
        push_ring(&pos, &disp, r, n, false);
    }
    app_aux_upload(CV_AUX_PICKLN, &pos, &disp, NULL);
    app_aux_dots(CV_AUX_PICKDOT, &pos, &disp);
    app_aux_upload(CV_AUX_PICKTRI, &tp, &td, vals ? val.a : NULL);
    cv_free_vec(pos); cv_free_vec(disp); cv_free_vec(tp); cv_free_vec(td); cv_free_vec(val);
}

/* redrawn when the probe, the kind, or the model, step or field under them change */
void app_pick_sync(void) {
    uint64_t k[] = { G.loaded, (uintptr_t)G.frd.xyz, (uintptr_t)G.disp, (uintptr_t)G.skin.tri, (uint64_t)G.step,
                     (uint64_t)G.field_gen, G.mid_faces, G.probe_on, G.probe.elem, (uint64_t)G.pick_kinds, G.probe_face,
                     G.probe_edge[0], G.probe_edge[1], G.elem_mode };
    static uint64_t last[sizeof k / sizeof k[0]];
    if (!memcmp(k, last, sizeof k)) return;
    memcpy(last, k, sizeof k);
    refresh();
}

/* ---- pinned probes and averaging ------------------------------------------------------- */

bool app_node_shown_pos(uint32_t node, float p[3]) {
    if (!G.loaded || node >= G.frd.n_nodes) return false;
    shown_at(node, p);
    return true;
}

int app_pick_head_of(int kinds, uint32_t face, uint32_t edge0) {
    if ((kinds >> CV_PK_FACE & 1) && face != UINT32_MAX) return CV_PK_FACE;
    if ((kinds >> CV_PK_EDGE & 1) && edge0 != UINT32_MAX) return CV_PK_EDGE;
    if (kinds >> CV_PK_NODE & 1) return CV_PK_NODE;
    if (kinds >> CV_PK_ELEM & 1) return CV_PK_ELEM;
    return (kinds >> CV_PK_FACE & 1) ? CV_PK_FACE : CV_PK_EDGE;
}

/* nodes included in an averaged inspection: face ring, edge nodes, element's nodes,
   or (for a node) the node plus its 1-ring neighbours from incident elements */
int app_avg_nodes(uint32_t node, uint32_t elem, uint32_t face, const uint32_t edge[3], int head, uint32_t* out, int max) {
    if (!G.loaded || max <= 0) return 0;
    if (head == CV_PK_FACE && face != UINT32_MAX && (face >> 3) < G.frd.n_elems) {
        uint32_t r[8];
        int n = cv_face_ring(&G.frd, face >> 3, (int)(face & 7), r);
        n = CV_MIN(n, max);
        for (int i = 0; i < n; i++) out[i] = r[i];
        return n;
    }
    if (head == CV_PK_EDGE && edge && edge[0] < G.frd.n_nodes) {
        int n = 0;
        if (n < max) out[n++] = edge[0];
        if (edge[2] != UINT32_MAX && edge[2] < G.frd.n_nodes && n < max) out[n++] = edge[2];
        if (edge[1] < G.frd.n_nodes && n < max) out[n++] = edge[1];
        return n;
    }
    if (head == CV_PK_ELEM && elem < G.frd.n_elems) {
        uint32_t a = G.frd.eoff[elem], b = G.frd.eoff[elem + 1];
        int n = 0;
        for (uint32_t k = a; k < b && n < max; k++) out[n++] = G.frd.conn[k];
        return n;
    }
    if (node >= G.frd.n_nodes) return 0;
    /* node 1-ring cache: avoid rescanning all elements every frame for the same node */
    static uint32_t c_node = UINT32_MAX, c_ne, c_nn, c_buf[64];
    static int c_n;
    if (c_node != node || c_ne != G.frd.n_elems || c_nn != G.frd.n_nodes) {
        c_node = node; c_ne = G.frd.n_elems; c_nn = G.frd.n_nodes;
        c_n = 0;
        c_buf[c_n++] = node;
        for (uint32_t e = 0; e < G.frd.n_elems && c_n < 64; e++) {
            uint32_t a = G.frd.eoff[e], b = G.frd.eoff[e + 1];
            bool has = false;
            for (uint32_t k = a; k < b; k++) if (G.frd.conn[k] == node) { has = true; break; }
            if (!has) continue;
            for (uint32_t k = a; k < b && c_n < 64; k++) {
                uint32_t u = G.frd.conn[k];
                bool dup = false;
                for (int j = 0; j < c_n; j++) if (c_buf[j] == u) { dup = true; break; }
                if (!dup) c_buf[c_n++] = u;
            }
        }
    }
    int n = CV_MIN(c_n, max);
    for (int i = 0; i < n; i++) out[i] = c_buf[i];
    return n;
}

float app_avg_value(uint32_t node, uint32_t elem, uint32_t face, const uint32_t edge[3], int head) {
    if (!G.has_field) return NAN;
    uint32_t nd[64];
    int n = app_avg_nodes(node, elem, face, edge, head, nd, 64);
    if (!n) return NAN;
    if (head != CV_PK_NODE && app_en_active()) {
        double s = 0; int c = 0;
        for (int i = 0; i < n; i++) { float v = app_en_probe(elem, nd[i]); if (v == v) { s += v; c++; } }
        return c ? (float)(s / c) : NAN;
    }
    if ((G.elem_mode || G.field_src == 1) && G.elem_val) {
        if (head != CV_PK_NODE) return elem < G.frd.n_elems ? G.elem_val[elem] : NAN;
        double s = 0; int c = 0;
        for (uint32_t e = 0; e < G.frd.n_elems; e++) {
            uint32_t a = G.frd.eoff[e], b = G.frd.eoff[e + 1];
            for (uint32_t k = a; k < b; k++) if (G.frd.conn[k] == node) {
                float v = G.elem_val[e];
                if (v == v) { s += v; c++; }
                break;
            }
        }
        return c ? (float)(s / c) : NAN;
    }
    if (!G.scalar) return NAN;
    double s = 0; int c = 0;
    for (int i = 0; i < n; i++) { float v = G.scalar[nd[i]]; if (v == v) { s += v; c++; } }
    return c ? (float)(s / c) : NAN;
}

int app_pin_find_probe(void) {
    if (!G.loaded || !G.probe_on || G.probe.elem >= G.frd.n_elems || G.probe.node >= G.frd.n_nodes) return -1;
    if (G.pin_sel >= 0 && G.pin_sel < G.n_pins) return G.pin_sel;
    int h = app_pick_head();
    for (int i = 0; i < G.n_pins; i++) {
        int ph = app_pick_head_of(G.pins[i].pick_kinds, G.pins[i].face, G.pins[i].edge[0]);
        if (ph != h) continue;
        if (h == CV_PK_ELEM && G.pins[i].probe.elem == G.probe.elem) return i;
        if (h == CV_PK_NODE && G.pins[i].probe.node == G.probe.node) return i;
        if (h == CV_PK_FACE && G.pins[i].face == G.probe_face) return i;
        if (h == CV_PK_EDGE && G.pins[i].edge[0] == G.probe_edge[0] && G.pins[i].edge[1] == G.probe_edge[1]) return i;
    }
    return -1;
}

static void pin_fill_from_live(cv_pin* p) {
    p->probe = G.probe;
    p->face = G.probe_face;
    memcpy(p->edge, G.probe_edge, sizeof p->edge);
    p->pick_kinds = G.pick_kinds;
    p->tag_groups = G.tag_groups;
    p->tag_fields = G.tag_fields;
    p->avg = G.probe_avg;
    p->id_only = G.probe_id_only;
    p->show_avg_nodes = G.probe_show_avg_nodes;
    p->node_val_color = G.probe_node_val_color;
    p->off[0] = G.probe_tag_off[0];
    p->off[1] = G.probe_tag_off[1];
    p->size[0] = G.probe_tag_size[0];
    p->size[1] = G.probe_tag_size[1];
}

bool app_pin_add(void) {
    if (!G.loaded || !G.probe_on || G.probe.elem >= G.frd.n_elems || G.probe.node >= G.frd.n_nodes) return false;
    int ex = app_pin_find_probe();
    if (ex >= 0) { pin_fill_from_live(&G.pins[ex]); G.pin_sel = ex; return true; }
    if (G.n_pins >= (int)CV_COUNT(G.pins)) return false;
    pin_fill_from_live(&G.pins[G.n_pins]);
    G.pin_sel = G.n_pins++;
    return true;
}

bool app_pin_remove(int i) {
    if (i < 0 || i >= G.n_pins) return false;
    memmove(G.pins + i, G.pins + i + 1, (size_t)(G.n_pins - i - 1) * sizeof G.pins[0]);
    G.n_pins--;
    if (G.pin_sel == i) G.pin_sel = -1;
    else if (G.pin_sel > i) G.pin_sel--;
    return true;
}

bool app_pin_toggle(void) {
    int i = app_pin_find_probe();
    return i >= 0 ? app_pin_remove(i) : app_pin_add();
}

void app_pin_select(int i) {
    if (i < 0 || i >= G.n_pins || !G.loaded) return;
    const cv_pin* p = &G.pins[i];
    G.probe = p->probe;
    G.probe_face = p->face;
    memcpy(G.probe_edge, p->edge, sizeof G.probe_edge);
    G.pick_kinds = p->pick_kinds ? p->pick_kinds : (1 << CV_PK_NODE);
    G.tag_groups = p->tag_groups;
    G.tag_fields = p->tag_fields;
    G.probe_avg = p->avg;
    G.probe_id_only = p->id_only;
    G.probe_show_avg_nodes = p->show_avg_nodes;
    G.probe_node_val_color = p->node_val_color;
    G.probe_tag_off[0] = p->off[0];
    G.probe_tag_off[1] = p->off[1];
    G.probe_tag_size[0] = p->size[0];
    G.probe_tag_size[1] = p->size[1];
    G.probe_on = true;
    G.probe_tag = true;
    G.pin_sel = i;
    app_pick_sync();
}

void app_pin_sync(void) {
    if (G.pin_sel >= 0 && G.pin_sel < G.n_pins) {
        cv_pin* p = &G.pins[G.pin_sel];
        p->pick_kinds = G.pick_kinds;
        p->tag_groups = G.tag_groups;
        p->tag_fields = G.tag_fields;
        p->avg = G.probe_avg;
        p->id_only = G.probe_id_only;
        p->show_avg_nodes = G.probe_show_avg_nodes;
        p->node_val_color = G.probe_node_val_color;
        p->off[0] = G.probe_tag_off[0];
        p->off[1] = G.probe_tag_off[1];
        p->size[0] = G.probe_tag_size[0];
        p->size[1] = G.probe_tag_size[1];
    }
}

void app_pin_clear(void) { G.n_pins = 0; G.pin_sel = -1; }

float app_pin_value(int i) {
    if (i < 0 || i >= G.n_pins || !G.has_field) return NAN;
    const cv_pin* p = &G.pins[i];
    int h = app_pick_head_of(p->pick_kinds, p->face, p->edge[0]);
    if (p->avg || h == CV_PK_FACE || h == CV_PK_EDGE)
        return app_avg_value(p->probe.node, p->probe.elem, p->face, p->edge, h);
    if (h == CV_PK_ELEM) {
        if (p->probe.elem >= G.frd.n_elems) return NAN;
        if ((G.elem_mode || G.field_src == 1) && G.elem_val) return G.elem_val[p->probe.elem];
        return app_avg_value(p->probe.node, p->probe.elem, p->face, p->edge, CV_PK_ELEM);
    }
    if (app_en_active()) return app_en_probe(p->probe.elem, p->probe.node);
    return p->probe.node < G.frd.n_nodes && G.scalar ? G.scalar[p->probe.node] : NAN;
}

bool app_pin_anchor(int i, float out[3]) {
    if (i < 0 || i >= G.n_pins || !G.loaded) return false;
    const cv_pin* p = &G.pins[i];
    int h = app_pick_head_of(p->pick_kinds, p->face, p->edge[0]);
    uint32_t r[32];
    int n = 0;
    if (h == CV_PK_FACE || h == CV_PK_EDGE || h == CV_PK_ELEM)
        n = app_avg_nodes(p->probe.node, p->probe.elem, p->face, p->edge, h, r, 32);
    if (!n) {
        if (p->probe.node >= G.frd.n_nodes) return false;
        r[0] = p->probe.node; n = 1;
    }
    out[0] = out[1] = out[2] = 0;
    for (int k = 0; k < n; k++) { float q[3]; shown_at(r[k], q); for (int c = 0; c < 3; c++) out[c] += q[c] / (float)n; }
    return true;
}

bool app_pin_anchor_undeformed(int i, float out[3]) {
    if (i < 0 || i >= G.n_pins || !G.loaded) return false;
    const cv_pin* p = &G.pins[i];
    int h = app_pick_head_of(p->pick_kinds, p->face, p->edge[0]);
    uint32_t r[32];
    int n = 0;
    if (h == CV_PK_FACE || h == CV_PK_EDGE || h == CV_PK_ELEM)
        n = app_avg_nodes(p->probe.node, p->probe.elem, p->face, p->edge, h, r, 32);
    if (!n) {
        if (p->probe.node >= G.frd.n_nodes) return false;
        r[0] = p->probe.node; n = 1;
    }
    out[0] = out[1] = out[2] = 0;
    for (int k = 0; k < n; k++) {
        const float* q = G.frd.xyz + 3 * r[k];
        for (int c = 0; c < 3; c++) out[c] += q[c] / (float)n;
    }
    return true;
}

/* evaluate any step field fi at the probed entity (even when not currently plotted) */
bool app_extra_field_val(int fi, uint32_t node, uint32_t elem, uint32_t face, const uint32_t edge[3], int head, bool avg,
                         char* name_out, size_t name_n, float* val_out) {
    if (!G.loaded || G.frd.n_steps <= 0 || G.step < 0 || G.step >= G.frd.n_steps) return false;
    const cv_step* st = &G.frd.steps[G.step];
    if (fi < 0 || fi >= st->nfields) return false;
    const cv_field_desc* d = &st->fields[fi];
    if (d->elnod) return false;
    cv_scalar_opt opts[40];
    int nopt = cv_field_options(d, opts, 40);
    int comp = nopt > 0 ? opts[0].comp : 0;
    const char* clab = nopt > 0 ? opts[0].label : "";
    bool is_avg = avg || head == CV_PK_FACE || head == CV_PK_EDGE || head == CV_PK_ELEM;
    if (clab[0] && strcmp(clab, d->name) != 0)
        snprintf(name_out, name_n, is_avg ? "%s %s (averaged)" : "%s %s", d->name, clab);
    else
        snprintf(name_out, name_n, is_avg ? "%s (averaged)" : "%s", d->name);
    if (G.at_t0) { *val_out = 0.f; return true; }
    const float* raw = cache_get(G.step, fi);
    if (!raw) return false;
    uint32_t nd[64];
    int n = 0;
    if (is_avg) n = app_avg_nodes(node, elem, face, edge, head, nd, 64);
    else if (node < G.frd.n_nodes) { nd[0] = node; n = 1; }
    if (!n) return false;
    double sum = 0; int cnt = 0;
    for (int i = 0; i < n; i++) {
        if (nd[i] >= G.frd.n_nodes) continue;
        float sc = NAN;
        cv_field_scalar(raw + (size_t)nd[i] * d->ncomp, d->ncomp, 1, comp, &sc);
        if (sc == sc) { sum += sc; cnt++; }
    }
    *val_out = cnt ? (float)(sum / cnt) : NAN;
    return true;
}
