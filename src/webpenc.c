/* webpenc.c -- see webpenc.h. */
#include "webpenc.h"
#include "os.h"
#include "webp/encode.h"
#include "webp/mux.h"

/* the rows of rgba as a libwebp picture (top-down); alpha only if some pixel is not opaque */
static bool picture_from(WebPPicture* pic, const uint8_t* rgba, int w, int h, bool bottom_up) {
    if (w <= 0 || h <= 0 || w > WEBP_MAX_DIMENSION || h > WEBP_MAX_DIMENSION || !rgba) return false;
    if (!WebPPictureInit(pic)) return false;
    pic->width = w; pic->height = h; pic->use_argb = 1;
    if (!WebPPictureAlloc(pic)) return false;
    bool opaque = true;
    for (size_t i = 3; i < (size_t)w * h * 4 && opaque; i += 4) opaque = rgba[i] == 255;
    const size_t stride = (size_t)w * 4;
    /* ARGB rows copied one by one: the flip, and a picture without an alpha plane when there is none */
    for (int y = 0; y < h; y++) {
        const uint8_t* src = rgba + (size_t)(bottom_up ? h - 1 - y : y) * stride;
        uint32_t* dst = pic->argb + (size_t)y * pic->argb_stride;
        for (int x = 0; x < w; x++, src += 4)
            dst[x] = ((uint32_t)(opaque ? 255 : src[3]) << 24) | ((uint32_t)src[0] << 16) | ((uint32_t)src[1] << 8) | src[2];
    }
    return true;
}

static bool config_for(WebPConfig* c, int quality) {
    if (!WebPConfigInit(c)) return false;
    c->quality = (float)CV_MAX(1, CV_MIN(quality, 100));
    c->method = 4;                    /* the default is 4: 6 is a few percent smaller and twice as slow */
    c->thread_level = 0;              /* no threads of its own (the web build has none) */
    return WebPValidateConfig(c) != 0;
}

static bool write_all(const char* path, const uint8_t* d, size_t n) {
    FILE* f = cv_fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(d, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

bool cv_webp_write(const char* path, const uint8_t* rgba, int w, int h, bool bottom_up, int quality) {
    WebPConfig cfg;
    WebPPicture pic;
    WebPMemoryWriter mw;
    if (!config_for(&cfg, quality) || !picture_from(&pic, rgba, w, h, bottom_up)) return false;
    WebPMemoryWriterInit(&mw);
    pic.writer = WebPMemoryWrite;
    pic.custom_ptr = &mw;
    bool ok = WebPEncode(&cfg, &pic) != 0 && write_all(path, mw.mem, mw.size);
    WebPPictureFree(&pic);
    WebPMemoryWriterClear(&mw);
    return ok;
}

struct cv_webp_anim {
    char             path[1100];
    WebPAnimEncoder* enc;
    WebPConfig       cfg;
    int              w, h, frames;
    double           ms_per_frame;
};

cv_webp_anim* cv_webp_anim_open(const char* path, int w, int h, int fps, int quality) {
    if (w <= 0 || h <= 0 || w > WEBP_MAX_DIMENSION || h > WEBP_MAX_DIMENSION) return NULL;
    cv_webp_anim* a = calloc(1, sizeof *a);
    if (!a) return NULL;
    WebPAnimEncoderOptions opt;
    if (!config_for(&a->cfg, quality) || !WebPAnimEncoderOptionsInit(&opt)) { free(a); return NULL; }
    opt.anim_params.loop_count = 0;                 /* forever */
    opt.allow_mixed = 0;                            /* every frame lossy: one look through the file */
    a->enc = WebPAnimEncoderNew(w, h, &opt);
    if (!a->enc) { free(a); return NULL; }
    snprintf(a->path, sizeof a->path, "%s", path);
    a->w = w; a->h = h;
    a->ms_per_frame = 1000.0 / CV_MAX(fps, 1);
    return a;
}

bool cv_webp_anim_frame(cv_webp_anim* a, const uint8_t* rgba, int w, int h, bool bottom_up) {
    if (!a || w != a->w || h != a->h) return false;
    WebPPicture pic;
    if (!picture_from(&pic, rgba, w, h, bottom_up)) return false;
    bool ok = WebPAnimEncoderAdd(a->enc, &pic, (int)(a->frames * a->ms_per_frame + 0.5), &a->cfg) != 0;
    WebPPictureFree(&pic);
    if (ok) a->frames++;
    return ok;
}

bool cv_webp_anim_close(cv_webp_anim* a) {
    if (!a) return false;
    bool ok = false;
    WebPData out;
    WebPDataInit(&out);
    /* a NULL picture at the end time gives the last frame its duration */
    if (a->frames > 0 && WebPAnimEncoderAdd(a->enc, NULL, (int)(a->frames * a->ms_per_frame + 0.5), NULL) &&
        WebPAnimEncoderAssemble(a->enc, &out))
        ok = write_all(a->path, out.bytes, out.size);
    WebPDataClear(&out);
    WebPAnimEncoderDelete(a->enc);
    free(a);
    return ok;
}

int cv_webp_count_frames(const char* path) {
    FILE* f = cv_fopen(path, "rb");
    if (!f) return -1;
    uint8_t h[12];
    int n = -1;
    if (fread(h, 1, 12, f) == 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WEBP", 4)) {
        n = 0;
        uint8_t c[8];
        int still = 0;
        while (fread(c, 1, 8, f) == 8) {
            uint32_t sz = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
            if (!memcmp(c, "ANMF", 4)) n++;
            else if (!memcmp(c, "VP8 ", 4) || !memcmp(c, "VP8L", 4)) still = 1;
            if (fseek(f, (long)(sz + (sz & 1)), SEEK_CUR) != 0) break;
        }
        if (!n && still) n = 1;
    }
    fclose(f);
    return n;
}
