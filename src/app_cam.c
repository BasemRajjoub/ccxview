/* app_cam.c -- camera, fitting, symmetry copies and ray picking. */
#include "app_int.h"
#include <math.h>

/* ---- camera ----------------------------------------------------------------------- */

/* Yaw and pitch live in a frame whose up is +Y. A Z-up model turns that frame
   so its up is world +Z and its front view (yaw 0) looks along +Y. */
static v3 to_world(v3 f) { return G.up_z ? v3_make(f.x, -f.z, f.y) : f; }
static v3 to_frame(v3 w) { return G.up_z ? v3_make(w.x, w.z, -w.y) : w; }
v3 cam_up_axis(void) { return G.up_z ? v3_make(0, 0, 1) : v3_make(0, 1, 0); }

void cam_basis(const cv_camera* c, v3* eye, v3* fwd, v3* right, v3* up) {
    if (G.orbit_free && v3_dot(c->fdir, c->fdir) > 0.5f && v3_dot(c->fup, c->fup) > 0.5f) {
        *eye = v3_add(c->target, v3_scale(c->fdir, c->dist));
        *fwd = v3_scale(c->fdir, -1.f);
        *right = v3_norm(v3_cross(*fwd, c->fup));
        *up = v3_cross(*right, *fwd);
        return;
    }
    float cp = cosf(c->pitch), sp = sinf(c->pitch), cy = cosf(c->yaw), sy = sinf(c->yaw);
    v3 dir = to_world(v3_make(cp * sy, sp, cp * cy));  /* target -> eye */
    *eye = v3_add(c->target, v3_scale(dir, c->dist));
    *fwd = v3_scale(dir, -1.f);
    *right = v3_norm(to_world(v3_make(cy, 0.f, -sy)));   /* from the yaw alone: over the pole the view goes on, not flips */
    *up = v3_cross(*right, *fwd);
}

/* the free orientation from the turntable angles */
static void free_from_turntable(void) {
    bool f = G.orbit_free;
    G.orbit_free = false;
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    G.orbit_free = f;
    G.cam.fdir = v3_scale(fwd, -1.f);
    G.cam.fup = up;
}

/* v turned by angle a about unit axis k (Rodrigues) */
static v3 rot(v3 v, v3 k, float a) {
    float c = cosf(a), s = sinf(a);
    return v3_add(v3_add(v3_scale(v, c), v3_scale(v3_cross(k, v), s)), v3_scale(k, v3_dot(k, v) * (1.f - c)));
}

/* A drag: turntable turns about the world up axis and tilts, stopping short
   of the poles; free orbit turns about the screen's vertical and horizontal
   axes, so the model can go any way round (the up axis is not kept). */
void cam_orbit(float yaw, float pitch) {
    if (!G.orbit_free) {
        G.cam.yaw += yaw;
        G.cam.pitch += pitch;                        /* endless: up and down turns on over the poles */
        const float pi = 3.14159265f;
        if (G.cam.pitch > pi) G.cam.pitch -= 2 * pi;
        if (G.cam.pitch < -pi) G.cam.pitch += 2 * pi;
        return;
    }
    if (!(v3_dot(G.cam.fdir, G.cam.fdir) > 0.5f)) free_from_turntable();
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    v3 d = rot(rot(G.cam.fdir, up, yaw), right, -pitch);
    v3 u = rot(rot(up, up, yaw), right, -pitch);
    d = v3_norm(d);
    u = v3_norm(v3_sub(u, v3_scale(d, v3_dot(u, d))));     /* keep them square */
    G.cam.fdir = d; G.cam.fup = u;
}

/* the turntable angles nearest a free orientation (its roll is lost) */
static void turntable_from_free(void) {
    v3 f = to_frame(G.cam.fdir);
    float y = CV_MAX(-1.f, CV_MIN(1.f, f.y));
    const float lim = 89.9f * 3.14159265f / 180.f;
    G.cam.pitch = CV_MAX(-lim, CV_MIN(lim, asinf(y)));
    if (fabsf(y) < 0.999f) G.cam.yaw = atan2f(f.x, f.z);
}

void app_set_orbit_free(bool on) {
    if (on == G.orbit_free) return;
    if (on) free_from_turntable(); else if (v3_dot(G.cam.fdir, G.cam.fdir) > 0.5f) turntable_from_free();
    G.orbit_free = on;
}

