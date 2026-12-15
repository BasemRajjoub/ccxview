/* sample_plate.c -- the textbook case: a flat plate with a round hole, pulled along X.
   The load is known, so the numbers can be checked: at the hole's edge the stress
   across the load is three times the remote stress (Kirsch).

   Geometry: the plate lies in the XY plane around the hole (centre at the origin),
   thickness along Z, mid-plane at z = 0. Four blocks of Hex20 run from the circle to
   the square of the plate's width (the mid-side nodes lie on the true circle), the two
   ends are plain graded blocks. All of it is welded into one part.

   Fields: the exact Kirsch solution of the infinite plate (stress and plane stress
   displacements), whose part due to the hole is scaled by a smooth finite width factor
   (Heywood) so the peak stays right for a wide hole. Step 1: pull along X. Step 2: the
   load also turns on in Y (biaxial: the peak falls to twice the load). */
#include "sample.h"
#include <math.h>

enum { P_WIDTH, P_LENGTH, P_HOLE, P_THICK, P_LOAD, P_FINE, P_INCS };
#define PI    3.141592653589793
#define YOUNG 210000.0
#define POISS 0.3

static double hole(const double* p) { return CV_MIN(p[P_HOLE], 0.6 * p[P_WIDTH]) / 2; }      /* its radius */
static double len(const double* p) { return CV_MAX(p[P_LENGTH], 1.5 * p[P_WIDTH]); }
static int nt(const double* p) { return 6 + 4 * (int)p[P_FINE]; }                    /* around a quarter of the hole: even */
static int nr(const double* p) { return 4 + 3 * (int)p[P_FINE]; }                    /* from the hole outwards */
static int ne(const double* p) { return 2 + 3 * (int)p[P_FINE]; }                    /* along each end */
static int nz(const double* p) { return 2 * (int)CV_MAX(1, CV_MIN(floor(p[P_THICK] / 5 + 0.5), p[P_FINE])); }   /* even: a mid-plane */
static uint64_t count(const double* p) { return (uint64_t)nt(p) * (uint64_t)(4 * nr(p) + 2 * ne(p)) * (uint64_t)nz(p); }

/* ---- the mesh ------------------------------------------------------------------------- */

typedef struct { double a, s, h; int k; } ctx;      /* hole radius, half width, half length, quarter (or end: 4, 5) */

static double grade(double u, double g) { return (exp(g * u) - 1) / (exp(g) - 1); }    /* small elements first */

static void rotate(int k, double* x, double* y) {   /* k quarter turns */
    for (; k > 0; k--) { double t = *x; *x = -*y; *y = t; }
}

/* u outwards, v along the edge, w up, in the frame of the right-hand quarter or end */
static void map(void* c, double u, double v, double w, double x[3], float q[4]) {
    const ctx* m = c;
    double t = 2 * v - 1, px, py;
    (void)q; (void)w;
    if (m->k < 4) {
        double th = 0.5 * (atan(t) + 0.25 * PI * t), cx = m->a * cos(th), cy = m->a * sin(th), r = grade(u, 1.2);
        px = cx + r * (m->s - cx); py = cy + r * (t * m->s - cy);
    } else {
        px = m->s + (m->h - m->s) * grade(u, 1.2); py = t * m->s;
    }
    rotate(m->k < 4 ? m->k : 2 * (m->k - 4), &px, &py);
    x[0] = px; x[1] = py; x[2] = 0;       /* z: the block's */
}

/* a Hex20 block, nodes made as needed; the first element of it */
static uint32_t block(cv_sb* b, int nu, int nv, int nw, const ctx* m, double thick) {
    size_t gu = (size_t)(2 * nu + 1), gv = (size_t)(2 * nv + 1), gw = (size_t)(2 * nw + 1);
    uint32_t* id = malloc(gu * gv * gw * sizeof *id), e0 = (uint32_t)b->etype.n;
    if (!id) { b->oom = true; return e0; }
    memset(id, 0xFF, gu * gv * gw * sizeof *id);
    static const uint8_t o[20][3] = {
        {0,0,0}, {2,0,0}, {2,2,0}, {0,2,0}, {0,0,2}, {2,0,2}, {2,2,2}, {0,2,2},
        {1,0,0}, {2,1,0}, {1,2,0}, {0,1,0}, {0,0,1}, {2,0,1}, {2,2,1}, {0,2,1}, {1,0,2}, {2,1,2}, {1,2,2}, {0,1,2} };
    for (int l = 0; l < nw; l++) for (int j = 0; j < nv; j++) for (int i = 0; i < nu; i++) {
        uint32_t c[20];
        for (int a = 0; a < 20; a++) {
            int gi = 2 * i + o[a][0], gj = 2 * j + o[a][1], gl = 2 * l + o[a][2];
            uint32_t* n = &id[((size_t)gl * gv + (size_t)gj) * gu + (size_t)gi];
            if (*n == UINT32_MAX) {
                double x[3];
                float q[4] = { 0, 0, 0, 0 };
                map((void*)m, gi / (2.0 * nu), gj / (2.0 * nv), gl / (2.0 * nw), x, q);
                *n = cv_sb_node(b, x[0], x[1], (gl / (2.0 * nw) - 0.5) * thick, q, 1);
            }
            c[a] = *n;
        }
        cv_sb_elem(b, 4, c, 1, 1);
    }
    free(id);
    return e0;
}

