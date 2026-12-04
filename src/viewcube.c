/* viewcube.c -- the view cube's geometry, see viewcube.h */
#include "viewcube.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int cv_vc_region(int x, int y, int z) {
    if (!x && !y && !z) return -1;
    return 9 * (x + 1) + 3 * (y + 1) + (z + 1);
}

static void unpack(int r, int c[3]) { c[0] = r / 9 - 1; c[1] = (r / 3) % 3 - 1; c[2] = r % 3 - 1; }

void cv_vc_region_dir(int region, float d[3]) {
    int c[3];
    unpack(region, c);
    float l = sqrtf((float)(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]));
    for (int i = 0; i < 3; i++) d[i] = l > 0 ? c[i] / l : 0.f;
}

int cv_vc_region_kind(int region) {
    if (region < 0 || region >= CV_VC_REGIONS) return 0;
    int c[3];
    unpack(region, c);
    return abs(c[0]) + abs(c[1]) + abs(c[2]);
}

void cv_vc_face_normal(int face, float n[3]) {
    n[0] = n[1] = n[2] = 0;
    n[face / 2] = (face & 1) ? -1.f : 1.f;
}

bool cv_vc_face_visible(int face, const float eye[3]) {
    float n[3];
    cv_vc_face_normal(face, n);
    return n[0] * eye[0] + n[1] * eye[1] + n[2] * eye[2] > 1e-4f;
}

bool cv_vc_region_visible(int region, const float eye[3]) {
    float d[3];
    cv_vc_region_dir(region, d);
    return d[0] * eye[0] + d[1] * eye[1] + d[2] * eye[2] > 1e-4f;
}

void cv_vc_project(const float right[3], const float up[3], const float p[3], float* sx, float* sy) {
    *sx = right[0] * p[0] + right[1] * p[1] + right[2] * p[2];
    *sy = up[0] * p[0] + up[1] * p[1] + up[2] * p[2];
}

/* the plane of a region: its normal is the sum of its faces' (not unit); n . p <= d bounds the solid */
static float plane(int region, float n[3]) {
    int c[3];
    unpack(region, c);
    for (int i = 0; i < 3; i++) n[i] = (float)c[i];
    return 1.f + (cv_vc_region_kind(region) - 1) * CV_VC_K;
}

/* Orthographic: the line of sight (from far in front, along -eye) enters the solid
   at the latest of the planes it comes through and leaves at the earliest of the
   others; it hits when it enters before it leaves, in the entering plane's region. */
int cv_vc_hit(const float right[3], const float up[3], const float eye[3], float sx, float sy) {
    float o[3], dir[3];
    for (int k = 0; k < 3; k++) { o[k] = sx * right[k] + sy * up[k] + 10.f * eye[k]; dir[k] = -eye[k]; }
    float tin = -1e30f, tout = 1e30f;
    int hit = -1;
    for (int r = 0; r < CV_VC_REGIONS; r++) {
        if (!cv_vc_region_kind(r)) continue;
        float n[3], d = plane(r, n);
        float nd = n[0] * dir[0] + n[1] * dir[1] + n[2] * dir[2], no = n[0] * o[0] + n[1] * o[1] + n[2] * o[2];
        if (fabsf(nd) < 1e-7f) { if (no > d) return -1; continue; }
        float t = (d - no) / nd;
        if (nd < 0) { if (t > tin) { tin = t; hit = r; } }
        else if (t < tout) tout = t;
    }
    return tin < tout ? hit : -1;
}

/* the corners of a region's polygon on the solid: a face a square of +-K, an edge the
   bevel from (1, K) to (K, 1) along the edge's length, a corner the triangle (1, K, K) ... */
int cv_vc_region_poly(int region, float v[4][3]) {
    int c[3], ax[3], na = 0, zero = 0;
    unpack(region, c);
    for (int i = 0; i < 3; i++) { if (c[i]) ax[na++] = i; else zero = i; }
    const float K = CV_VC_K;
    int n = na == 3 ? 3 : 4;
    memset(v, 0, 12 * sizeof(float));
    if (na == 1) {
        int a = ax[0], t1 = (a + 1) % 3, t2 = (a + 2) % 3;
        static const float q[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
        for (int i = 0; i < 4; i++) { v[i][a] = (float)c[a]; v[i][t1] = q[i][0] * K; v[i][t2] = q[i][1] * K; }
    } else if (na == 2) {
        int a = ax[0], b = ax[1];
        for (int i = 0; i < 4; i++) {
            bool second = i == 1 || i == 2;
            v[i][a] = second ? c[a] * K : (float)c[a];
            v[i][b] = second ? (float)c[b] : c[b] * K;
            v[i][zero] = i < 2 ? -K : K;
        }
    } else {
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 3; k++) v[i][k] = c[k] * (k == i ? 1.f : K);
    }
    /* the order above may run clockwise seen from outside: reverse then */
    float nn[3], e1[3], e2[3];
    plane(region, nn);
    for (int k = 0; k < 3; k++) { e1[k] = v[1][k] - v[0][k]; e2[k] = v[2][k] - v[0][k]; }
    float cx = e1[1] * e2[2] - e1[2] * e2[1], cy = e1[2] * e2[0] - e1[0] * e2[2], cz = e1[0] * e2[1] - e1[1] * e2[0];
    if (cx * nn[0] + cy * nn[1] + cz * nn[2] < 0)
        for (int i = 0; i < n / 2; i++)
            for (int k = 0; k < 3; k++) { float t = v[i][k]; v[i][k] = v[n - 1 - i][k]; v[n - 1 - i][k] = t; }
    return n;
}