/* the k-th smallest of a[0..n-1] (reorders a): quickselect, as good as sorting for one rank */
static float nth_float(float* a, size_t n, size_t kk) {
    long l = 0, r = (long)n - 1, k = (long)kk;
    while (l < r) {
        float p = a[l + (r - l) / 2];
        long i = l, j = r;
        while (i <= j) {
            while (a[i] < p) i++;
            while (a[j] > p) j--;
            if (i <= j) { float t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
        }
        if (k <= j) r = j; else if (k >= i) l = i; else break;
    }
    return a[k];
}

/* Box of the model as drawn (deformed at the current scale), ignoring the most
   extreme 1% per axis: a few runaway nodes -- a diverged increment, a free mass --
   must not shrink the model to a speck. From a sample of at most 20k nodes. */
static bool drawn_box(v3* lo, v3* hi) {
    float sc = G.deform ? G.deform_scale * G.anim_factor : 0.f;
    const uint32_t* ids = G.skin.n_pt ? G.skin.pt : NULL;       /* nodes of visible elements */
    size_t n = ids ? G.skin.n_pt : G.frd.n_nodes;
    if (n == 0) return false;
    size_t stride = n / 20000 + 1, m = 0;
    float* c[3];
    for (int k = 0; k < 3; k++) c[k] = malloc((n / stride + 1) * sizeof(float));
    if (!c[0] || !c[1] || !c[2]) { for (int k = 0; k < 3; k++) free(c[k]); return false; }
    for (size_t j = 0; j < n; j += stride) {
        uint32_t i = ids ? ids[j] : (uint32_t)j;
        float q[3];
        bool ok = true;
        for (int k = 0; k < 3; k++) {
            q[k] = G.frd.xyz[3 * i + k] + (G.disp && sc != 0.f ? G.disp[3 * i + k] * sc : 0.f);
            if (!(q[k] == q[k]) || isinf(q[k])) ok = false;
        }
        if (!ok) continue;
        for (int k = 0; k < 3; k++) c[k][m] = q[k];
        m++;
    }
    bool found = m > 0;
    if (found) {
        size_t cut = m >= 200 ? m / 100 : 0;                     /* 1% each side */
        float L[3], H[3];
        for (int k = 0; k < 3; k++) {
            L[k] = nth_float(c[k], m, cut);
            H[k] = nth_float(c[k], m, m - 1 - cut);
        }
        *lo = v3_make(L[0], L[1], L[2]);
        *hi = v3_make(H[0], H[1], H[2]);
    }
    for (int k = 0; k < 3; k++) free(c[k]);
    return found;
}

/* ---- symmetry: mirror copies of the model ---------------------------------------
   A model of one half (quarter, eighth) of a symmetric part is drawn again
   reflected across the chosen planes -- every combination, so X+Y gives four
   copies. The copies are the same buffers drawn with a reflected model matrix:
   nothing is rebuilt, deformation and colours follow for free. */

float app_sym_plane(int k) {
    const float lo[3] = { G.bmin.x, G.bmin.y, G.bmin.z }, hi[3] = { G.bmax.x, G.bmax.y, G.bmax.z };
    return G.sym_at[k] == CV_SYM_MIN ? lo[k] : G.sym_at[k] == CV_SYM_MAX ? hi[k] : 0.f;
}

/* the plane a symmetric model is usually cut on: 0 when the part touches it,
   else the side nearer to 0 */
int sym_auto(int k) {
    const float lo[3] = { G.bmin.x, G.bmin.y, G.bmin.z }, hi[3] = { G.bmax.x, G.bmax.y, G.bmax.z };
    float tol = 1e-3f * CV_MAX(G.diag, 1e-12f);
    if (fabsf(lo[k]) <= tol || fabsf(hi[k]) <= tol) return CV_SYM_ZERO;
    return fabsf(lo[k]) <= fabsf(hi[k]) ? CV_SYM_MIN : CV_SYM_MAX;
}

/* box of the model and all its mirror copies */
static void mirror_extend(float* l, float* h) {
    for (int k = 0; k < 3; k++) {
        if (!G.sym[k]) continue;
        float c = app_sym_plane(k), a = 2 * c - h[k], b = 2 * c - l[k];
        l[k] = fminf(l[k], a); h[k] = fmaxf(h[k], b);
    }
}

/* ---- replicate: rows of copies of a periodic model --------------------------------
   The model (with its mirror copies: a symmetric cell made whole first) is
   drawn again n times along an axis, one pitch apart; axes combine into a
   grid. Like the mirror copies, the same buffers with a shifted model matrix.

   Following the deformation: a periodic solution has u(x + L_k) = u(x) + H L_k,
   so a deformed copy sits one deformed cell edge L_k + H L_k away, not L_k
   (under shear the rows slide). H L_k is the mean displacement of the cell's
   max-k face minus that of its min-k face: exact for a periodic mesh, close
   otherwise. Only nodes of elements count, so the reference nodes of a
   periodic-boundary setup, wherever they sit, change neither the cell box nor
   the jumps. */

enum { REP_MAX_DRAWN = 4096 };     /* instances drawn at most, all axes together */

static struct {
    bool  dirty;                   /* the displacements moved since the jumps were last measured */
    bool  ok;                      /* the cell box is known */
    float lo[3], hi[3];            /* box of the element nodes */
    float tol;                     /* a node this close to a face is on it */
    bool  has[2];                  /* 0: DISP, 1: the imaginary part (harmonic) */
    float a[2][3][2][3];           /* [part][axis][min face, max face]: mean displacement */
} RJ;

static void rep_compute(void) {
    uint32_t N = G.frd.n_nodes;
    RJ.ok = false; RJ.has[0] = RJ.has[1] = false;
    if (!N || !G.frd.n_elems || !G.frd.eoff) return;
    uint8_t* used = calloc(N, 1);
    if (!used) return;
    for (uint32_t i = 0; i < G.frd.eoff[G.frd.n_elems]; i++)
        if (G.frd.conn[i] < N) used[G.frd.conn[i]] = 1;
    for (int k = 0; k < 3; k++) { RJ.lo[k] = INFINITY; RJ.hi[k] = -INFINITY; }
    for (uint32_t i = 0; i < N; i++) {
        if (!used[i]) continue;
        const float* p = G.frd.xyz + 3 * i;
        for (int k = 0; k < 3; k++) { RJ.lo[k] = fminf(RJ.lo[k], p[k]); RJ.hi[k] = fmaxf(RJ.hi[k], p[k]); }
    }
    if (!(RJ.lo[0] <= RJ.hi[0])) { free(used); return; }
    float ext = fmaxf(RJ.hi[0] - RJ.lo[0], fmaxf(RJ.hi[1] - RJ.lo[1], RJ.hi[2] - RJ.lo[2]));
    RJ.tol = fmaxf(ext * 1e-4f, 1e-30f);
    RJ.ok = true;
    const float* parts[2] = { G.disp, G.disp2 };
    for (int q = 0; q < 2; q++) {
        const float* u = parts[q];
        if (!u) continue;
        double s[3][2][3] = { 0 }; uint32_t n[3][2] = { 0 };
        for (uint32_t i = 0; i < N; i++) {
            if (!used[i]) continue;
            const float* p = G.frd.xyz + 3 * i;
            for (int k = 0; k < 3; k++)
                for (int side = 0; side < 2; side++) {
                    if (fabsf(p[k] - (side ? RJ.hi[k] : RJ.lo[k])) > RJ.tol) continue;
                    for (int c = 0; c < 3; c++) s[k][side][c] += u[3 * i + c];
                    n[k][side]++;
                }
        }
        for (int k = 0; k < 3; k++)
            for (int side = 0; side < 2; side++)
                for (int c = 0; c < 3; c++)
                    RJ.a[q][k][side][c] = n[k][side] ? (float)(s[k][side][c] / n[k][side]) : 0.f;
        RJ.has[q] = true;
    }
    free(used);
}

/* Measured on demand: the scans over all nodes are only needed once copies are drawn,
   not on every increment of a playback */
void app_rep_refresh(void) { RJ.dirty = true; RJ.ok = false; RJ.has[0] = RJ.has[1] = false; }

static void rep_ensure(void) {
    if (!RJ.dirty) return;
    RJ.dirty = false;
    rep_compute();
}

/* the cell: box of the element nodes (the model box before the first refresh) */
static void cell_box(float* l, float* h) {
    rep_ensure();
    if (RJ.ok) { for (int k = 0; k < 3; k++) { l[k] = RJ.lo[k]; h[k] = RJ.hi[k]; } return; }
    l[0] = G.bmin.x; l[1] = G.bmin.y; l[2] = G.bmin.z;
    h[0] = G.bmax.x; h[1] = G.bmax.y; h[2] = G.bmax.z;
}

/* the pitch: the length of the (mirrored) undeformed cell plus the gap */
float app_rep_pitch(int k) {
    float l[3], h[3];
    cell_box(l, h);
    mirror_extend(l, h);
    return (h[k] - l[k]) + G.rep_gap[k];
}

/* Face jump along axis k of the cell made whole by the mirror copies. A copy
   mirrored across the plane normal to m carries the reflected displacement:
   a face along another axis is half original, half reflected, so its mean
   loses the m component; the far face along m is the reflected image of the
   near one. */
static void rep_jump(int q, int k, float J[3]) {
    float a[3][2][3], l[3], h[3];
    memcpy(a, RJ.a[q], sizeof a);
    cell_box(l, h);
    for (int m = 0; m < 3; m++) {
        if (!G.sym[m]) continue;
        float c = app_sym_plane(m), nl = fminf(l[m], 2 * c - h[m]), nh = fmaxf(h[m], 2 * c - l[m]);
        for (int j = 0; j < 3; j++)
            if (j != m) a[j][0][m] = a[j][1][m] = 0.f;
        float lo[3], hi[3];
        memcpy(lo, a[m][0], sizeof lo); memcpy(hi, a[m][1], sizeof hi);
        if (nh > h[m] + RJ.tol) { memcpy(a[m][1], lo, sizeof lo); a[m][1][m] = -lo[m]; }
        if (nl < l[m] - RJ.tol) { memcpy(a[m][0], hi, sizeof hi); a[m][0][m] = -hi[m]; }
        l[m] = nl; h[m] = nh;
    }
    for (int c = 0; c < 3; c++) J[c] = a[k][1][c] - a[k][0][c];
}

/* the shift from one copy to the next along axis k, deformed as drawn */
static void rep_vec(int k, float P[3]) {
    P[0] = P[1] = P[2] = 0.f;
    P[k] = app_rep_pitch(k);
    rep_ensure();
    if (!G.rep_follow || !G.deform || !RJ.ok) return;
    float f[2] = { G.deform_scale * G.anim_factor, G.deform_scale * G.anim_factor2 };
    for (int q = 0; q < 2; q++) {
        if (!RJ.has[q] || f[q] == 0.f) continue;
        float J[3];
        rep_jump(q, k, J);
        for (int c = 0; c < 3; c++) P[c] += f[q] * J[c];
    }
}

static int rep_count(int k) { return G.rep[k] ? CV_MAX(1, CV_MIN(G.rep_n[k], 100)) : 1; }

static int mirror_masks(int* out) {
    int en = (G.sym[0] ? 1 : 0) | (G.sym[1] ? 2 : 0) | (G.sym[2] ? 4 : 0), n = 0;
    for (int m = 0; m < 8; m++) if ((m & en) == m) out[n++] = m;
    return n;
}

static int cyc_count(void) {
    if (!G.cyc_on) return 1;
    int n = CV_MAX(1, CV_MIN(G.cyc_n, 720));
    return CV_MAX(1, CV_MIN(G.cyc_show, n));
}

/* rotation of sector j about the cyclic axis: R (row major) */
static void cyc_rot(int j, float R[3][3]) {
    double a = 2.0 * 3.14159265358979323846 * j / CV_MAX(1, G.cyc_n), c = cos(a), s = sin(a);
    int x = (G.cyc_axis + 1) % 3, y = (G.cyc_axis + 2) % 3, z = G.cyc_axis;
    memset(R, 0, 9 * sizeof(float));
    R[z][z] = 1.f;
    R[x][x] = (float)c; R[x][y] = (float)-s;
    R[y][x] = (float)s; R[y][y] = (float)c;
}

int app_copies(void) {
    int ms[8], n = mirror_masks(ms) * cyc_count() * rep_count(0) * rep_count(1) * rep_count(2);
    return CV_MIN(n, REP_MAX_DRAWN);
}

/* instance i: mirror mask, cyclic sector and shift */
static void copy_of(int i, int* mask, int* sector, float off[3]) {
    int ms[8], nm = mirror_masks(ms);
    *mask = ms[i % nm];
    int r = i / nm, nc = cyc_count();
    *sector = r % nc;
    r /= nc;
    off[0] = off[1] = off[2] = 0.f;
    for (int k = 0; k < 3; k++) {
        int n = rep_count(k), j = r % n;
        r /= n;
        if (!j) continue;
        float P[3];
        rep_vec(k, P);
        for (int c = 0; c < 3; c++) off[c] += (float)j * P[c];
    }
}

void app_copy_matrix(int i, float* M) {
    int m, j; float off[3], S[16];
    copy_of(i, &m, &j, off);
    sym_matrix(m, S);
    if (j) {                                            /* turn about the axis through cyc_o */
        float R[3][3], T[16] = { 0 };
        cyc_rot(j, R);
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) T[c * 4 + r] = R[r][c];
            T[12 + r] = G.cyc_o[r] - (R[r][0] * G.cyc_o[0] + R[r][1] * G.cyc_o[1] + R[r][2] * G.cyc_o[2]);
        }
        T[15] = 1.f;
        m4_mul(M, T, S);
    } else {
        memcpy(M, S, sizeof S);
    }
    for (int k = 0; k < 3; k++) M[12 + k] += off[k];    /* shift after the reflection and turn */
}

