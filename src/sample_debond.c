/* sample_debond.c -- a double cantilever beam: two laminate arms (plies of alternating
   material, X along the beam, Y through the thickness, Z the width) bonded by a thin
   adhesive layer, with a starting crack at the end where small steel blocks are glued on
   and pull the arms apart. The crack runs along X, further in the middle than at the
   edges (a thumbnail front), with the opening growing like a^2 as it does in a DCB test.

   The bond is two half layers, each welded to its arm (tags 1 lower, 2 upper), coinciding
   at the mid plane while bonded, so a failed bond can never stretch across the open
   mouth. Each arm is a beam: a cubic from the loaded end to the front, a decaying tail
   (beam on elastic foundation, the same value, slope and curvature at the front) ahead of
   it, sections turned by the slope and offset along the normal. The opening at the front
   is the failure opening, so the adhesive stretches in a process zone ahead of it.
   q: 1 on the adhesive's nodes, 1 on the upper half layer's mid plane nodes (q[3]).
   SDEG follows the opening of the bond, CONTACT is on the mid plane of the upper half. */
#include "sample.h"
#include <math.h>

enum { P_LENGTH, P_ARM, P_PLIES, P_A0, P_OPEN, P_MIXED, P_ELEMS, P_INCS };
#define TA     0.3                       /* the adhesive, mm */
#define DF     0.12                      /* opening at which it has failed, mm */
#define D0     0.1                       /* ... and where damage starts, share of DF */
#define TMAX   35.0                      /* peel strength, MPa */
#define EEFF   45000.0                   /* smeared modulus of the arms, MPa */
#define BLOCK  6.0                       /* steel blocks: thickness, mm */
#define CURVE  0.13                      /* how far the front lags at the edges, share of its run */

typedef struct { double len, wid, ha, tp, a0, aend, open, sl, su, dx, lam; int np, nx, nz, ia, ib; } geo;

static void derive(const double* p, geo* g) {
    g->len = p[P_LENGTH]; g->wid = g->len / 6; g->ha = p[P_ARM]; g->np = (int)p[P_PLIES]; g->tp = g->ha / g->np;
    g->open = p[P_OPEN];
    g->sl = 0.5 - 0.4 * p[P_MIXED] / 100; g->su = 1 - g->sl;
    double m0 = p[P_ELEMS] * 1000 / (2 * g->np + 2 + 0.32);
    g->nx = CV_MAX((int)floor(sqrt(4 * m0) + 0.5), 60);
    g->nz = CV_MAX(2 * (int)floor(g->nx / 8.0 + 0.5), 8);
    g->dx = g->len / g->nx;
    g->ia = CV_MAX((int)floor(CV_MIN(p[P_A0], 0.4 * g->len) / g->dx + 0.5), 2);
    g->ib = CV_MAX((int)floor(0.08 * g->len / g->dx + 0.5), 4);
    g->a0 = g->ia * g->dx;
    g->aend = CV_MAX(0.75 * g->len, g->a0 + 0.2 * g->len);
    g->lam = 1 / (0.9 * g->ha);
}
static uint64_t count(const double* p) {
    geo g; derive(p, &g);
    return (uint64_t)g.nx * (uint64_t)g.nz * (uint64_t)(2 * g.np + 2) + (uint64_t)4 * (uint64_t)g.ib * (uint64_t)g.nz;
}

/* ---- the arms ---- */
typedef struct { double w[4], a, share; } armst;           /* the opening of this arm and its three derivatives at x */

static double front(const geo* g, double t, double z) {
    double am = CV_MAX(g->a0, g->aend * sqrt(t)), zt = 2 * z / g->wid - 1;
    return am - CURVE * (am - g->a0) * zt * zt;
}

