/* interp.c -- smooth steps (interp.h) */
#include "interp.h"
#include <math.h>

void cv_interp_split(double p, int count, int* pos, float* t) {
    if (count < 1) { *pos = 0; *t = 0; return; }
    if (!(p > 0)) p = 0;                           /* also NaN */
    if (p >= count - 1) { *pos = count - 1; *t = 0; return; }
    double f = floor(p);
    *pos = (int)f;
    *t = (float)(p - f);
}

int cv_interp_nearest(double p, int count) {
    int pos; float t;
    cv_interp_split(p, count, &pos, &t);
    return t >= 0.5f && pos + 1 < count ? pos + 1 : pos;
}

double cv_interp_quant(double p, int n) {
    if (n < 1) n = 1;
    return floor(p * n + 0.5) / n;
}

double cv_interp_tick(int pos, int j, int n) { return pos + (double)j / (n < 1 ? 1 : n); }

double cv_interp_advance(double p, double dt, double sec_per, int count) {
    if (count < 1) return 0;
    if (sec_per < 0.01) sec_per = 0.01;
    p += dt / sec_per;
    if (p >= count) p = fmod(p, (double)count);
    return p < 0 ? 0 : p;
}

double cv_interp_play(double p, double dt, double sec_per, int count, int mode, int* dir, int* done) {
    *done = 0;
    if (mode == CV_PLAY_LOOP || count < 2) { *dir = 1; return cv_interp_advance(p, dt, sec_per, count); }
    if (sec_per < 0.01) sec_per = 0.01;
    double end = count - 1, d = dt / sec_per;
    if (mode == CV_PLAY_ONCE) {
        p += d;
        if (p >= end) { p = end; *done = 1; }
        return p < 0 ? 0 : p;
    }
    /* swing: unfold the bounce onto one line of length 2 end, move, fold back */
    double u = *dir >= 0 ? p : 2 * end - p;
    u = fmod(u + d, 2 * end);
    if (u <= end) { *dir = 1; return u < 0 ? 0 : u; }
    *dir = -1;
    return 2 * end - u;
}

int cv_play_next(int pos, int count, int mode, int* dir, int* done) {
    *done = 0;
    if (count < 2) return 0;
    if (mode == CV_PLAY_LOOP) { *dir = 1; return (pos + 1) % count; }
    if (mode == CV_PLAY_ONCE) { *done = pos + 1 >= count - 1; return pos + 1 < count ? pos + 1 : count - 1; }
    if (pos >= count - 1) *dir = -1;                /* at an end the way turns */
    else if (pos <= 0) *dir = 1;
    return pos + (*dir >= 0 ? 1 : -1);
}

void cv_interp_blend(const float* a, const float* b, float t, float* out, size_t n) {
    const float s = 1.f - t;
    for (size_t i = 0; i < n; i++) out[i] = (a[i] != a[i] || b[i] != b[i]) ? a[i] + b[i] : s * a[i] + t * b[i];
}

int cv_interp_range(const float* a, const float* b, const uint32_t* ids, size_t n, float* lo, float* hi) {
    float l = INFINITY, h = -INFINITY;
    for (size_t k = 0; k < n; k++) {
        size_t i = ids ? ids[k] : k;
        float x = a[i], y = b[i];
        if (x == x && !isinf(x)) { if (x < l) l = x; if (x > h) h = x; }
        if (y == y && !isinf(y)) { if (y < l) l = y; if (y > h) h = y; }
    }
    if (l > h) return 0;
    *lo = l; *hi = h;
    return 1;
}