/* A world ray in the frame of instance i: undo the shift, the turn, then the
   reflection (its own inverse). None changes lengths, so hit distances compare. */
void copy_ray(int i, const float o[3], const float d[3], float mo[3], float md[3]) {
    int m, j; float off[3], p[3], q[3];
    copy_of(i, &m, &j, off);
    for (int k = 0; k < 3; k++) { p[k] = o[k] - off[k]; q[k] = d[k]; }
    if (j) {                                            /* R^T about cyc_o */
        float R[3][3], a[3], b[3];
        cyc_rot(j, R);
        for (int k = 0; k < 3; k++) a[k] = p[k] - G.cyc_o[k];
        for (int k = 0; k < 3; k++) {
            b[k] = R[0][k] * q[0] + R[1][k] * q[1] + R[2][k] * q[2];
            p[k] = G.cyc_o[k] + R[0][k] * a[0] + R[1][k] * a[1] + R[2][k] * a[2];
        }
        memcpy(q, b, sizeof q);
    }
    for (int k = 0; k < 3; k++) {
        bool r = m >> k & 1;
        mo[k] = r ? 2.f * app_sym_plane(k) - p[k] : p[k];
        md[k] = r ? -q[k] : q[k];
    }
}

/* box of the model with all its copies */
static void sym_extend(v3* lo, v3* hi) {
    float* l = &lo->x; float* h = &hi->x;
    mirror_extend(l, h);
    if (cyc_count() > 1) {                              /* all turned corners */
        float L[3] = { l[0], l[1], l[2] }, H[3] = { h[0], h[1], h[2] };
        for (int j = 1, n = cyc_count(); j < n; j++) {
            float R[3][3];
            cyc_rot(j, R);
            for (int c = 0; c < 8; c++) {
                float p[3] = { c & 1 ? H[0] : L[0], c & 2 ? H[1] : L[1], c & 4 ? H[2] : L[2] }, a[3];
                for (int k = 0; k < 3; k++) a[k] = p[k] - G.cyc_o[k];
                for (int k = 0; k < 3; k++) {
                    float w = G.cyc_o[k] + R[k][0] * a[0] + R[k][1] * a[1] + R[k][2] * a[2];
                    l[k] = fminf(l[k], w); h[k] = fmaxf(h[k], w);
                }
            }
        }
    }
    float add_lo[3] = { 0 }, add_hi[3] = { 0 };
    for (int k = 0; k < 3; k++) {
        if (rep_count(k) < 2) continue;
        float P[3];
        rep_vec(k, P);
        for (int c = 0; c < 3; c++) {
            float span = (float)(rep_count(k) - 1) * P[c];
            if (span > 0) add_hi[c] += span; else add_lo[c] += span;
        }
    }
    for (int c = 0; c < 3; c++) { l[c] += add_lo[c]; h[c] += add_hi[c]; }
}

/* model matrix of mirror copy `m` (bit k = reflected across the k plane) */
void sym_matrix(int m, float* M) {
    for (int i = 0; i < 16; i++) M[i] = i % 5 == 0 ? 1.f : 0.f;
    for (int k = 0; k < 3; k++)
        if (m >> k & 1) { M[k * 5] = -1.f; M[12 + k] = 2.f * app_sym_plane(k); }
}

void app_sym_changed(void) { app_fit(); }

void app_sym_toggled(int k) {
    if (k < 0 || k > 2) return;
    if (G.sym[k]) G.sym_at[k] = sym_auto(k);
    app_fit();
}

/* View box: the drawn shape united with the undeformed one. It sets the depth
   range, so results that carry a part far from where it started stay visible. */