static armst arm(const geo* g, double t, int up, double x, double z) {
    armst r;
    double a = front(g, t, z), t1 = (g->a0 / g->aend) * (g->a0 / g->aend), lam = g->lam;
    r.share = up ? g->su : g->sl;
    double D = r.share * g->open * t, wa = r.share * DF * pow(CV_MIN(t / t1, 1), 1.5);
    wa = CV_MIN(wa, 0.4 * D / (1 + 0.5 * lam * a));
    double sa = -0.5 * lam * wa, c3 = (D + sa * a - wa) / (2 * a * a * a), c1 = sa - 3 * c3 * a * a;
    r.a = a;
    if (x <= a) {
        r.w[0] = D + c1 * x + c3 * x * x * x; r.w[1] = c1 + 3 * c3 * x * x; r.w[2] = 6 * c3 * x; r.w[3] = 6 * c3;
        return r;
    }
    double s = x - a, k1 = 0.5 * lam * wa, k2 = 3 * c3 * a, e = exp(-lam * s);       /* tail: e^(-lam s) (wa + k1 s + k2 s^2) */
    double gg = wa + k1 * s + k2 * s * s, g1 = k1 + 2 * k2 * s, g2 = 2 * k2;
    r.w[0] = e * gg; r.w[1] = e * (g1 - lam * gg); r.w[2] = e * (g2 - 2 * lam * g1 + lam * lam * gg);
    r.w[3] = e * (-lam * lam * lam * gg + 3 * lam * lam * g1 - 3 * lam * g2);
    double win = 1 - cv_s_smooth(0.85 * g->len, g->len, x);                             /* nothing at the held end */
    for (int i = 0; i < 4; i++) r.w[i] *= win;
    return r;
}

/* the node's place when moved with its arm: section rotation, offset along the normal */
static void move(const geo* g, double t, int up, const float* x, double out[3]) {
    armst r = arm(g, t, up, x[0], x[2]);
    double sg = up ? 1 : -1, yc = TA / 2 + g->ha / 2, eta = sg * x[1] - yc, ph = atan(r.w[1]);
    out[0] = x[0] - eta * sin(ph) - x[0];
    out[1] = sg * (yc + r.w[0] + eta * cos(ph)) - x[1];
    out[2] = 0;
}

static double damage(const geo* g, double t, double x, double z, double* open) {
    double d = arm(g, t, 1, x, z).w[0] + arm(g, t, 0, x, z).w[0];
    *open = d;
    return x <= g->a0 * (1 + 1e-6) ? 1 : CV_MAX(0, CV_MIN((d - D0 * DF) / ((1 - D0) * DF), 1));
}

/* ---- the mesh ---- */
typedef struct { double x0, x1, y0, y1, wid; int layer, slave; } mctx;
static void map(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const mctx* c = ctx;
    x[0] = c->x0 + (c->x1 - c->x0) * u; x[1] = c->y0 + (c->y1 - c->y0) * w; x[2] = c->wid * v;
    q[0] = (float)c->layer; q[3] = (float)(c->slave && w == 0);
}

