/* cambl.c -- blend of two cameras; see cambl.h. */
#include "cambl.h"
#include <math.h>

typedef struct { float w, x, y, z; } quat;

/* the rotation whose columns are right, up, back (= fdir) */
static quat q_from_axes(v3 r, v3 u, v3 b) {
    float m00 = r.x, m10 = r.y, m20 = r.z, m01 = u.x, m11 = u.y, m21 = u.z, m02 = b.x, m12 = b.y, m22 = b.z;
    float tr = m00 + m11 + m22;
    quat q;
    if (tr > 0) { float s = sqrtf(tr + 1.f) * 2; q.w = s / 4; q.x = (m21 - m12) / s; q.y = (m02 - m20) / s; q.z = (m10 - m01) / s; }
    else if (m00 > m11 && m00 > m22) { float s = sqrtf(1.f + m00 - m11 - m22) * 2; q.w = (m21 - m12) / s; q.x = s / 4; q.y = (m01 + m10) / s; q.z = (m02 + m20) / s; }
    else if (m11 > m22) { float s = sqrtf(1.f + m11 - m00 - m22) * 2; q.w = (m02 - m20) / s; q.x = (m01 + m10) / s; q.y = s / 4; q.z = (m12 + m21) / s; }
    else { float s = sqrtf(1.f + m22 - m00 - m11) * 2; q.w = (m10 - m01) / s; q.x = (m02 + m20) / s; q.y = (m12 + m21) / s; q.z = s / 4; }
    return q;
}

static void axes_from_q(quat q, v3* u, v3* b) {
    *u = v3_make(2 * (q.x * q.y - q.z * q.w), 1 - 2 * (q.x * q.x + q.z * q.z), 2 * (q.y * q.z + q.x * q.w));
    *b = v3_make(2 * (q.x * q.z + q.y * q.w), 2 * (q.y * q.z - q.x * q.w), 1 - 2 * (q.x * q.x + q.y * q.y));
}

void cv_cam_blend(const cv_camera* a, const cv_camera* b, float t, cv_camera* out) {
    *out = *b;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    if (t <= 0) { *out = *a; return; }
    if (t >= 1) return;
    v3 ra = v3_norm(v3_cross(a->fup, a->fdir)), rb = v3_norm(v3_cross(b->fup, b->fdir));
    quat qa = q_from_axes(ra, a->fup, a->fdir), qb = q_from_axes(rb, b->fup, b->fdir);
    float d = qa.w * qb.w + qa.x * qb.x + qa.y * qb.y + qa.z * qb.z;
    if (d < 0) { qb.w = -qb.w; qb.x = -qb.x; qb.y = -qb.y; qb.z = -qb.z; d = -d; }   /* the shorter way round */
    float ka, kb;
    if (d > 0.9995f) { ka = 1 - t; kb = t; }                 /* nearly the same: a straight blend, renormalised */
    else { float th = acosf(d), s = sinf(th); ka = sinf((1 - t) * th) / s; kb = sinf(t * th) / s; }
    quat q = { ka * qa.w + kb * qb.w, ka * qa.x + kb * qb.x, ka * qa.y + kb * qb.y, ka * qa.z + kb * qb.z };
    float n = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    q.w /= n; q.x /= n; q.y /= n; q.z /= n;
    axes_from_q(q, &out->fup, &out->fdir);
    out->target = v3_add(v3_scale(a->target, 1 - t), v3_scale(b->target, t));
    out->dist = a->dist + (b->dist - a->dist) * t;
    out->fovy = a->fovy + (b->fovy - a->fovy) * t;
}