/* the box grown by the imported geometry shown */
static void stl_extend(v3* lo, v3* hi) {
    v3 a, b;
    if (!app_stl_bounds(&a, &b)) return;
    lo->x = fminf(lo->x, a.x); lo->y = fminf(lo->y, a.y); lo->z = fminf(lo->z, a.z);
    hi->x = fmaxf(hi->x, b.x); hi->y = fmaxf(hi->y, b.y); hi->z = fmaxf(hi->z, b.z);
}

void view_bounds(void) {
    v3 lo = G.bmin, hi = G.bmax, dl, dh;
    if (drawn_box(&dl, &dh)) {
        lo.x = fminf(lo.x, dl.x); lo.y = fminf(lo.y, dl.y); lo.z = fminf(lo.z, dl.z);
        hi.x = fmaxf(hi.x, dh.x); hi.y = fmaxf(hi.y, dh.y); hi.z = fmaxf(hi.z, dh.z);
    }
    sym_extend(&lo, &hi);
    stl_extend(&lo, &hi);
    G.vmin = lo; G.vmax = hi;
    v3 e = v3_sub(hi, lo);
    G.vdiag = sqrtf(v3_dot(e, e));
    if (!(G.vdiag > 0) || isinf(G.vdiag)) G.vdiag = G.diag;
}

void app_fit(void) {
    if (!G.loaded) return;
    view_bounds();
    v3 lo, hi;                                   /* frame the shape as drawn */
    if (!drawn_box(&lo, &hi)) { lo = G.bmin; hi = G.bmax; }
    sym_extend(&lo, &hi);
    stl_extend(&lo, &hi);
    G.cam.target = v3_scale(v3_add(lo, hi), 0.5f);
    G.orbit_pivot_on = false;                    /* the view is recentred: a turn is about its centre again */
    v3 e = v3_sub(hi, lo);
    float r = 0.5f * sqrtf(v3_dot(e, e));
    if (!(r > 0) || isinf(r)) r = 0.5f * CV_MAX(G.diag, 1e-6f);
    float aspect = G.vp_h > 0 ? (float)G.vp_w / (float)G.vp_h : 1.f;
    float half = G.cam.fovy * 0.5f;
    float fit = aspect < 1.f ? atanf(tanf(half) * aspect) : half;
    G.cam.dist = r / sinf(fit) * 1.05f;
}

/* the farthest the eye may back off: the model still about 2.5 % of the view's
   height. Further out it is less than a pixel and is no longer drawn, as if gone */
float app_dist_max(void) {
    float r = 0.5f * CV_MAX(CV_MAX(G.vdiag, G.diag), 1e-6f);
    return 40.f * r / sinf(G.cam.fovy * 0.5f);
}

/* a zoom factor on the distance, held so the eye stays within app_dist_max */
float app_zoom_factor(float f) {
    float lim = app_dist_max();
    if (f > 1.f && G.cam.dist * f > lim) f = CV_MAX(lim / CV_MAX(G.cam.dist, 1e-30f), 1.f);
    return f;
}

bool app_project(v3 p, float* sx, float* sy) {
    float mvp[16], mv[16];
    cam_matrices(mvp, mv, NULL);
    float c[4];
    for (int r = 0; r < 4; r++) c[r] = mvp[r] * p.x + mvp[4 + r] * p.y + mvp[8 + r] * p.z + mvp[12 + r];
    if (c[3] <= 1e-9f) return false;
    *sx = G.vp_x + (c[0] / c[3] * 0.5f + 0.5f) * G.vp_w;
    *sy = G.vp_y + (0.5f - c[1] / c[3] * 0.5f) * G.vp_h;
    return true;
}

void app_goto_node(uint32_t n) {
    if (!G.loaded || n >= G.frd.n_nodes) return;
    float sc = G.deform ? G.deform_scale * G.anim_factor : 0.f;
    const float* p = G.frd.xyz + 3 * n;
    const float* d = G.disp ? G.disp + 3 * n : NULL;
    G.orbit_pivot_on = false;
    G.cam.target = v3_make(p[0] + (d ? d[0] * sc : 0), p[1] + (d ? d[1] * sc : 0), p[2] + (d ? d[2] * sc : 0));
}

/* a node or element by its id in the file: probe it and look at it */
void app_probe_at(uint32_t i, bool element) {
    uint32_t e = element ? i : UINT32_MAX, n = element ? G.frd.conn[G.frd.eoff[i]] : i;
    for (int pass = 0; pass < 2 && e == UINT32_MAX; pass++)           /* a shown element holding the node, else any */
        for (uint32_t k = 0; k < G.frd.n_elems && e == UINT32_MAX; k++)
            if (pass || !G.vis || G.vis[k])
                for (uint32_t j = G.frd.eoff[k]; j < G.frd.eoff[k + 1]; j++) if (G.frd.conn[j] == n) { e = k; break; }
    G.probe.hit = true; G.probe.elem = e == UINT32_MAX ? 0 : e; G.probe.node = n; G.probe.t = 0; G.probe.tri = UINT32_MAX;
    G.probe_on = e != UINT32_MAX;
    G.probe_ip = G.probe_dip = 0;
    G.boxq.on = false;
    G.probe_value = !G.has_field ? NAN : app_en_active() ? (e != UINT32_MAX ? app_en_probe(e, n) : NAN)
                  : app_nrec_active() ? (e != UINT32_MAX ? nrec_value(e, n) : NAN)
                  : G.elem_mode ? (e != UINT32_MAX ? G.elem_val[e] : NAN) : G.scalar[n];
    app_pick_clear();
}

bool app_find(uint32_t id, bool element) {
    if (!G.loaded) return false;
    uint32_t i = element ? cv_frd_elem_index(&G.frd, id) : cv_frd_node_index(&G.frd, id);
    if (i == UINT32_MAX) return false;
    app_probe_at(i, element);
    if (element) app_fit_element(i); else app_goto_node(i);
    return true;
}

void app_fit_element(uint32_t e) {
    if (!G.loaded || e >= G.frd.n_elems) return;
    float sc = G.deform ? G.deform_scale * G.anim_factor : 0.f;
    v3 lo = v3_make(INFINITY, INFINITY, INFINITY), hi = v3_make(-INFINITY, -INFINITY, -INFINITY);
    for (uint32_t j = G.frd.eoff[e]; j < G.frd.eoff[e + 1]; j++) {
        const float* p = G.frd.xyz + 3 * G.frd.conn[j];
        const float* d = G.disp ? G.disp + 3 * G.frd.conn[j] : NULL;
        v3 q = v3_make(p[0] + (d ? d[0] * sc : 0), p[1] + (d ? d[1] * sc : 0), p[2] + (d ? d[2] * sc : 0));
        lo.x = fminf(lo.x, q.x); lo.y = fminf(lo.y, q.y); lo.z = fminf(lo.z, q.z);
        hi.x = fmaxf(hi.x, q.x); hi.y = fmaxf(hi.y, q.y); hi.z = fmaxf(hi.z, q.z);
    }
    G.cam.target = v3_scale(v3_add(lo, hi), 0.5f);
    v3 ext = v3_sub(hi, lo);
    float r = 0.5f * sqrtf(v3_dot(ext, ext));
    if (r > 0) G.cam.dist = r / sinf(G.cam.fovy * 0.5f) * 3.f;     /* the element fills a third of the view */
}

