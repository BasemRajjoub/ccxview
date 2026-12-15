/* sample_turbine.c -- a bladed turbine disc (blisk) in nickel alloy, axis along Z, spun up
   with hot gas on the blades, then its vibration modes.

   Geometry: per sector (one blade pitch) four mapped blocks tile the disc: A (under the
   blade), B (the passage beside it), C and D (upstream and downstream of the blade) and a
   fifth block, the blade, sits on A. Near the bore the four blocks are a plain regular grid;
   towards the rim their lines are morphed until they follow the blade's root footprint
   exactly, so the blade is welded to the rim with no tie and no gap. The disc has a thick
   hub, a thin dished web and a thick rim. The blade is a cambered airfoil (rounded nose,
   blunt trailing edge), tapered, twisted, leaning, with a fillet thickening at the root.
   Fields: static step: centrifugal load (speed squared) and temperature rising; rotating
   annulus (Lame) stresses, blade centrifugal tension, gas bending, fillet concentration,
   thermal stress. Frequency step: umbrella, 1..4 nodal diameter bending family, torsion family.
   q: lateral coordinate a (mm), side w (-1 pressure, 1 suction), height above rim h, chord x. */
#include "sample.h"
#include <math.h>

enum { P_NB, P_RB, P_TWIST, P_CHORD, P_RPM, P_TMAX, P_FINE, P_INCS };
#define PI    3.141592653589793
#define RB0   45.0                       /* bore and rim radius, mm */
#define RR    190.0
#define RHO   8.2e-9                     /* t/mm3 */
#define EMOD  205000.0
#define NU    0.3
#define ALPHA 1.3e-5
#define NMODE 8

typedef struct {
    int nb, nau, nav, nbv, nth, nc, nz, nrd, nrb;       /* sectors; divisions: chord, thickness, passage, around, rim rows, axial, disc and blade radial */
    double rb, tw, c0, p, W, hub, web, g0, a0, hf, om2, tg, f1;
} geo;

static void dims(const double* q, geo* g) {
    double s = q[P_FINE] / 100;
    g->nb = 4 * (int)floor(q[P_NB] / 4 + 0.5);
    g->nb = CV_MAX(CV_MIN(g->nb, 100), 12);
    g->nau = CV_MAX((int)floor(14 * s + 0.5), 8);
    g->nav = CV_MAX((int)floor(4 * s + 0.5), 3);
    g->nbv = 2 * g->nav;
    g->nth = g->nav + g->nbv;
    g->nc = CV_MAX((int)floor(3 * s + 0.5), 2);
    g->nz = g->nau + 2 * g->nc;
    g->nrd = CV_MAX((int)floor(28 * s + 0.5), 16);
    g->nrb = CV_MAX((int)floor(20 * s * q[P_RB] / 90 + 0.5), 10);
}
static uint64_t count(const double* q) {
    geo g; dims(q, &g);
    return (uint64_t)g.nb * ((uint64_t)(g.nau * g.nth + 2 * g.nth * g.nc) * (uint64_t)g.nrd + (uint64_t)g.nau * (uint64_t)g.nav * (uint64_t)g.nrb);
}

/* ---- the blade section ---- */
static double thick(double x) {          /* half thickness over the maximum thickness: NACA 4 digit, cut short at both ends (nose at 3 %): a blunt nose and tail */
    double e = 0.03 + 0.97 * x;
    return 5 * (0.2969 * sqrt(e) - 0.126 * e - 0.3516 * e * e + 0.2843 * e * e * e - 0.1015 * e * e * e * e) + 0.035 * x * x;
}
/* chord and maximum thickness at height h: taper, and the fillet thickening at the root */
static void sec_dims(const geo* g, double h, double* c, double* T) {
    double ze = h / g->rb, fh = exp(-h / g->hf);
    *c = g->c0 * (1 - 0.34 * ze) * (1 + 0.12 * fh);
    *T = (0.17 - 0.085 * ze) * g->c0 * (1 - 0.34 * ze) * (1 + 0.5 * fh);
}
static double stagger(const geo* g, double ze) { return g->g0 - g->tw * ze; }

