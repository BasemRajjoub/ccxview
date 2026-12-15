/* ui_sample.c -- the built-in samples: the buttons in the empty view (one click opens one)
   and the Samples window, where a sample's parameters are set before it is generated. */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include "ui_int.h"
#include "sample.h"
#include <math.h>

#define WIN "Samples"
enum { NS_MAX = 16, COLS = 3 };

static double par[NS_MAX][CV_SAMPLE_PARAMS];
static bool   par_set;
static int    cur;

static void par_default(int i) {
    for (int k = 0; k < CV_SAMPLE_PARAMS; k++) par[i][k] = cv_sample_at(i)->par[k].def;
}
static int ns(void) { return CV_MIN(cv_sample_count(), NS_MAX); }

static void fmt_count(char* out, size_t n, double v) {
    if (v >= 1e6) snprintf(out, n, "%.2f million elements", v / 1e6);
    else if (v >= 1e4) snprintf(out, n, "%.0f thousand elements", v / 1e3);
    else snprintf(out, n, "%.0f elements", v);
}

int sample_list_rows(void) { return G.sample_list ? 2 + (ns() + COLS - 1) / COLS : 0; }

/* the empty view's buttons: a label, the samples three to a row, the parameters' button */
void sample_list(struct nk_context* ctx) {
    if (!G.sample_list) return;
    uik_cols(ctx, 1);
    nk_label_colored(ctx, "Or try a sample, generated on the spot", NK_TEXT_CENTERED, P.dim);
    uik_cols(ctx, COLS);
    for (int i = 0; i < ns(); i++) {
        const cv_sample* s = cv_sample_at(i);
        double def[CV_SAMPLE_PARAMS];
        for (int k = 0; k < CV_SAMPLE_PARAMS; k++) def[k] = s->par[k].def;
        static char t[NS_MAX][400];
        char c[48] = "";
        if (s->count) fmt_count(c, sizeof c, (double)s->count(def));
        snprintf(t[i], sizeof t[i], "%s\n%s", s->shows, c);
        tip(ctx, t[i]);
        if (nk_button_label(ctx, s->name)) app_sample_open(s, NULL);
    }
    uik_cols(ctx, 1);
    tip(ctx, "Choose a sample's size and shape, then generate it");
    if (nk_button_label(ctx, "Samples with your own parameters...")) G.show_samples = true;
}

void uii_window_samples(struct nk_context* ctx, float s, float row, int fw, int fh) {
    static bool was_open;
    if (!G.show_samples) { was_open = false; return; }
    if (!par_set) { for (int i = 0; i < ns(); i++) par_default(i); par_set = true; }
    if (!was_open) {                              /* opens on the sample on screen, as it was generated */
        double p[CV_SAMPLE_PARAMS];
        const cv_sample* on = app_sample_shown(p);
        for (int i = 0; on && i < ns(); i++) if (cv_sample_at(i) == on) { cur = i; memcpy(par[i], p, sizeof par[i]); }
        nk_window_show(ctx, WIN, NK_SHOWN);
    }
    was_open = true;
    float w = CV_MIN(460 * s, fw * 0.9f), h = CV_MIN(fh * 0.85f, row * 22);
    if (nk_begin(ctx, WIN, nk_rect(fw - w - 24 * s, (fh - h) / 2, w, h),
                 NK_WINDOW_TITLE | NK_WINDOW_MOVABLE | NK_WINDOW_SCALABLE | NK_WINDOW_CLOSABLE | NK_WINDOW_BORDER)) {
        uik_cols(ctx, COLS);
        for (int i = 0; i < ns(); i++) {
            const cv_sample* a = cv_sample_at(i);
            char mark[40];
            snprintf(mark, sizeof mark, "#sample %s", a->id);
            uii_test_mark(ctx, mark);
            nk_bool on = i == cur;
            if (nk_selectable_label(ctx, a->name, NK_TEXT_CENTERED, &on) && on) cur = i;
        }
        const cv_sample* a = cv_sample_at(cur);
        double* p = par[cur];
        nk_layout_row_dynamic(ctx, row * 2.2f, 1);
        nk_label_colored_wrap(ctx, a->shows, P.dim);
        for (int k = 0; k < cv_sample_npar(a); k++) {
            const cv_sample_param* q = &a->par[k];
            if (q->step == 1) {
                int v = (int)lround(p[k]);
                if (uik_slider_i(ctx, q->label, &v, (int)q->lo, (int)q->hi, NULL, q->tip)) p[k] = v;
            } else {
                float v = (float)p[k];
                if (uik_float(ctx, q->label, &v, (float)q->lo, (float)q->hi, (float)q->step, q->tip)) p[k] = v;
            }
        }
        char c[48], t[96];
        double n = a->count ? (double)a->count(p) : 0;
        fmt_count(c, sizeof c, n);
        snprintf(t, sizeof t, "About %s%s", c, n > 3e6 ? ": needs a strong graphics card" : "");
        uik_cols(ctx, 1);
        nk_label_colored(ctx, t, NK_TEXT_LEFT, n > 3e6 ? P.warn : P.dim);
        uik_cols(ctx, 2);
        tip(ctx, "Build this model and open it. The one open now is closed");
        if (nk_button_label(ctx, "Generate")) app_sample_open(a, p);
        tip(ctx, "This sample's parameters as they were");
        if (nk_button_label(ctx, "Defaults")) par_default(cur);
        uik_cols(ctx, 1);
        nk_label_colored(ctx, "The results are made up, not solved.", NK_TEXT_LEFT, P.dim);
    }
    if (nk_window_is_hidden(ctx, WIN)) G.show_samples = false;
    nk_end(ctx);
}