static void surface(cv_sb* b, const char* name, uint32_t e0, int nu, int nv, int nw, int face) {
    int lo[3] = { 0, 0, 0 }, hi[3] = { nu, nv, nw };                      /* S4: u max, S3 / S5: v min / max */
    if (face == 4) lo[0] = nu - 1; else if (face == 3) hi[1] = 1; else lo[1] = nv - 1;
    for (int l = lo[2]; l < hi[2]; l++) for (int j = lo[1]; j < hi[1]; j++) for (int i = lo[0]; i < hi[0]; i++)
        cv_sb_surface_elem(b, name, e0 + ((uint32_t)l * (uint32_t)nv + (uint32_t)j) * (uint32_t)nu + (uint32_t)i, face);
}

static void pin(cv_sb* b, const char* name, double x, double y) {       /* the node at (x, y, 0) */
    for (uint32_t i = 0; i < b->n_nodes; i++) {
        const float* r = b->vxyz.a + 3 * (size_t)i;
        if (fabs(r[0] - x) < 1e-3 && fabs(r[1] - y) < 1e-3 && fabs(r[2]) < 1e-3) { cv_sb_nset(b, name, i); return; }
    }
}

static bool build(cv_sb* b) {
    const double* p = b->p;
    int n_t = nt(p), n_r = nr(p), n_e = ne(p), n_z = nz(p);
    double s = p[P_WIDTH] / 2, load = p[P_LOAD];
    for (int k = 0; k < 6; k++) {
        ctx m = { hole(p), s, len(p) / 2, k };
        bool end = k >= 4;
        int nu = end ? n_e : n_r;
        uint32_t e0 = block(b, nu, n_t, n_z, &m, p[P_THICK]);
        if (end) { surface(b, "ENDS", e0, nu, n_t, n_z, 4); surface(b, "SIDES", e0, nu, n_t, n_z, 3); surface(b, "SIDES", e0, nu, n_t, n_z, 5); }
        else if (k & 1) surface(b, "SIDES", e0, nu, n_t, n_z, 4);
    }
    if (b->oom || !cv_sb_weld(b, 1e-3)) return false;
    cv_sb_elset(b, "PLATE", 0, (uint32_t)b->etype.n);
    pin(b, "FIXX", 0, s); pin(b, "FIXX", 0, -s);
    pin(b, "FIXY", len(p) / 2, 0);
    pin(b, "FIXZ", 0, s); pin(b, "FIXZ", 0, -s); pin(b, "FIXZ", len(p) / 2, 0);

    int ni = (int)p[P_INCS];
    for (int st = 1; st <= 2; st++) for (int i = 1; i <= ni; i++) {
        cv_sb_step(b, st, i, (st - 1) + (double)i / ni, 0);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
    }
    cv_sb_deck(b, "*MATERIAL, NAME=STEEL\n*ELASTIC\n%.1f, %.2f\n*SOLID SECTION, ELSET=PLATE, MATERIAL=STEEL\n"
                  "*BOUNDARY\nFIXX, 1, 1\nFIXY, 2, 2\nFIXZ, 3, 3\n", YOUNG, POISS);
    cv_sb_deck(b, "*STEP\n*STATIC\n%.4f, 1.\n*DSLOAD\nENDS, P, %.4f\n*NODE FILE\nU\n*EL FILE\nS\n*END STEP\n", 1.0 / ni, -load);
    cv_sb_deck(b, "*STEP\n*STATIC\n%.4f, 1.\n*DSLOAD\nSIDES, P, %.4f\n*NODE FILE\nU\n*EL FILE\nS\n*END STEP\n", 1.0 / ni, -load);
    return true;
}

