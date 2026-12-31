/* app_labelpos.c -- labels moved by hand: a label dragged on the model to where it
   reads best keeps a pixel offset from its point, by its key (kind and id, see
   app_label.c), so it stays by its point through zoom and turn. A moved label is
   pinned: never thinned away, the others keep clear of it, a leader runs from its
   point. Kept per model in the post-processing file; a key that no label has any
   more (after a renumbering) is kept and does nothing. */
#include "app_int.h"
#include "ui.h"
#include "sokol_app.h"

enum { MOVED_MAX = 4000 };              /* the anchors hold the entry's number in 16 bits */
static struct { CV_VEC(cv_label_off) a; unsigned gen; } MV;
static struct { bool on, tag, resize; int pin; cv_label_off key; } DR = { .pin = -1 };   /* the label, probe tag, or pinned tag being dragged/resized */
static struct { bool on; float r[4], btn[4]; } TG;          /* the probe's tag and its pin button, as drawn last frame */
static struct { bool on; float r[4], btn[4]; } PN[16];      /* each pinned tag and its unpin button, as drawn last frame */
static struct { bool on; cv_label_off key; } MK;           /* the moved label the context menu was opened on */

unsigned label_moved_gen(void) { return MV.gen; }
int label_moved_n(void) { return (int)MV.a.n; }
const cv_label_off* label_moved(int j) { return &MV.a.a[j]; }

int app_label_moved_count(void) { return (int)MV.a.n; }

bool app_label_moved_get(int i, cv_label_off* o) {
    if (i < 0 || (size_t)i >= MV.a.n) return false;
    *o = MV.a.a[i];
    return true;
}

static int find(const char* kind, const char* id) {
    for (size_t j = 0; j < MV.a.n; j++) if (!strcmp(MV.a.a[j].kind, kind) && !strcmp(MV.a.a[j].id, id)) return (int)j;
    return -1;
}

bool app_label_move(const char* kind, const char* id, float dx, float dy) {
    if (!kind[0] || !id[0] || dx != dx || dy != dy) return false;
    dx = CV_MAX(-10000.f, CV_MIN(dx, 10000.f)); dy = CV_MAX(-10000.f, CV_MIN(dy, 10000.f));
    int j = find(kind, id);
    if (j < 0) {
        if (MV.a.n >= MOVED_MAX) return false;
        cv_label_off o = {0};
        snprintf(o.kind, sizeof o.kind, "%s", kind); snprintf(o.id, sizeof o.id, "%s", id);
        if (!cv_push(MV.a, o)) return false;
        j = (int)MV.a.n - 1;
    }
    MV.a.a[j].dx = dx; MV.a.a[j].dy = dy;
    MV.gen++;
    return true;
}

bool app_label_unmove(const char* kind, const char* id) {
    int j = find(kind, id);
    if (j < 0) return false;
    memmove(MV.a.a + j, MV.a.a + j + 1, (MV.a.n - (size_t)j - 1) * sizeof *MV.a.a);
    MV.a.n--;
    MV.gen++;
    return true;
}

void app_label_moved_clear(void) {
    if (MV.a.n) MV.gen++;
    MV.a.n = 0;
    DR.on = MK.on = false;
}

/* ---- the drag: a press on a label wins over the camera -------------------------------- */

bool app_label_at(float x, float y, cv_label_off* key) { return label_hit(x, y, key); }

static bool in_box(const float r[4], float x, float y) {
    return x >= r[0] && y >= r[1] && x < r[0] + r[2] && y < r[1] + r[3];
}

void app_probe_tag_box(const float r[4], const float btn[4]) {
    TG.on = r != NULL;
    if (r) memcpy(TG.r, r, sizeof TG.r);
    if (btn) memcpy(TG.btn, btn, sizeof TG.btn); else memset(TG.btn, 0, sizeof TG.btn);
}

bool app_probe_tag_shown(float r[4]) { if (TG.on && r) memcpy(r, TG.r, sizeof TG.r); return TG.on; }

void app_pin_tag_clear(void) { memset(PN, 0, sizeof PN); }