static bool build(cv_sb* b) {
    const double* p = b->p;
    geo g; derive(p, &g);
    int ni = (int)p[P_INCS], np = g.np;
    geo* user = malloc(sizeof *user);
    if (!user) { b->oom = true; return false; }
    *user = g; b->user = user;
    double xa = g.a0, L = g.len, W = g.wid, xb = g.ib * g.dx, ya = TA / 2;
    char nm[32];
    /* the adhesive first, so that its nodes keep their q when the arms are welded on */
    mctx lo[2] = { { 0, xa, -ya, 0, W, 1, 0 }, { xa, L, -ya, 0, W, 1, 0 } }, up[2] = { { 0, xa, 0, ya, W, 1, 1 }, { xa, L, 0, ya, W, 1, 1 } };
    cv_sb_blk la = cv_sb_block(b, g.ia, g.nz, 1, map, &lo[0], 1, 3, 2 * np + 1), lb = cv_sb_block(b, g.nx - g.ia, g.nz, 1, map, &lo[1], 1, 3, 2 * np + 1);
    cv_sb_blk ua = cv_sb_block(b, g.ia, g.nz, 1, map, &up[0], 2, 3, 2 * np + 2), ub = cv_sb_block(b, g.nx - g.ia, g.nz, 1, map, &up[1], 2, 3, 2 * np + 2);
    cv_sb_elset(b, "ADHESIVE_LOWER", la.e0, (uint32_t)(g.ia * g.nz)); cv_sb_elset(b, "ADHESIVE_LOWER", lb.e0, (uint32_t)((g.nx - g.ia) * g.nz));
    cv_sb_elset(b, "ADHESIVE_UPPER", ua.e0, (uint32_t)(g.ia * g.nz)); cv_sb_elset(b, "ADHESIVE_UPPER", ub.e0, (uint32_t)((g.nx - g.ia) * g.nz));
    cv_sb_blk* ply = malloc(2 * (size_t)np * sizeof *ply);
    if (!ply) { b->oom = true; return false; }
    for (int s = 0; s < 2; s++) for (int k = 0; k < np; k++) {            /* s 0 lower arm, from its inner face outwards; s 1 upper */
        mctx c = { 0, L, 0, 0, W, 0, 0 };
        double y0 = ya + k * g.tp, y1 = ya + (k + 1) * g.tp;
        c.y0 = s ? y0 : -y1; c.y1 = s ? y1 : -y0;
        int id = s * np + k;
        ply[id] = cv_sb_block(b, g.nx, g.nz, 1, map, &c, s ? 2 : 1, 1 + ((np - 1 - k) & 1), id + 1);
        snprintf(nm, sizeof nm, "PLY_%c%d", s ? 'U' : 'L', np - k);
        cv_sb_elset(b, nm, ply[id].e0, (uint32_t)(g.nx * g.nz));
    }
    mctx cb[2] = { { 0, xb, -ya - g.ha - BLOCK, -ya - g.ha, W, 0, 0 }, { 0, xb, ya + g.ha, ya + g.ha + BLOCK, W, 0, 0 } };
    cv_sb_blk bl = cv_sb_block(b, g.ib, g.nz, 2, map, &cb[0], 1, 4, 2 * np + 3), bu = cv_sb_block(b, g.ib, g.nz, 2, map, &cb[1], 2, 4, 2 * np + 4);
    cv_sb_elset(b, "BLOCK_LOWER", bl.e0, (uint32_t)(g.ib * g.nz * 2)); cv_sb_elset(b, "BLOCK_UPPER", bu.e0, (uint32_t)(g.ib * g.nz * 2));
    int zs = g.nz / 4;
    for (int j = 0; j <= g.nz; j += zs) {
        for (int i = 0; i <= g.ib; i += g.ib / 2) { cv_sb_nset(b, "PULL_UP", cv_sb_at(&bu, i, j, 2)); cv_sb_nset(b, "PULL_DOWN", cv_sb_at(&bl, i, j, 0)); }
        for (int k = 0; k < 2 * np; k++) { cv_sb_nset(b, "HELD", cv_sb_at(&ply[k], g.nx, j, 0)); cv_sb_nset(b, "HELD", cv_sb_at(&ply[k], g.nx, j, 1)); }
    }
    cv_sb_surface(b, "BOND_UPPER", &ub, CV_SB_WMIN); cv_sb_surface(b, "BOND_LOWER", &lb, CV_SB_WMAX);
    cv_sb_surface(b, "CRACK_UPPER", &ua, CV_SB_WMIN); cv_sb_surface(b, "CRACK_LOWER", &la, CV_SB_WMAX);
    free(ply);
    if (b->oom || !cv_sb_weld(b, 1e-4)) return false;
    for (int s = 1; s <= ni; s++) {
        cv_sb_step(b, 1, s, (double)s / ni, 0);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
        cv_sb_field(b, "SDEG", "SDEG");
        cv_sb_field(b, "CONTACT", "COPEN CSLIP1 CSLIP2 CPRESS CSHEAR1 CSHEAR2");
    }
    cv_sb_deck(b, "*MATERIAL, NAME=PLY_0\n*ELASTIC\n135000., 0.3\n*DENSITY\n1.6E-9\n"
                  "*MATERIAL, NAME=PLY_90\n*ELASTIC\n12000., 0.3\n*DENSITY\n1.6E-9\n"
                  "*MATERIAL, NAME=ADHESIVE\n*ELASTIC\n2500., 0.35\n"
                  "*MATERIAL, NAME=STEEL\n*ELASTIC\n210000., 0.3\n");
    for (int s = 0; s < 2; s++) for (int k = 0; k < np; k++)
        cv_sb_deck(b, "*SOLID SECTION, ELSET=PLY_%c%d, MATERIAL=%s\n", s ? 'U' : 'L', np - k, ((np - 1 - k) & 1) ? "PLY_90" : "PLY_0");
    cv_sb_deck(b, "*SOLID SECTION, ELSET=ADHESIVE_LOWER, MATERIAL=ADHESIVE\n*SOLID SECTION, ELSET=ADHESIVE_UPPER, MATERIAL=ADHESIVE\n"
                  "*SOLID SECTION, ELSET=BLOCK_LOWER, MATERIAL=STEEL\n*SOLID SECTION, ELSET=BLOCK_UPPER, MATERIAL=STEEL\n"
                  "*TIE, NAME=BOND, POSITION TOLERANCE=0.05\nBOND_UPPER, BOND_LOWER\n"
                  "*SURFACE INTERACTION, NAME=SI\n*SURFACE BEHAVIOR, PRESSURE-OVERCLOSURE=LINEAR\n1.E5\n"
                  "*CONTACT PAIR, INTERACTION=SI, TYPE=SURFACE TO SURFACE\nCRACK_UPPER, CRACK_LOWER\n"
                  "*STEP, NLGEOM, INC=2000\n*STATIC\n%.4f, 1.\n*BOUNDARY\nHELD, 1, 3\nPULL_UP, 3, 3\nPULL_DOWN, 3, 3\n"
                  "PULL_UP, 2, 2, %.3f\nPULL_DOWN, 2, 2, %.3f\n*NODE FILE\nU\n*EL FILE\nS\n*END STEP\n",
                  1.0 / ni, g.su * g.open, -g.sl * g.open);
    return true;
}