/* ---- the fields ------------------------------------------------------------------------ */

/* Heywood's stress concentration of a hole of d across a plate of width w, on the gross
   section; the hole's share of the peak stress over the far field, in units of the Kirsch one */
static double widen(double d, double w) {
    double r = d / w, kt = 3 - 3.14 * r + 3.667 * r * r - 1.527 * r * r * r;
    return (kt / (1 - r) - 1) / 2;
}

/* one remote stress s along X on the infinite plate: stress and displacement at (x, y), the
   far field plus c times what the hole adds */
static void kirsch(double a, double s, double c, double x, double y, double sg[3], double u[2]) {
    double r0 = CV_MAX(sqrt(x * x + y * y), 1e-9), r = CV_MAX(r0, a), r2 = r * r, co = x / r0, si = y / r0;
    double c2 = co * co - si * si, s2 = 2 * co * si, q = a * a / r2, q2 = q * q;
    double rr = -0.5 * s * q + 0.5 * s * (-4 * q + 3 * q2) * c2, tt = 0.5 * s * q - 1.5 * s * q2 * c2, rt = -0.5 * s * (2 * q - 3 * q2) * s2;
    sg[0] = s + c * (rr * co * co + tt * si * si - 2 * rt * co * si);
    sg[1] = c * (rr * si * si + tt * co * co + 2 * rt * co * si);
    sg[2] = c * ((rr - tt) * co * si + rt * (co * co - si * si));
    double mu = YOUNG / (2 * (1 + POISS)), kap = (3 - POISS) / (1 + POISS), f = s / (8 * mu);
    double ur = f * (2 * a * a / r + 2 * c2 * ((kap + 1) * a * a / r - a * a * a * a / (r2 * r))),
           ut = f * (-2 * s2 * (-(kap - 1) * a * a / r + a * a * a * a / (r2 * r)));
    u[0] = s * x / YOUNG + c * (ur * co - ut * si);
    u[1] = -POISS * s * y / YOUNG + c * (ur * si + ut * co);
}

static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    const double* p = b->p;
    int ni = (int)p[P_INCS];
    double a = hole(p), lx = (step < ni ? step + 1.0 : ni) / ni * p[P_LOAD], ly = (step < ni ? 0 : step + 1.0 - ni) / ni * p[P_LOAD];
    double cx = widen(2 * a, p[P_WIDTH]), cy = widen(2 * a, len(p));
    for (uint32_t i = i0; i < i1; i++) {
        const float* r = b->xyz + 3 * (size_t)i;
        double sx[3], ux[2], sy[3], uy[2];
        kirsch(a, lx, cx, r[0], r[1], sx, ux);
        kirsch(a, ly, cy, r[1], -r[0], sy, uy);             /* the load along Y: the same in axes turned a quarter */
        double sxx = sx[0] + sy[1], syy = sx[1] + sy[0], sxy = sx[2] - sy[2];
        if (field == 0) {
            float* o = out + 3 * (size_t)i;
            o[0] = (float)(ux[0] - uy[1]);
            o[1] = (float)(ux[1] + uy[0]);
            o[2] = (float)(-POISS / YOUNG * (sxx + syy) * r[2]);     /* thinner where pulled */
            continue;
        }
        float* o = out + 6 * (size_t)i;
        o[0] = (float)sxx; o[1] = (float)syy; o[2] = 0; o[3] = (float)sxy; o[4] = 0; o[5] = 0;
    }
}

const cv_sample cv_sample_plate = {
    .id = "plate", .name = "Plate with a hole",
    .shows = "Plate pulled along X: the stress at the hole's edge reads 3 times the load (2 times when pulled in Y too). Try the probe.",
    .par = {
        { "width", "width (mm)", 100, 40, 200, 1, "Across the load" },
        { "length", "length (mm)", 200, 100, 400, 1, "Along the load; at least 1.5 times the width" },
        { "hole", "hole diameter (mm)", 20, 4, 120, 1, "At most 60 % of the width" },
        { "thick", "thickness (mm)", 10, 2, 40, 1, "Along Z" },
        { "load", "remote stress (MPa)", 100, 10, 120, 1, "Pull far from the hole" },
        { "fine", "fineness", 3, 1, 6, 1, "Elements around the hole and through the thickness" },
        { "incs", "increments per step", 10, 2, 40, 1, "Step 1 pulls along X, step 2 adds the pull along Y" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "STRESS", .comp = "SXX",
    .play = true,
};