/* x 0..1 along the chord, w -1 (pressure) .. 1 (suction): tangential position a and axial z */
static void section(const geo* g, double h, double x, double w, double o[2]) {
    double c, T, ze = h / g->rb, gam = stagger(g, ze);
    sec_dims(g, h, &c, &T);
    double hw = T * thick(x), fade = x < 0.1 ? (1 - x / 0.1) * (1 - x / 0.1) : 0;
    double xl = x * c - 0.2 * thick(0) * T * (1 - w * w) * fade - 0.4 * c;      /* round nose */
    double yl = (0.05 + 0.05 * ze) * c * 4 * x * (1 - x) + w * hw;
    o[0] = g->a0 + xl * sin(gam) + yl * cos(gam) + 0.06 * g->rb * ze * ze;
    o[1] = xl * cos(gam) - yl * sin(gam);
}
static void pa(const geo* g, double u, double v, double o[2]) { section(g, 0, 0.5 - 0.5 * cos(PI * u), 2 * v - 1, o); }

static void geom(const double* q, geo* g) {
    dims(q, g);
    g->rb = q[P_RB]; g->tw = q[P_TWIST] * PI / 180; g->g0 = 38 * PI / 180;
    g->p = 2 * PI * RR / g->nb;
    g->c0 = CV_MIN(q[P_CHORD], 0.78 * g->p);
    g->hf = CV_MAX(3, 0.06 * g->rb);
    g->a0 = 0;
    double o[2], zm = 0;
    pa(g, 0, 0, o); g->a0 = -o[0];                       /* the pressure side of the nose at a = 0 */
    for (int i = 0; i <= 20; i++) for (int s = 0; s < 2; s++) { pa(g, i / 20.0, s, o); zm = CV_MAX(zm, fabs(o[1])); }
    g->W = CV_MAX(22, 2 * zm + 12);
    g->hub = g->W + 34; g->web = CV_MAX(9, 0.3 * g->W);
    double om = q[P_RPM] * 2 * PI / 60;
    g->om2 = om * om; g->tg = q[P_TMAX];
    g->f1 = 520 * (g->c0 / 26) * (90 / g->rb) * (90 / g->rb);
}

/* ---- the disc: thickness, dish, and the block layouts in (a, z) ---- */
static double disc_t(const geo* g, double r) {
    double e = (r - RB0) / 26;
    return g->web + (g->hub - g->web) * exp(-e * e) + (g->W - g->web) * cv_s_smooth(RR - 84, RR - 50, r);
}
static double dish(double r) { double s = sin(PI * (r - RB0) / (RR - RB0)); return 9 * s * s; }

/* regular grid, and the blade footprint, of block kind (0 A, 1 B, 2 C, 3 D) at (u, v); t the thickness */
static void reg(const geo* g, int kind, double u, double v, double t, double o[2]) {
    double dz = t / g->nz, dp = g->p / g->nth;
    if (kind < 2) { o[0] = (kind ? g->nav + v * g->nbv : v * g->nav) * dp; o[1] = -t / 2 + (g->nc + u * g->nau) * dz; }
    else if (kind == 2) { o[0] = u * g->p; o[1] = -t / 2 + v * g->nc * dz; }
    else { o[0] = u * g->p; o[1] = t / 2 - (1 - v) * g->nc * dz; }
}
static void foot(const geo* g, int kind, double u, double v, double t, double o[2]) {
    double S[2], P[2], T[2], B[2];
    if (kind == 0) { pa(g, u, v, o); return; }
    if (kind == 1) {
        pa(g, u, 1, S); pa(g, u, 0, P);
        o[0] = S[0] + (P[0] + g->p - S[0]) * v; o[1] = S[1] + (P[1] - S[1]) * v;
        return;
    }
    int j = (int)floor(u * g->nth + 0.5), end = kind == 3;          /* along the polyline: nose or tail of the blade, then the passage's end */
    if (j <= g->nav) { pa(g, end, (double)j / g->nav, T); }
    else {
        double f = (double)(j - g->nav) / g->nbv;
        pa(g, end, 1, S); pa(g, end, 0, P);
        T[0] = S[0] + (P[0] + g->p - S[0]) * f; T[1] = S[1] + (P[1] - S[1]) * f;
    }
    pa(g, end, 0, P);
    if (kind == 2) { B[0] = 0.4 * (P[0] + u * g->p) + 0.6 * T[0]; B[1] = -t / 2; o[0] = B[0] + (T[0] - B[0]) * v; o[1] = B[1] + (T[1] - B[1]) * v; }
    else { B[0] = 0.4 * (P[0] + u * g->p) + 0.6 * T[0]; B[1] = t / 2; o[0] = T[0] + (B[0] - T[0]) * v; o[1] = T[1] + (B[1] - T[1]) * v; }
}

