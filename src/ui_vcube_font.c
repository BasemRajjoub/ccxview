/* ui_vcube_font.c -- the words on the view cube's faces: Inter baked at the size the
   cube needs, kept as glyph metrics (label.h) with its atlas in the cube's GL pass. */
#include "app.h"
#include "ui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "nk.h"
#include "sokol_nuklear.h"
#include <math.h>
#include "label.h"
#include "render_vcube.h"
#include "ui_int.h"

extern const unsigned char cv_font_text[];
extern const unsigned cv_font_text_size;

static struct {
    float px;
    struct nk_font_atlas atlas;
    bool live;
    cv_label_glyph g[95];               /* codepoints 32 .. 126 */
    cv_label_metrics m;
} F;

/* the metrics of the font baked at px (rebaked when it changes by a pixel); NULL if it cannot be */
const cv_label_metrics* vcube_font(float px) {
    px = floorf(px + 0.5f);
    if (px < 8.f) px = 8.f;
    if (px > 64.f) px = 64.f;
    if (F.live && F.px == px) return &F.m;
    if (F.live) { nk_font_atlas_clear(&F.atlas); F.live = false; cv_vcube_atlas(NULL, 0, 0); }
    nk_font_atlas_init_default(&F.atlas);
    nk_font_atlas_begin(&F.atlas);
    static const nk_rune range[] = { 32, 126, 0 };
    struct nk_font_config cfg = nk_font_config(px);
    cfg.range = range; cfg.oversample_h = 2; cfg.oversample_v = 2;      /* smooth: the words are turned and scaled */
    struct nk_font* font = nk_font_atlas_add_from_memory(&F.atlas, (void*)cv_font_text, cv_font_text_size, px, &cfg);
    int w = 0, h = 0;
    const void* pixels = font ? nk_font_atlas_bake(&F.atlas, &w, &h, NK_FONT_ATLAS_ALPHA8) : NULL;
    if (!pixels) { nk_font_atlas_clear(&F.atlas); return NULL; }
    cv_vcube_atlas(pixels, w, h);
    struct nk_draw_null_texture null = {0};
    nk_font_atlas_end(&F.atlas, nk_handle_id(0), &null);
    for (int c = 32; c <= 126; c++) {
        const struct nk_font_glyph* g = nk_font_find_glyph(font, (nk_rune)c);
        F.g[c - 32] = g ? (cv_label_glyph){ g->xadvance, g->x0, g->y0, g->x1, g->y1, g->u0, g->v0, g->u1, g->v1 } : (cv_label_glyph){0};
    }
    F.m = (cv_label_metrics){ F.g, 32, 95, px, null.uv.x, null.uv.y };
    F.px = px; F.live = true;
    return &F.m;
}

void vcube_font_free(void) {
    if (F.live) { nk_font_atlas_clear(&F.atlas); F.live = false; }
    cv_vcube_atlas(NULL, 0, 0);
}
