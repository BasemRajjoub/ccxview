/* t_webp.h -- the WebP writer: a still decoded again (size, colours, the flip of a GL readback,
   alpha only when used) and an animation's frame count. Included by test_main.c. */
#include "../src/webpenc.h"
#include "webp/decode.h"

/* a picture of flat colour fields (lossy WebP keeps those within a few levels): left red,
   middle green, right blue, a white block in the top-left corner */
static void webp_make(uint8_t* px, int W, int H, int shift, bool alpha_hole) {
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint8_t* p = px + ((size_t)y * W + x) * 4;
            int xs = (x + shift) % W;
            p[0] = xs < W / 3 ? 200 : 30; p[1] = xs >= W / 3 && xs < 2 * W / 3 ? 200 : 30; p[2] = xs >= 2 * W / 3 ? 200 : 30; p[3] = 255;
            if (x < 16 && y < 16) p[0] = p[1] = p[2] = 255;
            if (alpha_hole && x >= W - 16 && y >= H - 16) p[3] = 0;
        }
}

static uint8_t* webp_slurp(const char* path, size_t* n) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long sz = ftell(f); rewind(f);
    uint8_t* b = malloc((size_t)sz + 1);
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); b = NULL; }
    fclose(f);
    *n = (size_t)sz;
    return b;
}

static void test_webp(void) {
    const int W = 96, H = 64;
    const char* path = "build/t_webp.webp";
    uint8_t* px = malloc((size_t)W * H * 4);
    remove(path);

    /* a still, top-down: decodes to the same size and colours; opaque, so no alpha plane */
    webp_make(px, W, H, 0, false);
    CHECK(cv_webp_write(path, px, W, H, false, 90));
    size_t n = 0;
    uint8_t* b = webp_slurp(path, &n);
    CHECK(b != NULL);
    if (b) {
        int w = 0, h = 0;
        CHECK(WebPGetInfo(b, n, &w, &h));
        CHECK_EQ(w, W); CHECK_EQ(h, H);
        WebPBitstreamFeatures ft;
        CHECK_EQ(WebPGetFeatures(b, n, &ft), VP8_STATUS_OK);
        CHECK(!ft.has_alpha && !ft.has_animation);
        uint8_t* d = WebPDecodeRGBA(b, n, &w, &h);
        CHECK(d != NULL);
        if (d) {
            const uint8_t* red = d + ((size_t)40 * W + 8) * 4, *grn = d + ((size_t)40 * W + 48) * 4, *blu = d + ((size_t)40 * W + 88) * 4;
            CHECK(red[0] > 180 && red[1] < 60 && red[2] < 60);
            CHECK(grn[1] > 180 && grn[0] < 60 && grn[2] < 60);
            CHECK(blu[2] > 180 && blu[0] < 60 && blu[1] < 60);
            const uint8_t* white = d + ((size_t)4 * W + 4) * 4;
            CHECK(white[0] > 235 && white[1] > 235 && white[2] > 235);
            WebPFree(d);
        }
        CHECK_EQ(cv_webp_count_frames(path), 1);
        free(b);
    }

    /* a GL readback has its bottom row first: the white corner is then at the bottom of the rows */
    CHECK(cv_webp_write(path, px, W, H, true, 90));
    b = webp_slurp(path, &n);
    if (b) {
        int w, h;
        uint8_t* d = WebPDecodeRGBA(b, n, &w, &h);
        CHECK(d != NULL);
        if (d) {
            const uint8_t* top = d + ((size_t)4 * W + 4) * 4, *bot = d + ((size_t)(H - 5) * W + 4) * 4;
            CHECK(top[1] < 100);                                       /* red there, no longer white */
            CHECK(bot[0] > 235 && bot[1] > 235 && bot[2] > 235);       /* the white block is at the bottom */
            WebPFree(d);
        }
        free(b);
    }

    /* alpha is kept when a pixel uses it */
    webp_make(px, W, H, 0, true);
    CHECK(cv_webp_write(path, px, W, H, false, 90));
    b = webp_slurp(path, &n);
    if (b) {
        int w, h;
        WebPBitstreamFeatures ft;
        CHECK_EQ(WebPGetFeatures(b, n, &ft), VP8_STATUS_OK);
        CHECK(ft.has_alpha);
        uint8_t* d = WebPDecodeRGBA(b, n, &w, &h);
        CHECK(d != NULL);
        if (d) { CHECK_EQ(d[((size_t)(H - 4) * W + (W - 4)) * 4 + 3], 0); CHECK_EQ(d[((size_t)4 * W + 4) * 4 + 3], 255); WebPFree(d); }
        free(b);
    }

    CHECK(!cv_webp_write(path, px, 0, H, false, 80));                  /* an empty picture */
    CHECK(!cv_webp_write("build/no/such/dir/x.webp", px, W, H, false, 80));

    /* an animation: its frames counted, a wrong size refused, nothing written without frames */
    const int N = 6;
    cv_webp_anim* a = cv_webp_anim_open(path, W, H, 12, 75);
    CHECK(a != NULL);
    if (a) {
        for (int k = 0; k < N; k++) {
            webp_make(px, W, H, k * 9, false);
            CHECK(cv_webp_anim_frame(a, px, W, H, false));
        }
        CHECK(!cv_webp_anim_frame(a, px, W + 1, H, false));
        CHECK(cv_webp_anim_close(a));
        CHECK_EQ(cv_webp_count_frames(path), N);
        b = webp_slurp(path, &n);
        if (b) {
            WebPBitstreamFeatures ft;
            CHECK_EQ(WebPGetFeatures(b, n, &ft), VP8_STATUS_OK);
            CHECK(ft.has_animation);
            CHECK_EQ(ft.width, W); CHECK_EQ(ft.height, H);
            CHECK(n > 100 && n < (size_t)W * H * 4);                   /* a file, and far smaller than the raw frames */
            free(b);
        }
    }
    remove(path);
    a = cv_webp_anim_open(path, W, H, 12, 75);
    if (a) { CHECK(!cv_webp_anim_close(a)); CHECK_EQ(cv_file_size(path), 0); }
    CHECK(cv_webp_anim_open(path, 0, H, 12, 75) == NULL);
    CHECK_EQ(cv_webp_count_frames("build/t_no_such.webp"), -1);
    free(px);
}