typedef struct { const geo* g; int k, kind; } mctx;
static void put(const geo* g, int k, double a, double z, double r, double rr, double w, double h, double x, double X[3], float q[4]) {
    double th = 2 * PI * k / g->nb + a / rr;
    X[0] = r * cos(th); X[1] = r * sin(th); X[2] = z;
    q[0] = (float)a; q[1] = (float)w; q[2] = (float)h; q[3] = (float)x;
}
static void map_disc(void* ctx, double u, double v, double w, double X[3], float q[4]) {
    const mctx* m = ctx; const geo* g = m->g;
    double r = RB0 + (RR - RB0) * w, t = disc_t(g, r), f = cv_s_smooth(RR - 42, RR - 12, r), a[2], b[2];
    reg(g, m->kind, u, v, t, a); foot(g, m->kind, u, v, t, b);
    double x = 0.5 - 0.5 * cos(PI * u);
    put(g, m->k, a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f + dish(r), r, RR, m->kind ? 0 : 2 * v - 1, 0, m->kind ? 0.5 : x, X, q);
}
static void map_blade(void* ctx, double u, double v, double w, double X[3], float q[4]) {
    const mctx* m = ctx; const geo* g = m->g;
    double h = g->rb * w, x = 0.5 - 0.5 * cos(PI * u), a[2];
    section(g, h, x, 2 * v - 1, a);
    put(g, m->k, a[0], a[1], RR + h, RR + h, 2 * v - 1, h, x, X, q);
}