void app_view(int p) { app_view_push(); app_view_nohist(p); }

/* ---- animated view changes -------------------------------------------------------- */

/* A view change sets the final camera as always, then (view_anim_begin) hands the
   camera back to its start and blends to the final one over G.view_anim_sec. The
   blend runs on the free orientation, so the turntable flag is held on meanwhile. */
static struct { bool on; cv_camera a, b, last; bool free_b; double t0; } VA;

bool ui_test_on(void);                   /* ui.h; no GUI headers here */

static bool view_anim_wanted(void) {
    return G.view_anim && G.view_anim_sec > 0.f && G.loaded && !G.video && G.seq_left <= 0 && !O.shot_path && !O.export_anim &&
           !ui_test_on() && !app_render_active() && !app_picture_busy() && !app_report_busy();
}

bool app_view_animating(void) { return VA.on; }

/* jump to the final camera (any input, or something that needs it: history, a load) */
void app_view_anim_finish(void) {
    if (!VA.on) return;
    VA.on = false;
    G.cam = VA.b;
    G.orbit_free = VA.free_b;
}

void app_view_anim_tick(void) {
    if (!VA.on) return;
    if (memcmp(&VA.last, &G.cam, sizeof G.cam)) {          /* the camera was moved by something else: that wins */
        VA.on = false;
        G.orbit_free = VA.free_b;
        return;
    }
    float u = (float)((cv_now() - VA.t0) / G.view_anim_sec);
    if (u >= 1.f) { app_view_anim_finish(); return; }
    u = u * u * (3.f - 2.f * u);                           /* smoothstep */
    cv_cam_blend(&VA.a, &VA.b, u, &G.cam);
    VA.last = G.cam;
}

/* G.cam is the final camera, a the one before it (fa: its turntable flag) */
static void view_anim_begin(cv_camera a, bool fa) {
    app_view_anim_finish();
    if (!view_anim_wanted() || !memcmp(&a, &G.cam, sizeof a)) return;
    cv_camera b = G.cam;
    bool fb = G.orbit_free;
    if (!fa || !(v3_dot(a.fdir, a.fdir) > 0.5f)) { G.cam = a; free_from_turntable(); a = G.cam; G.cam = b; }
    VA.a = a; VA.b = b; VA.free_b = fb; VA.t0 = cv_now(); VA.on = true;
    G.cam = a; G.orbit_free = true;
    VA.last = G.cam;
    app_wake();
}

/* look from a world direction (the view cube's 26 regions): the same as an axis
   view, along the up axis with yaw 0, the zoom and target kept */
void app_view_dir(v3 w) {
    const float lim = 89.9f * 3.14159265f / 180.f;
    app_view_anim_finish();
    cv_camera a = G.cam;
    bool fa = G.orbit_free;
    v3 f = to_frame(v3_norm(w));
    float d = G.cam.dist;
    v3 t = G.cam.target;
    G.orbit_pivot_on = false;
    G.cam.pitch = CV_MAX(-lim, CV_MIN(lim, asinf(f.y)));
    G.cam.yaw = fabsf(f.y) > 0.99f ? 0.f : atan2f(f.x, f.z);
    free_from_turntable();
    G.cam.dist = d;
    G.cam.target = t;
    view_anim_begin(a, fa);
}

void app_view_nohist(int p) {
    const float d2r = 3.14159265f / 180.f, lim = 89.9f * d2r;
    app_view_anim_finish();
    cv_camera a = G.cam;
    bool fa = G.orbit_free;
    G.orbit_pivot_on = false;                    /* a preset view: turn about its centre again */
    /* eye direction of each axis view, in world coordinates */
    static const float D[6][3] = { {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1} };
    if (p >= CV_VIEW_PX && p <= CV_VIEW_NZ) {
        const float* w = D[p - CV_VIEW_PX];
        v3 f = to_frame(v3_make(w[0], w[1], w[2]));
        G.cam.pitch = CV_MAX(-lim, CV_MIN(lim, asinf(f.y)));
        G.cam.yaw = fabsf(f.y) > 0.99f ? 0.f : atan2f(f.x, f.z);   /* along the up axis: yaw 0 */
    } else {                                   /* iso: from above, turned about the up axis */
        G.cam.yaw = 35 * d2r; G.cam.pitch = 30 * d2r;
    }
    free_from_turntable();                     /* presets set the free orientation too */
    app_fit();
    view_anim_begin(a, fa);
}

/* ---- navigation, as CAD and FE pre-processors have it ------------------------------ */

/* The whole camera turned by angle a about a world axis through pivot: the
   pivot keeps its place on screen. Done on the free orientation; a turntable
   takes back the nearest angles (a tilt of its up axis is lost). */
void cam_turn(v3 axis, float a, v3 pivot) {
    bool tt = !G.orbit_free;
    if (tt || !(v3_dot(G.cam.fdir, G.cam.fdir) > 0.5f)) free_from_turntable();
    axis = v3_norm(axis);
    G.cam.fdir = v3_norm(rot(G.cam.fdir, axis, a));
    G.cam.fup = v3_norm(rot(G.cam.fup, axis, a));
    G.cam.target = v3_add(pivot, rot(v3_sub(G.cam.target, pivot), axis, a));
    if (tt) turntable_from_free();
}

/* Roll about the line of sight. A turntable keeps its up axis vertical, so
   rolling needs the free rotation: switched on, false returned. */
bool cam_roll(float a) {
    bool was = G.orbit_free;
    if (!was) app_set_orbit_free(true);
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    cam_turn(fwd, a, G.cam.target);
    return was;
}

/* cam_orbit about a model point: it keeps its place in the view (the target moves);
   not on: about the target */
void cam_orbit_about(float yaw, float pitch, bool on, v3 pivot) {
    v3 eye0, f0, r0, u0;
    cam_basis(&G.cam, &eye0, &f0, &r0, &u0);
    cam_orbit(yaw, pitch);
    if (!on) return;
    v3 eye1, f1, r1, u1;
    cam_basis(&G.cam, &eye1, &f1, &r1, &u1);
    G.cam.target = cv_pivot_target(pivot, eye0, r0, u0, f0, r1, u1, f1, G.cam.dist);
}

/* Object-mode navigation in the screen frame, independent of the mouse's turntable
   axes. Rotation enables free orientation so no component is lost at a pole. */
bool app_ndof_apply(const cv_ndof_state* s, float dt) {
    cv_ndof_move m;
    cv_ndof_opt o;
    o.speed = G.ndof_speed; o.dead = G.ndof_dead * 0.01f;
    o.zoom_lift = G.ndof_zoom_lift; memcpy(o.flip, G.ndof_flip, sizeof o.flip);
    o.lock_rot = G.ndof_lock_rot; o.lock_pan = G.ndof_lock_pan; o.dominant = G.ndof_dominant;
    if (!G.loaded || !cv_ndof_move_opt(s, dt, G.cam.dist, &o, &m)) return false;
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    G.cam.target = v3_add(G.cam.target, v3_add(v3_scale(right, m.pan[0]), v3_scale(up, m.pan[1])));
    G.cam.dist = CV_MAX(G.cam.dist * m.zoom, 1e-5f * CV_MAX(G.diag, 1e-6f));
    v3 turn = v3_add(v3_add(v3_scale(right, m.pitch), v3_scale(up, m.yaw)), v3_scale(fwd, -m.roll));
    float angle = sqrtf(v3_dot(turn, turn));
    if (angle > 0) {
        app_set_orbit_free(true);
        cam_turn(v3_scale(turn, 1.f / angle), angle, G.orbit_pivot_on ? G.orbit_pivot : G.cam.target);
    }
    app_wake();
    return true;
}