/* ---- the results ---- */
static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    const geo* g = b->user;
    double t = (step + 1.0) / (int)b->p[P_INCS], hh = g->ha / 2, yc = TA / 2 + hh;
    for (uint32_t i = i0; i < i1; i++) {
        const float *x = b->xyz + 3 * (size_t)i, *q = b->q.a + 4 * (size_t)i;
        int up = b->tag.a[i] == 2;
        double open, d = damage(g, t, x[0], x[2], &open);
        if (field == 0) { double m[3]; move(g, t, up, x, m); for (int c = 0; c < 3; c++) out[3 * (size_t)i + (size_t)c] = (float)m[c]; continue; }
        if (field == 2) { out[i] = q[0] > 0 ? (float)d : 0; continue; }
        if (field == 3) {
            if (q[3] <= 0) continue;
            double m[3], l[3];
            move(g, t, 1, x, m); move(g, t, 0, x, l);
            float* o = out + 6 * (size_t)i;
            for (int c = 0; c < 6; c++) o[c] = 0;
            o[0] = (float)CV_MAX(m[1] - l[1], 0);
            o[3] = (float)(1.0 * cv_s_smooth(0.25, 0.9, 1 - d));          /* the clamping of the intact bond, MPa */
            continue;
        }
        armst r = arm(g, t, up, x[0], x[2]);
        double eta = (up ? 1 : -1) * x[1] - yc, ec = CV_MAX(-hh, CV_MIN(hh, eta)), blk = fabs(eta) > hh + TA ? 0.5 : 1;
        double sxx = -EEFF * ec * r.w[2] * blk, tau = 0.5 * EEFF * r.w[3] * (ec * ec - hh * hh) * (up ? 1 : -1);
        sxx = 900 * tanh(sxx / 900); tau = 90 * tanh(tau / 90);
        /* the peel stress of the bond: bilinear in the opening, spreading into the arm */
        double T = open < D0 * DF ? TMAX * open / (D0 * DF) : TMAX * CV_MAX(DF - open, 0) / ((1 - D0) * DF);
        double depth = CV_MAX(CV_MIN(eta + hh, g->ha), 0), syy = T * 0.5 * (1 + cos(3.141592653589793 * depth / g->ha));
        if (x[0] <= g->a0) syy = 0;
        double tg[3] = { 1, (up ? 1 : -1) * r.w[1], 0 }, nm[3] = { -(up ? 1 : -1) * r.w[1], 1, 0 };
        float* o = out + 6 * (size_t)i;
        for (int c = 0; c < 6; c++) o[c] = 0;
        cv_s_uniaxial(sxx, tg, o);
        cv_s_uniaxial(syy, nm, o);
        o[3] += (float)tau;
    }
}

const cv_sample cv_sample_debond = {
    .id = "debond", .name = "Peeled laminate",
    .shows = "A bonded double cantilever beam peeled open: the crack runs, the adhesive fails in a process zone (SDEG), contact opening.",
    .par = {
        { "length", "length (mm)", 150, 100, 250, 1, "Length of the beam; the width is a sixth of it" },
        { "arm", "arm thickness (mm)", 4, 2, 8, 0.5, "Thickness of each arm" },
        { "plies", "plies per arm", 4, 2, 6, 1, "Plies in each arm, alternately 0 and 90 degrees" },
        { "a0", "initial crack (mm)", 35, 15, 100, 1, "Length of the starting crack, from the loaded end" },
        { "open", "opening (mm)", 40, 10, 80, 1, "Opening of the loaded ends at the last increment" },
        { "mixed", "mixed mode (%)", 0, 0, 100, 1, "0: both arms move the same (pure peel); 100: the lower arm moves much less (bending)" },
        { "elems", "elements (thousands)", 150, 30, 300, 1, "Size of the mesh" },
        { "incs", "increments", 60, 10, 200, 1, "Frames of the result" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "STRESS", .comp = "von Mises", .true_scale = true, .play = true,
};