static bool build(cv_sb* b) {
    geo* g = calloc(1, sizeof *g);
    if (!g) { b->oom = true; return false; }
    geom(b->p, g);
    b->user = g;
    uint32_t every = (uint32_t)CV_MAX(g->nb / 12, 1);
    for (int k = 0; k < g->nb; k++) {
        mctx m[5] = { { g, k, 0 }, { g, k, 1 }, { g, k, 2 }, { g, k, 3 }, { g, k, 4 } };
        cv_sb_blk A = cv_sb_block(b, g->nau, g->nav, g->nrd, map_disc, &m[0], 1, 1, 1);
        uint32_t e0 = A.e0;
        cv_sb_block(b, g->nau, g->nbv, g->nrd, map_disc, &m[1], 1, 1, 1);
        cv_sb_block(b, g->nth, g->nc, g->nrd, map_disc, &m[2], 1, 1, 1);
        cv_sb_block(b, g->nth, g->nc, g->nrd, map_disc, &m[3], 1, 1, 1);
        uint32_t e1 = (uint32_t)b->etype.n;
        cv_sb_blk Bl = cv_sb_block(b, g->nau, g->nav, g->nrb, map_blade, &m[4], 1, 1, 2);
        cv_sb_elset(b, "DISC", e0, e1 - e0);
        cv_sb_elset(b, "BLADES", Bl.e0, (uint32_t)b->etype.n - Bl.e0);
        if (k % every == 0) for (int i = 0; i <= g->nau; i += 3) cv_sb_nset(b, "BORE_Z", cv_sb_at(&A, i, 0, 0));
        if (k == 0 || k == g->nb / 2) cv_sb_nset(b, "BORE_Y", cv_sb_at(&A, 0, 0, 0));
        if (k == g->nb / 4) cv_sb_nset(b, "BORE_X", cv_sb_at(&A, 0, 0, 0));
        if (b->oom) return false;
    }
    if (!cv_sb_weld(b, 0.004)) return false;
    int ni = (int)b->p[P_INCS];
    for (int s = 1; s <= ni; s++) {
        cv_sb_step(b, 1, s, (double)s / ni, 0);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
        cv_sb_field(b, "NDTEMP", "T");
    }
    for (int m = 0; m < NMODE; m++) {
        int nd = m < 5 ? m : m - 5;
        double f = m < 5 ? g->f1 * (1 + 0.07 * (1 - exp(-nd * nd / 6.0))) : 2.9 * g->f1 * (1 + 0.03 * (1 - exp(-nd * nd / 3.0)));
        cv_sb_step(b, 2, m + 1, f, m + 1);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
    }
    cv_sb_deck(b, "*MATERIAL, NAME=INCO718\n*ELASTIC\n205000., 0.3\n*DENSITY\n8.2E-9\n*EXPANSION\n1.3E-5\n"
                  "*SOLID SECTION, ELSET=DISC, MATERIAL=INCO718\n*SOLID SECTION, ELSET=BLADES, MATERIAL=INCO718\n"
                  "*BOUNDARY\nBORE_Z, 3, 3\nBORE_Y, 2, 2\nBORE_X, 1, 1\n"
                  "*STEP, INC=100\n*STATIC\n%.4f, 1.\n*DLOAD\nDISC, CENTRIF, %.1f, 0., 0., 0., 0., 0., 1.\n"
                  "BLADES, CENTRIF, %.1f, 0., 0., 0., 0., 0., 1.\n*NODE FILE\nU, NT\n*EL FILE\nS\n*END STEP\n"
                  "*STEP\n*FREQUENCY\n%d\n*NODE FILE\nU\n*EL FILE\nS\n*END STEP\n", 1.0 / ni, g->om2, g->om2, NMODE);
    return !b->oom;
}

/* ---- results ---- */
static double tdisc(const geo* g, double xr) { return 0.25 * g->tg + 0.37 * g->tg * xr * xr; }
static double tblade(const geo* g, double ze, double x) {
    double f = 1 - exp(-ze / 0.25);
    return 0.62 * g->tg + f * (0.23 * g->tg + 0.1 * g->tg * exp(-x / 0.12) - 0.04 * g->tg * x * x);
}
/* the blade's cross section area over its root area, and the centrifugal tension at height h (per omega squared) */
static double area(double ze) { double c = 1 - 0.34 * ze; return c * c * (0.17 - 0.085 * ze) / 0.17; }
static double cf(const geo* g, double h) {
    double s = 0, n = 10, d = (g->rb - h) / n;
    for (int i = 0; i < n; i++) { double y = h + (i + 0.5) * d; s += (RR + y) * area(y / g->rb) * d; }
    return RHO * s / area(h / g->rb);
}
static double hoopE(const geo* g, double r, double s2, double tau, double* sr, double* T) {   /* disc stresses at r; returns the hoop */
    double a = RB0, bb = RR, xr = (r - a) / (bb - a), k = (3 + NU) / 8 * RHO * g->om2 * s2;
    double st = k * (a * a + bb * bb + a * a * bb * bb / (r * r) - (1 + 3 * NU) / (3 + NU) * r * r);
    *sr = k * (a * a + bb * bb - a * a * bb * bb / (r * r) - r * r);
    double ld = g->nb * cf(g, 0) * g->om2 * s2 * 0.5 * g->c0 * g->c0 * 0.17 * 0.7 / (2 * PI * bb * g->W);      /* the blades pull on the rim */
    st += ld * bb * bb * (1 + a * a / (r * r)) / (bb * bb - a * a);
    *sr += ld * bb * bb * (1 - a * a / (r * r)) / (bb * bb - a * a);
    *T = 20 + (tdisc(g, xr) - 20) * tau;
    double tav = 0.25 * g->tg + 0.37 * g->tg * 0.5;
    return 0.85 * st - 1.2 * (tdisc(g, xr) - tav) * tau;
}
static double blade_axial(const geo* g, double h, double x, double w, double s2, double tau) {
    double ze = h / g->rb, fh = exp(-h / g->hf), zr = pow(1 - 0.34 * ze, 3) * pow(1 - 0.5 * ze, 2);
    double mem = cf(g, h) * g->om2 * s2 * (1 + fh);
    double bend = 150 * s2 * (1 - ze) * (1 - ze) / zr * (-w * thick(x) / 0.545 + 0.25 * (x - 0.4) / 0.6) * (1 + 1.5 * fh) * cv_s_smooth(0, 0.6 * g->hf, h);
    double th = -1.2 * 0.1 * g->tg * (exp(-x / 0.12) - 0.1) * (1 - exp(-ze / 0.25)) * tau;
    return mem + bend + th;
}
static void shear(double s, const double u[3], const double v[3], float* o) {          /* adds shear s between directions u and v */
    double p[3] = { u[0] + v[0], u[1] + v[1], u[2] + v[2] }, m[3] = { u[0] - v[0], u[1] - v[1], u[2] - v[2] };
    cv_s_uniaxial(s, p, o); cv_s_uniaxial(-s, m, o);
}