/* world length of one pixel at the depth of p */
float app_pixel_size(v3 p) {
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    float z = G.cam.ortho ? G.cam.dist : CV_MAX(v3_dot(v3_sub(p, eye), fwd), 1e-6f * CV_MAX(G.diag, 1e-6f));
    return 2.f * z * tanf(G.cam.fovy * 0.5f) / (float)CV_MAX(G.vp_h, 1);
}

/* the eye stays at its depth: a pan that brings p to the centre, which then
   becomes the orbit target */
static void center_on(v3 p) {
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    float z = v3_dot(v3_sub(p, eye), fwd);
    G.cam.target = p;
    G.orbit_pivot_on = false;
    if (!G.cam.ortho && z > 1e-6f * CV_MAX(G.diag, 1e-6f)) G.cam.dist = z;
}

/* Middle click / C, like Abaqus' "set rotation centre" and Revit's middle
   click: the point under the cursor moves to the view centre. */
bool app_center_at(float px, float py) {
    v3 p; bool on;
    if (!app_cursor_point(px, py, &p, &on)) return false;
    center_on(p);
    return true;
}

/* Normal to (SolidWorks' "normal to", FreeCAD's "align to face"): the face
   under the cursor faces the viewer. Its plane from three hits a few pixels
   apart; the view's up is kept as far as it can be. */
bool app_normal_to(float px, float py) {
    v3 p0, p1, p2; bool o0, o1, o2;
    const float h = 3.f;
    if (!app_cursor_point(px, py, &p0, &o0) || !o0) return false;
    if (!app_cursor_point(px + h, py, &p1, &o1) || !o1) { if (!app_cursor_point(px - h, py, &p1, &o1) || !o1) return false; }
    if (!app_cursor_point(px, py + h, &p2, &o2) || !o2) { if (!app_cursor_point(px, py - h, &p2, &o2) || !o2) return false; }
    v3 n = v3_cross(v3_sub(p1, p0), v3_sub(p2, p0));
    if (!(v3_dot(n, n) > 0)) return false;
    n = v3_norm(n);
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    if (v3_dot(n, fwd) > 0) n = v3_scale(n, -1.f);            /* the side the viewer is on */
    v3 u = v3_sub(up, v3_scale(n, v3_dot(up, n)));
    if (v3_dot(u, u) < 1e-6f) u = v3_sub(right, v3_scale(n, v3_dot(right, n)));
    bool tt = !G.orbit_free;
    G.cam.fdir = n; G.cam.fup = v3_norm(u);
    if (tt) turntable_from_free();                            /* square to the face, up axis kept upright */
    G.cam.target = p0;
    G.orbit_pivot_on = false;
    return true;
}

/* Box zoom: the box drawn fills the view. Aimed at the model under the box
   centre (else the target's depth), the eye brought as close as the box asks. */
void app_box_zoom(float x0, float y0, float x1, float y1) {
    float bw = fabsf(x1 - x0), bh = fabsf(y1 - y0);
    if (bw < 4 && bh < 4) return;
    float f = CV_MAX(bw / (float)CV_MAX(G.vp_w, 1), bh / (float)CV_MAX(G.vp_h, 1));
    v3 p; bool on;
    if (!app_cursor_point(0.5f * (x0 + x1), 0.5f * (y0 + y1), &p, &on)) return;
    center_on(p);
    G.cam.dist = CV_MAX(G.cam.dist * f, 1e-5f * CV_MAX(G.diag, 1e-6f));
}

/* ---- view history: back / forward, like a browser (Ctrl+Z / Ctrl+Y) */
enum { VIEW_HIST = 32 };
static struct { cv_camera back[VIEW_HIST], fwd[VIEW_HIST]; int nb, nf; } VH;

static void hist_add(cv_camera* s, int* n, const cv_camera* c) {
    if (*n == VIEW_HIST) { memmove(s, s + 1, (VIEW_HIST - 1) * sizeof *s); (*n)--; }
    s[(*n)++] = *c;
}

void app_view_push(void) {
    app_view_anim_finish();                       /* the history keeps the final camera */
    if (VH.nb && !memcmp(&VH.back[VH.nb - 1], &G.cam, sizeof G.cam)) return;
    hist_add(VH.back, &VH.nb, &G.cam);
    VH.nf = 0;
}

bool app_view_undo(int dir) {
    app_view_anim_finish();
    cv_camera* from = dir < 0 ? VH.back : VH.fwd;
    int* nfrom = dir < 0 ? &VH.nb : &VH.nf;
    if (!*nfrom) return false;
    if (dir < 0) hist_add(VH.fwd, &VH.nf, &G.cam); else hist_add(VH.back, &VH.nb, &G.cam);
    G.cam = from[--*nfrom];
    return true;
}

void cam_matrices(float* mvp, float* mv, float* proj_out) {
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    float view[16], proj[16];
    m4_look_at(view, eye, fwd, right, up);
    float aspect = G.vp_h > 0 ? (float)G.vp_w / (float)G.vp_h : 1.f;
    float diag = CV_MAX(CV_MAX(G.vdiag, G.diag), 1e-6f);
    /* depth range from the eye's distance to the model (deformed + undeformed box),
       not to the orbit target: in free flight the eye can be far from, or inside, it */
    v3 c = v3_scale(v3_add(G.vmin, G.vmax), 0.5f);
    /* depth runs along the line of sight: a model off the view's centre (zoomed out
       toward the cursor) lies nearer than its straight distance and was cut away */
    float dc = v3_dot(v3_sub(c, eye), fwd);
    if (G.cam.ortho) {
        float hh = G.cam.dist * tanf(G.cam.fovy * 0.5f);
        m4_ortho(proj, hh * aspect, hh, dc - 2 * diag, dc + 2 * diag);
    } else {
        float nearp = CV_MAX(dc - diag, diag * 1e-3f);
        float farp = CV_MAX(dc + diag, 2.f * nearp);   /* the model behind the eye (flight): still a valid range */
        m4_perspective(proj, G.cam.fovy, aspect, nearp, farp);
    }
    memcpy(mv, view, sizeof view);
    if (proj_out) memcpy(proj_out, proj, sizeof proj);
    m4_mul(mvp, proj, view);
}

/* Ray through window pixel (px, py). */
static void cam_ray(float px, float py, float o[3], float d[3]) {
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    float nx = ((px - G.vp_x) / (float)G.vp_w) * 2.f - 1.f;
    float ny = 1.f - ((py - G.vp_y) / (float)G.vp_h) * 2.f;
    float aspect = (float)G.vp_w / (float)CV_MAX(G.vp_h, 1);
    float th = tanf(G.cam.fovy * 0.5f);
    v3 org = eye, dir;
    if (G.cam.ortho) {
        float hh = G.cam.dist * th;
        org = v3_add(eye, v3_add(v3_scale(right, nx * hh * aspect), v3_scale(up, ny * hh)));
        org = v3_sub(org, v3_scale(fwd, 4 * G.diag));
        dir = fwd;
    } else {
        dir = v3_norm(v3_add(fwd, v3_add(v3_scale(right, nx * th * aspect), v3_scale(up, ny * th))));
    }
    o[0] = org.x; o[1] = org.y; o[2] = org.z;
    d[0] = dir.x; d[1] = dir.y; d[2] = dir.z;
}