const char* cv_vc_face_label(int face, bool up_z) {
    static const char* const zup[6] = { "Right", "Left", "Back", "Front", "Top", "Bottom" };
    static const char* const yup[6] = { "Right", "Left", "Top", "Bottom", "Front", "Back" };
    return (up_z ? zup : yup)[face];
}

/* ---- labels on the faces ---- */

static void cross3(const float a[3], const float b[3], float c[3]) {
    c[0] = a[1] * b[2] - a[2] * b[1]; c[1] = a[2] * b[0] - a[0] * b[2]; c[2] = a[0] * b[1] - a[1] * b[0];
}

void cv_vc_label_axes(int face, bool up_z, float right[3], float up[3]) {
    float n[3], f[3];
    cv_vc_face_normal(face, n);
    int upaxis = up_z ? 2 : 1;
    up[0] = up[1] = up[2] = 0;
    if (face / 2 == upaxis) {          /* Top: away from a viewer at the Front (-Y with Z up, +Z with Y up); Bottom: towards him */
        int fa = up_z ? 1 : 2;
        float fs = up_z ? -1.f : 1.f, s = (face & 1) ? 1.f : -1.f;
        up[fa] = s * fs;
    } else {
        up[upaxis] = 1.f;
    }
    for (int k = 0; k < 3; k++) f[k] = -n[k];
    cross3(f, up, right);              /* looking along f with this up: the screen's right */
}

void cv_vc_label_point(int face, bool up_z, float a, float b, float p[3]) {
    float n[3], r[3], u[3];
    cv_vc_face_normal(face, n);
    cv_vc_label_axes(face, up_z, r, u);
    for (int k = 0; k < 3; k++) p[k] = n[k] + CV_VC_K * (a * r[k] + b * u[k]);
}

/* ---- the arrows ---- */

static void rot3(const float v[3], const float k[3], float a, float out[3]) {
    float c = cosf(a), s = sinf(a), kv[3], d = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
    cross3(k, v, kv);
    for (int i = 0; i < 3; i++) out[i] = v[i] * c + kv[i] * s + k[i] * d * (1.f - c);
}

void cv_vc_arrow(int kind, const float eye[3], const float up[3], float eye2[3], float up2[3]) {
    const float q = 1.57079633f;
    if (kind == CV_VC_TURN_L || kind == CV_VC_TURN_R) {
        rot3(eye, up, kind == CV_VC_TURN_L ? q : -q, eye2);
        for (int k = 0; k < 3; k++) up2[k] = up[k];
    } else {
        for (int k = 0; k < 3; k++) eye2[k] = eye[k];
        rot3(up, eye, kind == CV_VC_ROLL_CW ? q : -q, up2);
    }
}

/* ---- the balls ---- */

void cv_vc_balls(const float right[3], const float up[3], const float eye[3], cv_vc_ball out[6]) {
    for (int a = 0; a < 3; a++) {
        out[2 * a] = (cv_vc_ball){ right[a], up[a], eye[a], a, false };
        out[2 * a + 1] = (cv_vc_ball){ -right[a], -up[a], -eye[a], a, true };
    }
    for (int i = 1; i < 6; i++)
        for (int j = i; j > 0 && out[j].z < out[j - 1].z; j--) { cv_vc_ball t = out[j]; out[j] = out[j - 1]; out[j - 1] = t; }
}

int cv_vc_ball_hit(const cv_vc_ball b[6], float x, float y, float r) {
    for (int i = 5; i >= 0; i--) {              /* the nearest first */
        float dx = b[i].x - x, dy = b[i].y - y;
        if (dx * dx + dy * dy <= r * r) return i;
    }
    return -1;
}

void cv_vc_ball_dir(const cv_vc_ball* b, float d[3]) {
    d[0] = d[1] = d[2] = 0;
    d[b->axis] = b->neg ? -1.f : 1.f;
}

/* ---- the home view ---- */

void cv_vc_home_format(const cv_vc_home* h, char* out, int n) {
    if (n <= 0) return;
    if (!h->set) { out[0] = 0; return; }
    snprintf(out, (size_t)n, "1 %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %d %d %d",
             h->target[0], h->target[1], h->target[2], h->dist, h->yaw, h->pitch,
             h->fdir[0], h->fdir[1], h->fdir[2], h->fup[0], h->fup[1], h->fup[2], h->ortho, h->free, h->up_z);
}

bool cv_vc_home_parse(const char* text, cv_vc_home* h) {
    memset(h, 0, sizeof *h);
    int ver = 0, o = 0, f = 0, z = 0;
    float v[12];
    if (!text || sscanf(text, "%d %f %f %f %f %f %f %f %f %f %f %f %f %d %d %d", &ver, v, v + 1, v + 2, v + 3, v + 4, v + 5,
                        v + 6, v + 7, v + 8, v + 9, v + 10, v + 11, &o, &f, &z) != 16 || ver != 1) return false;
    for (int i = 0; i < 12; i++) if (!isfinite(v[i])) return false;
    if (!(v[3] > 0)) return false;                              /* the distance */
    h->set = true; h->ortho = o != 0; h->free = f != 0; h->up_z = z != 0;
    for (int k = 0; k < 3; k++) { h->target[k] = v[k]; h->fdir[k] = v[6 + k]; h->fup[k] = v[9 + k]; }
    h->dist = v[3]; h->yaw = v[4]; h->pitch = v[5];
    return true;
}