static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    const geo* g = b->user;
    int ni = (int)b->p[P_INCS], mode = step - ni, nd = mode < 5 ? mode : mode - 5;
    double sp = (step + 1.0) / ni, s2 = sp * sp, tau = sp, c0, T0;
    sec_dims(g, 0, &c0, &T0);
    for (uint32_t i = i0; i < i1; i++) {
        const float *X = b->xyz + 3 * (size_t)i, *q = b->q.a + 4 * (size_t)i;
        double r = hypot(X[0], X[1]), cs = X[0] / r, sn = X[1] / r, z = X[2];
        double h = CV_MAX(r - RR, 0), ze = h / g->rb, rr = CV_MIN(r, RR), xr = (rr - RB0) / (RR - RB0), x = q[3], w = q[1];
        double rh[3] = { cs, sn, 0 }, th[3] = { -sn, cs, 0 }, zh[3] = { 0, 0, 1 };
        double gam = stagger(g, ze), cc, TT;
        sec_dims(g, h, &cc, &TT);
        double nv[3] = { -sn * cos(gam), cs * cos(gam), -sin(gam) };          /* the blade's bending direction: normal to its chord */
        double da = q[0] - g->a0, rl = ze > 0;
        da -= g->p * floor(da / g->p + 0.5);
        double sc = da * sin(g->g0) + z * cos(g->g0), sno = da * cos(g->g0) - z * sin(g->g0);
        double blob = exp(-(sc * sc) / (1.6 * c0 * c0) - (sno * sno) / (3 * T0 * T0));
        if (mode < 0) {
            double sr, Td, st = hoopE(g, rr, s2, tau, &sr, &Td);
            double Tb = Td, ur, uz, ub = 0, un = 0;
            if (rl) Tb = 20 + (tblade(g, ze, x) - 20) * tau;
            if (field == 2) { out[i] = (float)(rl ? Tb : Td); continue; }
            if (field == 0) {
                ur = rr * (st - NU * sr) / EMOD + ALPHA * rr * (Td - 20);
                if (rl) {                               /* strain along the blade, summed */
                    double d = h / 8;
                    for (int j = 0; j < 8; j++) { double y = (j + 0.5) * d; ur += d * (cf(g, y) * g->om2 * s2 / EMOD + ALPHA * (20 + (tblade(g, y / g->rb, 0.4) - 20) * tau - 20)); }
                    double ph = ze * ze * (3 - ze) / 2;
                    ub = 0.5 * pow(g->rb / 90, 3) * s2 * ph;
                    un = ub + 0.012 * pow(ze, 1.5) * s2 * (x - 0.4) * cc;            /* gas deflection, and the untwist */
                }
                uz = (-NU / EMOD * (st + sr) + ALPHA * (Td - 20)) * z * cv_s_smooth(RB0, RB0 + 25, rr);
                float* o = out + 3 * (size_t)i;
                for (int c = 0; c < 3; c++) o[c] = (float)(ur * rh[c] + uz * zh[c] + un * (c == 0 ? -sn * cos(gam) : c == 1 ? cs * cos(gam) : -sin(gam)));
                continue;
            }
            float* o = out + 6 * (size_t)i;
            for (int c = 0; c < 6; c++) o[c] = 0;
            cv_s_uniaxial(rl ? 0 : sr, rh, o);
            double ax = rl ? blade_axial(g, h, x, w, s2, tau)
                                       : blob * exp(-(RR - r) / 9) * blade_axial(g, 0, 0.4, 0, s2, tau);
            cv_s_uniaxial(ax, rh, o);
            cv_s_uniaxial(rl ? 0.15 * ax : st, th, o);
            continue;
        }
        /* a mode: cos(nd * theta) round the disc, the blades bending (or twisting) out of plane */
        double C = cos(nd * atan2(X[1], X[0])), dr = 0.06, amp;
        double psi = sin(PI * ze / 2);
        if (mode < 5) amp = (1 - dr) * ze * ze * (3 - ze) / 2;
        else amp = (1 - dr) * psi * (x - 0.4) * cc / (0.6 * g->c0 * 0.66);
        if (field == 0) {
            float* o = out + 3 * (size_t)i;
            for (int c = 0; c < 3; c++) o[c] = (float)(C * (dr * xr * xr * zh[c] + (rl ? amp * nv[c] : 0)));
            continue;
        }
        float* o = out + 6 * (size_t)i;
        for (int c = 0; c < 6; c++) o[c] = 0;
        double sm = EMOD * 3 * 0.5 * T0 / (g->rb * g->rb), fh = exp(-h / g->hf);       /* bending stress of a unit tip amplitude, at the root */
        if (!rl) { cv_s_uniaxial(C * sm * 0.5 * exp(-(RR - r) / 20) * (1 + 0.5 * blob), rh, o); continue; }
        double gate = cv_s_smooth(0, 0.6 * g->hf, h), base = 0.5 * (1 - cv_s_smooth(0, 2 * g->hf, h));
        if (mode < 5) cv_s_uniaxial(C * sm * (base * (1 + 0.5 * blob) + (1 - ze) * (-w) * thick(x) / 0.545 * (1 + 1.2 * fh) * gate), rh, o);
        else {
            double tq = 79000 * (PI / 2 / g->rb) * 0.1 * cos(PI * ze / 2) * TT * 0.5 * w * (1 + 0.8 * fh) * gate;
            double ch[3] = { -sn * sin(gam), cs * sin(gam), cos(gam) };
            shear(C * tq, rh, ch, o);
            cv_s_uniaxial(C * sm * base * 0.5, rh, o);
        }
    }
}

const cv_sample cv_sample_turbine = {
    .id = "turbine", .name = "Turbine blisk",
    .shows = "A bladed disc spun up with hot gas, then its mode shapes: nodal diameters and blade bending, animated.",
    .par = {
        { "blades", "blades", 48, 12, 100, 1, "Number of blades; rounded to a multiple of 4" },
        { "length", "blade length (mm)", 90, 40, 160, 1, "Height of the blades above the rim" },
        { "twist", "blade twist (deg)", 35, 0, 60, 1, "Twist from root to tip" },
        { "chord", "root chord (mm)", 26, 12, 40, 1, "Chord of the blade at the root; limited by the blade pitch" },
        { "rpm", "speed (rpm)", 12000, 3000, 20000, 100, "Rotation speed: stress grows with its square" },
        { "tmax", "gas temperature (C)", 900, 400, 1200, 10, "Gas temperature at the blade tips" },
        { "fine", "mesh fineness (%)", 100, 50, 160, 1, "Scales the element size: 100 is about 400 thousand elements" },
        { "incs", "increments", 10, 3, 40, 1, "Steps of the spin-up" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "STRESS", .comp = "von Mises", .play = true,
};