void app_pin_tag_box(int i, const float r[4], const float btn[4]) {
    if (i < 0 || i >= (int)CV_COUNT(PN)) return;
    PN[i].on = r != NULL;
    if (r) memcpy(PN[i].r, r, sizeof PN[i].r);
    if (btn) memcpy(PN[i].btn, btn, sizeof PN[i].btn); else memset(PN[i].btn, 0, sizeof PN[i].btn);
}

bool app_pin_click(float x, float y) {
    if (TG.on && TG.btn[2] > 0 && in_box(TG.btn, x, y)) { app_pin_toggle(); return true; }
    for (int i = G.n_pins - 1; i >= 0; i--) {
        if (i < (int)CV_COUNT(PN) && PN[i].on && PN[i].btn[2] > 0 && in_box(PN[i].btn, x, y)) {
            app_pin_remove(i);
            return true;
        }
    }
    return false;
}

static bool in_resize_grip(const float r[4], float x, float y, float s) {
    float g = 14.f * s;
    return x >= r[0] + r[2] - g && y >= r[1] + r[3] - g && x < r[0] + r[2] && y < r[1] + r[3];
}

static struct { double t; int who; } GRIP_CLK = { 0, -2 };  /* double-click on resize grip resets to auto-size */

/* the probe's tag first, then pinned tags, then model labels */
bool app_label_grab(float x, float y) {
    float s = CV_MAX(ui_scale(), 0.1f);
    double now = cv_now();
    DR.tag = TG.on && in_box(TG.r, x, y);
    DR.pin = -1;
    DR.resize = false;
    if (DR.tag) {
        DR.resize = in_resize_grip(TG.r, x, y, s);
        if (DR.resize) {
            if (GRIP_CLK.who == -1 && now - GRIP_CLK.t < 0.35) {
                G.probe_tag_size[0] = G.probe_tag_size[1] = 0.f;
                int pi = app_pin_find_probe();
                if (pi >= 0) G.pins[pi].size[0] = G.pins[pi].size[1] = 0.f;
                GRIP_CLK.who = -2;
                DR.on = DR.tag = DR.resize = false;
                return true;
            }
            GRIP_CLK.who = -1; GRIP_CLK.t = now;
            if (G.probe_tag_size[0] <= 0.f) G.probe_tag_size[0] = TG.r[2] / s;
            if (G.probe_tag_size[1] <= 0.f) G.probe_tag_size[1] = TG.r[3] / s;
        }
        DR.on = true;
        return true;
    }
    for (int i = G.n_pins - 1; i >= 0; i--) {
        if (i < (int)CV_COUNT(PN) && PN[i].on && in_box(PN[i].r, x, y)) {
            DR.pin = i;
            DR.resize = in_resize_grip(PN[i].r, x, y, s);
            if (DR.resize) {
                if (GRIP_CLK.who == i && now - GRIP_CLK.t < 0.35) {
                    G.pins[i].size[0] = G.pins[i].size[1] = 0.f;
                    GRIP_CLK.who = -2;
                    DR.on = DR.resize = false; DR.pin = -1;
                    return true;
                }
                GRIP_CLK.who = i; GRIP_CLK.t = now;
                if (G.pins[i].size[0] <= 0.f) G.pins[i].size[0] = PN[i].r[2] / s;
                if (G.pins[i].size[1] <= 0.f) G.pins[i].size[1] = PN[i].r[3] / s;
            }
            DR.on = true;
            return true;
        }
    }
    DR.on = label_hit(x, y, &DR.key);
    return DR.on;
}

