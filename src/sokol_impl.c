/* sokol_impl.c -- the single translation unit holding the sokol + Nuklear
   implementations (compiled as Objective-C on macOS). */
#define SOKOL_IMPL
#if defined(_WIN32)
/* Windows without a GPU driver offers OpenGL 1.1: sokol_app then stops on an assert
   (no WGL_ARB_pixel_format), not on a log item app.c could see. That one goes to the
   software fallback; every other assert stays an assert. */
#include <assert.h>
#include <string.h>
#include "gpu.h"
static void cv_sokol_assert(const char* what) {
    if (strstr(what, "wgl.arb_pixel_format")) cv_gpu_fallback();   /* returns only when there is none */
}
#define SOKOL_ASSERT(c) do { if (!(c)) { cv_sokol_assert(#c); assert(!#c); } } while (0)
#endif
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "sokol_log.h"
#include "sokol_glue.h"
#define NK_IMPLEMENTATION
#include "nk.h"
#include "webpenc.h"
#include "sokol_nuklear.h"

/* Nuklear's overlay command buffer: what is drawn into it lies over every window
   and popup, and takes no input (ui.c draws the tooltips there). Begin after the
   last window of the frame has ended, since the buffer must be the frame's last. */
struct nk_command_buffer* cv_nk_overlay_begin(struct nk_context* ctx) {
    nk_command_buffer_init(&ctx->overlay, &ctx->memory, NK_CLIPPING_ON);
    nk_start_buffer(ctx, &ctx->overlay);
    nk_push_scissor(&ctx->overlay, nk_null_rect);
    return &ctx->overlay;
}
void cv_nk_overlay_end(struct nk_context* ctx) { nk_finish_buffer(ctx, &ctx->overlay); }

/* GL_PROGRAM_POINT_SIZE: lets the vertex shader size points. sokol_gfx does not
   touch it, so enabling it once after sg_setup() is enough. */
void cv_gl_enable_point_size(void) {
#ifndef __EMSCRIPTEN__
    glEnable(0x8642);                          /* always on in GLES / WebGL */
#endif
}

/* PNG deflate by miniz instead of stb's own compressor: smaller files (level 9
   with a real match finder), still one translation unit. Deflate only. */
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_INFLATE_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz.c"

/* stb_image_write's hook: zlib-wrapped deflate of data into a malloc'd buffer */
static unsigned char* cv_png_deflate(unsigned char* data, int len, int* out_len, int quality) {
    (void)quality;
    mz_ulong n = mz_compressBound((mz_ulong)len);
    unsigned char* out = malloc(n);
    if (!out) return NULL;
    if (mz_compress2(out, &n, data, (mz_ulong)len, MZ_BEST_COMPRESSION) != MZ_OK) { free(out); return NULL; }
    *out_len = (int)n;
    return out;
}
#define STBIW_ZLIB_COMPRESS cv_png_deflate
#define STBIW_WINDOWS_UTF8                  /* file names are UTF-8, as everywhere in ccxview */
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#if defined(_WIN32)
/* sokol's WGL loader does not fetch glReadPixels; GL 1.1 is exported by opengl32.
   Looked up, not imported: an import would load System32's opengl32.dll before a
   Mesa one could take its place (cv_gpu_software_mode). */
static void cv_glReadPixels(int x, int y, int w, int h, unsigned format, unsigned type, void* px) {
    static void (__stdcall *fn)(int, int, int, int, unsigned, unsigned, void*);
    if (!fn) fn = (void (__stdcall*)(int, int, int, int, unsigned, unsigned, void*))(void*)
                  GetProcAddress(GetModuleHandleA("opengl32.dll"), "glReadPixels");
    if (fn) fn(x, y, w, h, format, type, px);
}
#define glReadPixels cv_glReadPixels
#endif

static bool is_webp_path(const char* path) {
    size_t n = strlen(path);
    return n > 5 && (path[n - 5] == '.') && (path[n - 4] | 32) == 'w' && (path[n - 3] | 32) == 'e'
        && (path[n - 2] | 32) == 'b' && (path[n - 1] | 32) == 'p';
}