/* The point under window pixel (px, py): the model surface (mirror copies too) or
   an imported geometry layer, the nearest, when the ray hits one (*on_model), else
   the point at the orbit target's depth. */
/* The displacement a pick ray meets: DISP, and between two increments (smooth steps) the blended
   shape as drawn, folded into one array at scale 1 (kept while the shape stays the same). */
static const float* pick_disp(float* sc) {
    static float* buf; static size_t cap; static const float *kd, *kd2; static float ks, ks2; static unsigned kgen = ~0u;
    float sc2 = G.deform ? G.deform_scale * G.anim_factor2 : 0.f;
    if (!G.disp || !G.disp2 || sc2 == 0.f) return G.disp;
    size_t n = (size_t)G.frd.n_nodes * 3;
    if (!buf || cap < n || kd != G.disp || kd2 != G.disp2 || ks != *sc || ks2 != sc2 || kgen != G.field_gen) {
        if (cap < n) { free(buf); buf = malloc(n * sizeof *buf); cap = buf ? n : 0; }
        if (!buf) return G.disp;
        for (size_t i = 0; i < n; i++) buf[i] = *sc * G.disp[i] + sc2 * G.disp2[i];
        kd = G.disp; kd2 = G.disp2; ks = *sc; ks2 = sc2; kgen = G.field_gen;
    }
    *sc = 1.f;
    return buf;
}

bool app_cursor_point(float px, float py, v3* out, bool* on_model) {
    *on_model = false;
    if (!G.loaded) return false;
    float o[3], d[3];
    cam_ray(px, py, o, d);
    float sc = G.deform ? G.deform_scale * G.anim_factor : 0.f;
    const float* dsp = pick_disp(&sc);
    float cp[4];                                     /* what the cut took away is not there to hit */
    const float* cut = app_clip_plane(cp, &cp[3]) ? cp : NULL;
    float best = INFINITY;
    for (int i = 0, n = app_copies(); i < n; i++) {
        float mo[3], md[3];
        copy_ray(i, o, d, mo, md);
        cv_pick p = cv_pick_ray_clip(&G.frd, &G.skin, dsp, sc, mo, md, cut);
        if (p.hit && p.t < best) best = p.t;
    }
    best = fminf(best, app_stl_ray(o, d, NULL));     /* imported geometry: the view turns about it too */
    v3 org = v3_make(o[0], o[1], o[2]), dir = v3_make(d[0], d[1], d[2]);
    if (best < INFINITY) { *out = v3_add(org, v3_scale(dir, best)); *on_model = true; return true; }
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    float dn = v3_dot(dir, fwd);
    if (!(dn > 1e-6f)) return false;
    *out = v3_add(org, v3_scale(dir, v3_dot(v3_sub(G.cam.target, org), fwd) / dn));
    return true;
}

/* The box of everything drawn (the shape as drawn, every mirror / replicate copy,
   imported geometry), clipping ignored. */
static bool shown_box(float lo[3], float hi[3]) {
    for (int k = 0; k < 3; k++) { lo[k] = INFINITY; hi[k] = -INFINITY; }
    const float a[3] = { G.vmin.x, G.vmin.y, G.vmin.z }, b[3] = { G.vmax.x, G.vmax.y, G.vmax.z };
    for (int m = 0, n = app_copies(); m < n; m++) {
        float M[16];
        app_copy_matrix(m, M);
        for (int c = 0; c < 8; c++) {
            float p[3] = { c & 1 ? b[0] : a[0], c & 2 ? b[1] : a[1], c & 4 ? b[2] : a[2] };
            for (int k = 0; k < 3; k++) {
                float q = M[k] * p[0] + M[4 + k] * p[1] + M[8 + k] * p[2] + M[12 + k];
                lo[k] = fminf(lo[k], q); hi[k] = fmaxf(hi[k], q);
            }
        }
    }
    v3 sl, sh;
    if (app_stl_bounds(&sl, &sh)) {
        lo[0] = fminf(lo[0], sl.x); lo[1] = fminf(lo[1], sl.y); lo[2] = fminf(lo[2], sl.z);
        hi[0] = fmaxf(hi[0], sh.x); hi[1] = fmaxf(hi[1], sh.y); hi[2] = fmaxf(hi[2], sh.z);
    }
    return lo[0] <= hi[0] && lo[1] <= hi[1] && lo[2] <= hi[2];
}

/* squared distance from p to the box */
static float box_d2(const float p[3], const float lo[3], const float hi[3]) {
    float s = 0.f;
    for (int k = 0; k < 3; k++) { float e = fmaxf(fmaxf(lo[k] - p[k], p[k] - hi[k]), 0.f); s += e * e; }
    return s;
}

/* Off the model, the point to turn about: where the line of sight under the
   cursor enters the box of what is drawn (a wall beside the model); missing it,
   the point of the box nearest that line. Never far from the model. */
bool app_box_point(float px, float py, v3* out) {
    if (!G.loaded) return false;
    float lo[3], hi[3], o[3], d[3];
    if (!shown_box(lo, hi)) return false;
    cam_ray(px, py, o, d);
    float t0 = -INFINITY, t1 = INFINITY;      /* the slabs */
    for (int k = 0; k < 3; k++) {
        if (fabsf(d[k]) < 1e-12f) { if (o[k] < lo[k] || o[k] > hi[k]) { t0 = INFINITY; break; } continue; }
        float ta = (lo[k] - o[k]) / d[k], tb = (hi[k] - o[k]) / d[k];
        t0 = fmaxf(t0, fminf(ta, tb)); t1 = fminf(t1, fmaxf(ta, tb));
    }
    float t;
    if (t0 <= t1 && t1 >= 0.f) t = t0 >= 0.f ? t0 : 0.5f * t1;   /* inside the box (flight): halfway to its far wall */
    else {                                     /* a miss: the distance to the box along the ray is convex in t */
        float c[3], e = 0.f;
        for (int k = 0; k < 3; k++) { c[k] = 0.5f * (lo[k] + hi[k]); e += (hi[k] - lo[k]) * (hi[k] - lo[k]); }
        float a = 0.f, b = sqrtf((c[0] - o[0]) * (c[0] - o[0]) + (c[1] - o[1]) * (c[1] - o[1]) + (c[2] - o[2]) * (c[2] - o[2])) + 2.f * sqrtf(e);
        for (int i = 0; i < 80; i++) {
            float m1 = a + (b - a) / 3.f, m2 = b - (b - a) / 3.f;
            float p1[3] = { o[0] + m1 * d[0], o[1] + m1 * d[1], o[2] + m1 * d[2] };
            float p2[3] = { o[0] + m2 * d[0], o[1] + m2 * d[1], o[2] + m2 * d[2] };
            if (box_d2(p1, lo, hi) <= box_d2(p2, lo, hi)) b = m2; else a = m1;
        }
        t = 0.5f * (a + b);
    }
    float p[3];
    for (int k = 0; k < 3; k++) p[k] = fminf(fmaxf(o[k] + t * d[k], lo[k]), hi[k]);   /* onto the box */
    *out = v3_make(p[0], p[1], p[2]);
    return true;
}