void app_label_drag(float dx, float dy) {
    if (!DR.on) return;
    float s = CV_MAX(ui_scale(), 0.1f);          /* kept before the interface scale, as the label size */
    if (DR.tag) {
        if (DR.resize) {
            float old_h = G.probe_tag_size[1];
            G.probe_tag_size[0] = CV_MAX(100.f, CV_MIN(G.probe_tag_size[0] + dx / s, 1200.f));
            G.probe_tag_size[1] = CV_MAX(34.f, CV_MIN(G.probe_tag_size[1] + dy / s, 900.f));
            /* keep top-left corner anchored while resizing bottom-right */
            G.probe_tag_off[1] += (G.probe_tag_size[1] - old_h);
            int pi = app_pin_find_probe();
            if (pi >= 0) {
                G.pins[pi].size[0] = G.probe_tag_size[0]; G.pins[pi].size[1] = G.probe_tag_size[1];
                G.pins[pi].off[1] = G.probe_tag_off[1];
            }
        } else {
            G.probe_tag_off[0] = CV_MAX(-10000.f, CV_MIN(G.probe_tag_off[0] + dx / s, 10000.f));
            G.probe_tag_off[1] = CV_MAX(-10000.f, CV_MIN(G.probe_tag_off[1] + dy / s, 10000.f));
            int pi = app_pin_find_probe();
            if (pi >= 0) { G.pins[pi].off[0] = G.probe_tag_off[0]; G.pins[pi].off[1] = G.probe_tag_off[1]; }
        }
        return;
    }
    if (DR.pin >= 0 && DR.pin < G.n_pins) {
        if (DR.resize) {
            float old_h = G.pins[DR.pin].size[1];
            G.pins[DR.pin].size[0] = CV_MAX(100.f, CV_MIN(G.pins[DR.pin].size[0] + dx / s, 1200.f));
            G.pins[DR.pin].size[1] = CV_MAX(34.f, CV_MIN(G.pins[DR.pin].size[1] + dy / s, 900.f));
            /* keep top-left corner anchored while resizing bottom-right */
            G.pins[DR.pin].off[1] += (G.pins[DR.pin].size[1] - old_h);
        } else {
            G.pins[DR.pin].off[0] = CV_MAX(-10000.f, CV_MIN(G.pins[DR.pin].off[0] + dx / s, 10000.f));
            G.pins[DR.pin].off[1] = CV_MAX(-10000.f, CV_MIN(G.pins[DR.pin].off[1] + dy / s, 10000.f));
        }
        return;
    }
    DR.key.dx = CV_MAX(-10000.f, CV_MIN(DR.key.dx + dx / s, 10000.f));     /* as app_label_move keeps it */
    DR.key.dy = CV_MAX(-10000.f, CV_MIN(DR.key.dy + dy / s, 10000.f));
    app_label_move(DR.key.kind, DR.key.id, DR.key.dx, DR.key.dy);
}

void app_label_release(void) { DR.on = DR.tag = DR.resize = false; DR.pin = -1; }
bool app_label_dragging(void) { return DR.on; }
int  app_label_grabbed_pin(void) { return DR.on ? DR.pin : -1; }

static int HOV_TAG = -2;                /* -2 none, -1 live probe tag, >=0 pinned tag index */
int app_label_hovered_tag(void) { return HOV_TAG; }

void app_label_hover(float x, float y, bool active) {
    static int cur = 0;                 /* 0 default, 1 hand (pin icon), 2 resize_nwse (grip) */
    int want = 0, hov = -2;
    if (active) {
        float s = CV_MAX(ui_scale(), 0.1f);
        if (TG.on && in_box(TG.r, x, y)) {
            hov = -1;
            if (TG.btn[2] > 0 && in_box(TG.btn, x, y)) want = 1;
            else if (in_resize_grip(TG.r, x, y, s)) want = 2;
        } else {
            for (int i = G.n_pins - 1; i >= 0; i--) {
                if (i >= (int)CV_COUNT(PN) || !PN[i].on || !in_box(PN[i].r, x, y)) continue;
                hov = i;
                if (PN[i].btn[2] > 0 && in_box(PN[i].btn, x, y)) want = 1;
                else if (in_resize_grip(PN[i].r, x, y, s)) want = 2;
                break;
            }
        }
    }
    HOV_TAG = hov;
    if (want != cur) {
        cur = want;
        sapp_set_mouse_cursor(want == 2 ? SAPP_MOUSECURSOR_RESIZE_NWSE
                            : want == 1 ? SAPP_MOUSECURSOR_POINTING_HAND
                            : SAPP_MOUSECURSOR_DEFAULT);
    }
}

/* ---- the context menu's "Reset label" ------------------------------------------------- */

void app_label_menu_at(float x, float y) {
    MK.on = label_hit(x, y, &MK.key) && find(MK.key.kind, MK.key.id) >= 0;
}
bool app_label_menu_moved(void) { return MK.on && find(MK.key.kind, MK.key.id) >= 0; }
void app_label_menu_reset(void) {
    if (MK.on) app_label_unmove(MK.key.kind, MK.key.id);
    MK.on = false;
}