/* Save the default framebuffer as PNG, or WebP when the name ends in .webp (--shot). Returns false on failure. */
bool cv_save_png(const char* path, int w, int h) {
    unsigned char* px = malloc((size_t)w * h * 4);
    if (!px) return false;
    glPixelStorei(0x0D05 /* GL_PACK_ALIGNMENT */, 1);
    glReadPixels(0, 0, w, h, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, px);
    bool ok;
    if (is_webp_path(path)) ok = cv_webp_write(path, px, w, h, true, CV_WEBP_Q_STILL);
    else { stbi_flip_vertically_on_write(1); ok = stbi_write_png(path, w, h, 4, px, w * 4) != 0; }
    free(px);
    return ok;
}

/* A window-space rectangle (top-left origin) as RGBA rows, bottom row first
   (GL order), alpha forced opaque. Caller frees. */
unsigned char* cv_read_pixels_region(int x, int y, int w, int h, int fb_h) {
    if (w <= 0 || h <= 0) return NULL;
    unsigned char* px = malloc((size_t)w * h * 4);
    if (!px) return NULL;
    glPixelStorei(0x0D05 /* GL_PACK_ALIGNMENT */, 1);
    glReadPixels(x, fb_h - (y + h), w, h, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, px);
    for (size_t i = 0; i < (size_t)w * h; i++) px[4 * i + 3] = 255;
    return px;
}

/* the same rectangle as an RGB PNG, no alpha channel (PDF writers take those as they are) */
bool cv_save_png_rgb_region(const char* path, int x, int y, int w, int h, int fb_h) {
    unsigned char* px = cv_read_pixels_region(x, y, w, h, fb_h);
    if (!px) return false;
    for (size_t i = 0; i < (size_t)w * h; i++) memmove(px + 3 * i, px + 4 * i, 3);
    stbi_flip_vertically_on_write(1);
    int ok = stbi_write_png(path, w, h, 3, px, w * 3);
    free(px);
    return ok != 0;
}

/* Read a window-space rectangle (top-left origin, framebuffer pixels) for a PNG; caller frees.
   Alpha is forced opaque so the image looks the same in every viewer. */
/* bg: the colour the frame was cleared to with alpha 0, for a transparent picture; the
   panels' text (legend, gizmo) is drawn without alpha, so a pixel that left the clear
   colour counts as opaque. NULL: an opaque picture */
unsigned char* cv_read_png_region(int x, int y, int w, int h, int fb_h, const float* bg) {
    if (w <= 0 || h <= 0) return NULL;
    unsigned char* px = malloc((size_t)w * h * 4);
    if (!px) return NULL;
    glPixelStorei(0x0D05 /* GL_PACK_ALIGNMENT */, 1);
    glReadPixels(x, fb_h - (y + h), w, h, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, px);
    if (!bg) for (size_t i = 0; i < (size_t)w * h; i++) px[4 * i + 3] = 255;
    else {
        int b0 = (int)(bg[0] * 255.f + 0.5f), b1 = (int)(bg[1] * 255.f + 0.5f), b2 = (int)(bg[2] * 255.f + 0.5f);
        for (size_t i = 0; i < (size_t)w * h; i++) {
            unsigned char* q = px + 4 * i;
            if (q[3] == 0 && (abs(q[0] - b0) > 2 || abs(q[1] - b1) > 2 || abs(q[2] - b2) > 2)) q[3] = 255;
        }
    }
    return px;
}

/* what cv_read_png_region read, written as a PNG, or as a WebP for a .webp name (rows bottom first) */
bool cv_write_png_rgba(const char* path, const unsigned char* px, int w, int h) {
    if (is_webp_path(path)) return cv_webp_write(path, px, w, h, true, CV_WEBP_Q_STILL);
    stbi_flip_vertically_on_write(1);
    return stbi_write_png(path, w, h, 4, px, w * 4) != 0;
}

bool cv_save_png_region(const char* path, int x, int y, int w, int h, int fb_h, const float* bg) {
    unsigned char* px = cv_read_png_region(x, y, w, h, fb_h, bg);
    if (!px) return false;
    bool ok = cv_write_png_rgba(path, px, w, h);
    free(px);
    return ok;
}

/* ccxview bakes its own font, so sokol_nuklear's atlas is never initialised;
   snk_shutdown() clears it and asserts on an uninitialised one. */
void cv_snk_before_shutdown(void) { nk_font_atlas_init_default(&_snuklear.atlas); }
