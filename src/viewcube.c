/* viewcube.c -- the view cube's geometry, see viewcube.h */
#include "viewcube.h"
#include <math.h>
#include <stdlib.h>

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

/* a face's tangent axes: the two others, in order, so u x v points out for +faces */
void cv_vc_face_point(int face, float u, float v, float p[3]) {
    int a = face / 2, t1 = (a + 1) % 3, t2 = (a + 2) % 3;
    p[a] = (face & 1) ? -1.f : 1.f;
    p[t1] = u;
    p[t2] = v;
}

void cv_vc_cell_range(int i, float* lo, float* hi) {
    static const float b[4] = { -1.f, -CV_VC_K, CV_VC_K, 1.f };
    *lo = b[i]; *hi = b[i + 1];
}

int cv_vc_cell_region(int face, int i, int j) {
    int a = face / 2, c[3] = { 0, 0, 0 };
    c[a] = (face & 1) ? -1 : 1;
    c[(a + 1) % 3] = i - 1;
    c[(a + 2) % 3] = j - 1;
    return cv_vc_region(c[0], c[1], c[2]);
}

void cv_vc_project(const float right[3], const float up[3], const float p[3], float* sx, float* sy) {
    *sx = right[0] * p[0] + right[1] * p[1] + right[2] * p[2];
    *sy = up[0] * p[0] + up[1] * p[1] + up[2] * p[2];
}

/* orthographic: the point's line of sight meets a visible face's plane once; it hits
   the cube when it lands inside that face. A convex cube: only one visible face does. */
int cv_vc_hit(const float right[3], const float up[3], const float eye[3], float sx, float sy) {
    for (int face = 0; face < 6; face++) {
        if (!cv_vc_face_visible(face, eye)) continue;
        float n[3];
        cv_vc_face_normal(face, n);
        float rn = right[0] * n[0] + right[1] * n[1] + right[2] * n[2];
        float un = up[0] * n[0] + up[1] * n[1] + up[2] * n[2];
        float en = eye[0] * n[0] + eye[1] * n[1] + eye[2] * n[2];
        float t = (1.f - sx * rn - sy * un) / en;          /* P = sx right + sy up + t eye, P . n = 1 */
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = sx * right[k] + sy * up[k] + t * eye[k];
        int a = face / 2, t1 = (a + 1) % 3, t2 = (a + 2) % 3;
        float u = p[t1], v = p[t2];
        if (fabsf(u) > 1.f || fabsf(v) > 1.f) continue;
        return cv_vc_cell_region(face, u < -CV_VC_K ? 0 : u > CV_VC_K ? 2 : 1, v < -CV_VC_K ? 0 : v > CV_VC_K ? 2 : 1);
    }
    return -1;
}

const char* cv_vc_face_label(int face, bool up_z) {
    static const char* const zup[6] = { "Right", "Left", "Back", "Front", "Top", "Bottom" };
    static const char* const yup[6] = { "Right", "Left", "Top", "Bottom", "Front", "Back" };
    return (up_z ? zup : yup)[face];
}