bool app_pick(float px, float py, cv_pick* out, float o[3], float d[3]) {
    memset(out, 0, sizeof *out);
    if (!G.loaded) return false;
    cam_ray(px, py, o, d);
    float sc = G.deform ? G.deform_scale * G.anim_factor : 0.f;
    const float* dsp = pick_disp(&sc);
    float cp[4];                                     /* only what is drawn can be picked */
    const float* cut = app_clip_plane(cp, &cp[3]) ? cp : NULL;
    *out = cv_pick_ray_clip(&G.frd, &G.skin, dsp, sc, o, d, cut);
    /* mirror and replicate copies: the ray taken into the model's own frame
       (distances kept, so t compares directly) */
    for (int i = 1, n = app_copies(); i < n; i++) {
        float mo[3], md[3];
        copy_ray(i, o, d, mo, md);
        cv_pick p = cv_pick_ray_clip(&G.frd, &G.skin, dsp, sc, mo, md, cut);
        if (p.hit && (!out->hit || p.t < out->t)) {
            *out = p;
            memcpy(o, mo, 3 * sizeof *o); memcpy(d, md, 3 * sizeof *d);   /* gp_probe works in the model's frame */
        }
    }
    /* the filled cut: a click on it is a node on it, not the skin behind it */
    float o0[3], d0[3];
    cam_ray(px, py, o0, d0);                         /* o, d may hold a copy's ray by now */
    for (int i = 0, n = cut ? app_copies() : 0; i < n; i++) {
        float mo[3], md[3];
        copy_ray(i, o0, d0, mo, md);
        cv_pick p;
        if (app_clip_cap_pick(mo, md, &p) && (!out->hit || p.t < out->t)) {
            *out = p;
            memcpy(o, mo, 3 * sizeof *o); memcpy(d, md, 3 * sizeof *d);
        }
    }
    return out->hit;
}

void app_probe_pixel(float x, float y) { do_pick(x, y); }

/* the probe to what lies under the pixel; keep: the selection kept, no path or
   measurement fed (Ctrl+click) */
static void probe_px(float px, float py, bool keep) {
    if (!G.loaded) return;
    float o[3], d[3];
    float sc = G.deform ? G.deform_scale * G.anim_factor : 0.f;
    app_pick(px, py, &G.probe, o, d);
    G.probe_on = G.probe.hit;
    if (!keep) app_sel_clear();
    G.probe_ip = G.probe_dip = 0;
    if (!keep && G.probe.hit && G.path_arm) app_path_end(G.probe.node);
    if (!keep && G.probe.hit && !app_clip_pick(G.probe.node)) app_measure_pick(G.probe.node);   /* when one waits for its nodes */
    if (G.probe.hit) {
        G.probe_value = !G.has_field ? NAN
                      : app_en_active() ? app_en_probe(G.probe.elem, G.probe.node)
                      : (G.elem_mode || G.field_src == 1) ? G.elem_val[G.probe.elem] : G.scalar[G.probe.node];
        if (G.field_src == 1 && G.has_field) {    /* the integration point nearest the click */
            float h[3] = { o[0] + d[0] * G.probe.t, o[1] + d[1] * G.probe.t, o[2] + d[2] * G.probe.t };
            int ip; float v;
            if (gp_probe(G.probe.elem, h, sc, &ip, &v)) {
                G.probe_ip = app_nrec_active() ? 0 : ip;     /* recovered: the value at this element's node, not a point */
                G.probe_value = app_nrec_active() ? nrec_value(G.probe.elem, G.probe.node) : v;
            }
        }
        if (gp_loaded()) {                        /* for the Inspector's table, whatever field shows */
            float h[3] = { o[0] + d[0] * G.probe.t, o[1] + d[1] * G.probe.t, o[2] + d[2] * G.probe.t };
            G.probe_dip = gp_nearest(G.probe.elem, h, sc);
        }
        app_pick_kind_apply(o, d);
    } else app_pick_clear();
}

void do_pick(float px, float py) { probe_px(px, py, false); }
void app_probe_keep(float px, float py) { probe_px(px, py, true); }

/* ---- the corner gizmo's camera moves (ui_viewcube.c, ui_gizmo_menu.c) ---------------- */

bool app_gizmo_on(void) { return G.loaded && !G.hide_axes && G.gizmo_style != CV_GIZMO_OFF; }

/* an arrow beside the cube: turn 90 degrees or roll about the line of sight (viewcube.h).
   A turntable turns about the model's up axis, keeping its tilt (the way it is dragged);
   the free orientation about the screen's vertical. A roll switches the free rotation on,
   as cam_roll does. */
void app_view_arrow(int kind) {
    if (!G.loaded) return;
    bool roll = kind == CV_VC_ROLL_CW || kind == CV_VC_ROLL_CCW;
    app_view_push();
    G.orbit_pivot_on = false;
    if (!roll && !G.orbit_free) {
        cam_turn(cam_up_axis(), kind == CV_VC_TURN_L ? 1.57079633f : -1.57079633f, G.cam.target);
        return;
    }
    v3 eye, fwd, right, up;
    cam_basis(&G.cam, &eye, &fwd, &right, &up);
    float e[3] = { -fwd.x, -fwd.y, -fwd.z }, u[3] = { up.x, up.y, up.z }, e2[3], u2[3];
    cv_vc_arrow(kind, e, u, e2, u2);
    if (!G.orbit_free) app_set_orbit_free(true);
    G.cam.fdir = v3_norm(v3_make(e2[0], e2[1], e2[2]));
    G.cam.fup = v3_norm(v3_make(u2[0], u2[1], u2[2]));
}

/* the current camera as the model's home (kept in its sidecar) */
void app_home_set(void) {
    if (!G.loaded) return;
    cv_vc_home* h = &G.home;
    memset(h, 0, sizeof *h);
    h->set = true; h->ortho = G.cam.ortho; h->free = G.orbit_free; h->up_z = G.up_z;
    h->target[0] = G.cam.target.x; h->target[1] = G.cam.target.y; h->target[2] = G.cam.target.z;
    h->dist = G.cam.dist; h->yaw = G.cam.yaw; h->pitch = G.cam.pitch;
    h->fdir[0] = G.cam.fdir.x; h->fdir[1] = G.cam.fdir.y; h->fdir[2] = G.cam.fdir.z;
    h->fup[0] = G.cam.fup.x; h->fup[1] = G.cam.fup.y; h->fup[2] = G.cam.fup.z;
}

/* the home view; none set (or set for the other up axis): the iso view, fitted */
void app_home_go(void) {
    if (!G.loaded) return;
    const cv_vc_home* h = &G.home;
    app_view_push();
    if (!h->set || h->up_z != G.up_z) { app_view_nohist(CV_VIEW_ISO); return; }
    G.cam.target = v3_make(h->target[0], h->target[1], h->target[2]);
    G.cam.dist = h->dist; G.cam.yaw = h->yaw; G.cam.pitch = h->pitch;
    G.cam.fdir = v3_make(h->fdir[0], h->fdir[1], h->fdir[2]);
    G.cam.fup = v3_make(h->fup[0], h->fup[1], h->fup[2]);
    G.cam.ortho = h->ortho;
    G.orbit_free = h->free;
    G.orbit_pivot_on = false;
}
