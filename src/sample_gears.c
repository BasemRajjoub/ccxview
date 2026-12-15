/* sample_gears.c -- a spur gear pair in mesh, rolling by one tooth pitch of the pinion.
   Axes along Z, the pinion at the origin and the wheel on the +X axis. Real involute
   flanks (20 degrees, addendum 1 m, dedendum 1.25 m, an elliptical fillet into the root,
   a little backlash). One tooth sector is five structured blocks (tooth, rim below it,
   the two halves of the gap), turned round the gear and welded. The web and hub (the wheel's
   web is recessed) are a coarser ring of blocks of their own, tied to the rim.

   Step 1: the pinion turns by 360/z1 degrees and the wheel back by 360/z2, so the last
   increment looks like the first and plays as a loop. DISP is the true rotation.
   The stress is fixed in space while the gears turn: the contact points lie on the line
   of action (one or two pairs, the load handed over smoothly), so every node asks where
   its tooth is NOW: a Hertz spot under each contact, tension in the root fillet of the
   loaded flank and compression on the other, decaying into the rim, torsion in the web.
   q: 1 on the driving flank of a tooth, the tooth's number (2); tags: 1 2 pinion, wheel
   rim and teeth, 3 4 their web and hub, 5.. reference nodes. */
#include "sample.h"
#include <math.h>

enum { P_Z1, P_Z2, P_M, P_WIDTH, P_FINE, P_TORQUE, P_INCS };
#define PI    3.14159265358979323846
#define ALPHA (20 * PI / 180)
#define ESTAR 115385.0                          /* E / (2 (1 - nu^2)) of steel, MPa */

typedef struct {
    int    z, nt, nvt, nvb, nh, nz, nc, nr1, nr2, nzw, nzs;       /* mesh counts */
    bool   web;
    double cx, m, r, rb, ra, rf, rs, ri, rh, rbo, thin, pitch, c0, hs, wid, tw;
} gear;

static double inv(double a) { return tan(a) - a; }
static double half(const gear* g, double rho) {     /* angle from the tooth's centre line to its flank */
    double h = PI / (2 * g->z) - g->thin / (2 * g->r) + inv(ALPHA);
    return rho > g->rb ? h - inv(acos(CV_MIN(g->rb / rho, 1.0))) : h;
}

static void layout(const double* p, gear G[2]) {
    double m = p[P_M], lim = m * (p[P_Z1] + p[P_Z2]) / 2 * sin(ALPHA), he = 1.57 * m / p[P_FINE];
    for (int i = 0; i < 2; i++) {
        gear* g = &G[i];
        memset(g, 0, sizeof *g);
        g->z = (int)p[i ? P_Z2 : P_Z1]; g->m = m; g->r = m * g->z / 2; g->rb = g->r * cos(ALPHA);
        g->ra = CV_MAX(CV_MIN(g->r + m, sqrt(g->rb * g->rb + lim * lim)), g->r + 0.5 * m);   /* no tip digs into the other root */
        g->rf = g->r - 1.25 * m; g->rs = CV_MAX(g->rb, g->rf + 0.35 * m); g->ri = g->rf - 2.2 * m; g->rbo = 0.27 * g->rf;
        g->thin = 0.02 * m; g->pitch = 2 * PI / g->z; g->wid = p[P_WIDTH];
        g->cx = i ? m * (p[P_Z1] + p[P_Z2]) / 2 : 0;
        g->c0 = i ? PI + PI / g->z + 0.02 * m / g->r : 0;          /* the wheel: a gap at the pinion's tooth, the flanks touching */
        g->hs = half(g, g->rs);
        g->nt = (int)p[P_FINE];
        g->nvt = CV_MAX(3, (int)ceil((g->ra - g->rs) / he));
        g->nvb = CV_MAX(2, (int)ceil((g->rs - g->ri) / (1.7 * he)));
        g->nh = CV_MAX(2, (int)ceil((g->pitch / 2 - g->hs) * g->rs / he));
        g->nz = CV_MIN(CV_MAX(4, (int)ceil(g->wid / (1.6 * he))), 100);
        g->nc = CV_MAX(2, g->nt / 3);
        g->tw = CV_MAX(0.4 * g->wid, 1.5 * m);
        g->web = i && g->ri - g->rbo >= 5 * m && g->tw < 0.8 * g->wid;
        if (!g->web) g->tw = g->wid;
        g->rh = g->web ? g->rbo + 0.35 * (g->ri - g->rbo) : g->ri;
        int nzc = CV_MAX(3, g->nz / 2);
        g->nzw = g->web ? CV_MAX(2, (int)floor(nzc * g->tw / g->wid + 0.5)) : nzc;
        g->nzs = g->web ? CV_MAX(1, (nzc - g->nzw) / 2) : 0;
        g->nr1 = CV_MAX(2, (int)ceil((g->rh - g->rbo) / (2.2 * he)));
        g->nr2 = g->web ? CV_MAX(2, (int)ceil((g->ri - g->rh) / (2.2 * he))) : 0;
    }
}

static uint64_t rim_elems(const gear* g) { return (uint64_t)g->z * (uint64_t)g->nz * (uint64_t)(g->nt * (g->nvt + g->nvb) + 2 * g->nh * g->nvb); }
static uint64_t core_elems(const gear* g) {
    uint64_t n = (uint64_t)g->z * (uint64_t)g->nc;
    return n * (uint64_t)(g->nr1 * (g->nzw + 2 * g->nzs) + g->nr2 * g->nzw);
}
static uint64_t count(const double* p) {
    gear G[2];
    layout(p, G);
    return rim_elems(&G[0]) + rim_elems(&G[1]) + core_elems(&G[0]) + core_elems(&G[1]);
}

/* ---- the blocks ------------------------------------------------------------------ */

typedef struct { const gear* g; double c, r0, r1, z0, z1; int kind, k; } mctx;

static void put(const mctx* c, double rho, double a, double w, double x[3], float q[4], bool flank) {
    x[0] = c->g->cx + rho * cos(a); x[1] = rho * sin(a); x[2] = (w - 0.5) * c->g->wid;
    q[0] = flank; q[2] = (float)c->k;
}
static void m_tooth(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const mctx* c = ctx;
    double rho = c->g->rs + v * (c->g->ra - c->g->rs);
    put(c, rho, c->c + (2 * u - 1) * half(c->g, rho), w, x, q, u > 0.999999);
}
static void m_under(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const mctx* c = ctx;
    put(c, c->g->ri + v * (c->g->rs - c->g->ri), c->c + (2 * u - 1) * c->g->hs, w, x, q, false);
}
/* a half of the gap, kind -1 before the tooth, 1 after it; the bottom is a quarter ellipse (the fillet) */
static void m_gap(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const mctx* c = ctx;
    const gear* g = c->g;
    double W = g->pitch / 2 - g->hs, e = c->kind < 0 ? u : 1 - u;
    double a = c->kind < 0 ? c->c - g->pitch / 2 + u * W : c->c + g->hs + u * W;
    put(c, g->ri + v * (g->rs - g->ri) - v * v * (g->rs - g->rf) * sqrt(CV_MAX(1 - e * e, 0.0)), a, w, x, q, false);
}
static void m_ring(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const mctx* c = ctx;
    double rho = c->r0 + v * (c->r1 - c->r0), a = 2 * PI * u;
    x[0] = c->g->cx + rho * cos(a); x[1] = rho * sin(a); x[2] = c->z0 + w * (c->z1 - c->z0);
    (void)q;
}

static void bore_nodes(cv_sb* b, const char* name, const cv_sb_blk* k) {     /* thinned: the symbols of all would hide it */
    for (int l = 0; l <= k->nw; l += CV_MAX(k->nw / 2, 1))
        for (int i = 0; i < k->nu; i += CV_MAX(k->nu / 16, 1)) cv_sb_nset(b, name, cv_sb_at(k, i, 0, l));
}

static bool build(cv_sb* b) {
    const double* p = b->p;
    gear G[2];
    layout(p, G);
    uint64_t want = count(p);
    if (!cv_reserve(b->conn, (size_t)(want * 8)) || !cv_reserve(b->vxyz, (size_t)(want * 4))) { b->oom = true; return false; }
    static const char *rimn[2] = { "PINION", "WHEEL" }, *coren[2] = { "PINION_HUB", "WHEEL_WEB_HUB" };
    char nm[64], bore[64], out[64];
    for (int gi = 0; gi < 2; gi++) {
        const gear* g = &G[gi];
        uint32_t e0 = (uint32_t)b->etype.n;
        for (int k = 0; k < g->z; k++) {
            mctx c = { g, g->c0 + k * g->pitch, 0, 0, 0, 0, 0, k };
            cv_sb_blk t = cv_sb_block(b, g->nt, g->nvt, g->nz, m_tooth, &c, 1 + gi, 1, 1 + gi);
            cv_sb_blk u = cv_sb_block(b, g->nt, g->nvb, g->nz, m_under, &c, 1 + gi, 1, 1 + gi);
            c.kind = -1;
            cv_sb_blk l = cv_sb_block(b, g->nh, g->nvb, g->nz, m_gap, &c, 1 + gi, 1, 1 + gi);
            c.kind = 1;
            cv_sb_blk r = cv_sb_block(b, g->nh, g->nvb, g->nz, m_gap, &c, 1 + gi, 1, 1 + gi);
            snprintf(nm, sizeof nm, "%s_FLANK", rimn[gi]);
            cv_sb_surface(b, nm, &t, CV_SB_UMAX);
            snprintf(nm, sizeof nm, "%s_RIM_IN", rimn[gi]);
            cv_sb_surface(b, nm, &u, CV_SB_VMIN);
            cv_sb_surface(b, nm, &l, CV_SB_VMIN);
            cv_sb_surface(b, nm, &r, CV_SB_VMIN);
        }
        cv_sb_elset(b, rimn[gi], e0, (uint32_t)b->etype.n - e0);
        e0 = (uint32_t)b->etype.n;
        /* the core: z layers below, in and above the web; each a ring of blocks that closes on itself */
        int nth = g->z * g->nc;
        double zs[4] = { -g->wid / 2, -g->tw / 2, g->tw / 2, g->wid / 2 };
        snprintf(bore, sizeof bore, "%s_BORE", rimn[gi]);
        snprintf(out, sizeof out, "%s_CORE_OUT", rimn[gi]);
        for (int part = 0; part < 3; part++) {
            int nzl = part == 1 ? g->nzw : g->nzs;
            if (!nzl) continue;
            mctx c = { g, 0, g->rbo, g->rh, zs[part], zs[part + 1], 0, 0 };
            cv_sb_blk h = cv_sb_block(b, nth, g->nr1, nzl, m_ring, &c, 3 + gi, 1, 3 + gi);
            bore_nodes(b, bore, &h);
            if (!g->web && part == 1) cv_sb_surface(b, out, &h, CV_SB_VMAX);
            if (g->web && part == 1) {
                c.r0 = g->rh; c.r1 = g->ri;
                cv_sb_blk w = cv_sb_block(b, nth, g->nr2, nzl, m_ring, &c, 3 + gi, 1, 3 + gi);
                cv_sb_surface(b, out, &w, CV_SB_VMAX);
            }
        }
        cv_sb_elset(b, coren[gi], e0, (uint32_t)b->etype.n - e0);
    }
    if (b->oom || !cv_sb_weld(b, 0.002)) return false;
    uint32_t ref[4];
    for (int i = 0; i < 4; i++) ref[i] = cv_sb_node(b, G[i / 2].cx, 0, 0, NULL, 5 + i) + 1;   /* reference and rotation node of each bore */
    double turn = 2 * PI / G[0].z, torque = p[P_TORQUE] * p[P_Z2] / p[P_Z1] * 1000;
    int ni = (int)p[P_INCS];
    for (int s = 1; s <= ni; s++) {
        cv_sb_step(b, 1, s, (double)s / ni, 0);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
        cv_sb_field(b, "CONTACT", "COPEN CSLIP1 CSLIP2 CPRESS CSHEAR1 CSHEAR2");
    }
    cv_sb_deck(b, "*MATERIAL, NAME=STEEL\n*ELASTIC\n210000., 0.3\n*DENSITY\n7.85e-9\n"
                  "*SOLID SECTION, ELSET=PINION, MATERIAL=STEEL\n*SOLID SECTION, ELSET=PINION_HUB, MATERIAL=STEEL\n"
                  "*SOLID SECTION, ELSET=WHEEL, MATERIAL=STEEL\n*SOLID SECTION, ELSET=WHEEL_WEB_HUB, MATERIAL=STEEL\n"
                  "*TIE, NAME=PINION_TIE, POSITION TOLERANCE=0.05\nPINION_CORE_OUT, PINION_RIM_IN\n"
                  "*TIE, NAME=WHEEL_TIE, POSITION TOLERANCE=0.05\nWHEEL_CORE_OUT, WHEEL_RIM_IN\n"
                  "*SURFACE INTERACTION, NAME=FLANKS\n*SURFACE BEHAVIOR, PRESSURE-OVERCLOSURE=LINEAR\n1.e6\n*FRICTION\n0.08\n"
                  "*CONTACT PAIR, INTERACTION=FLANKS, TYPE=SURFACE TO SURFACE\nPINION_FLANK, WHEEL_FLANK\n"
                  "*RIGID BODY, NSET=PINION_BORE, REF NODE=%u, ROT NODE=%u\n*RIGID BODY, NSET=WHEEL_BORE, REF NODE=%u, ROT NODE=%u\n",
                  ref[0], ref[1], ref[2], ref[3]);
    cv_sb_deck(b, "*STEP, NLGEOM, INC=1000\n*STATIC\n%.4f, 1.\n*BOUNDARY\n%u, 1, 3\n%u, 1, 3\n%u, 1, 2\n%u, 3, 3, %.6f\n%u, 1, 2\n"
                  "*CLOAD\n%u, 3, %.1f\n*NODE FILE\nU\n*EL FILE\nS\n*CONTACT FILE\nCDIS, CSTR\n*END STEP\n",
                  1.0 / ni, ref[0], ref[2], ref[1], ref[1], turn, ref[3], ref[3], torque);
    return true;
}

/* ---- the results ----------------------------------------------------------------- */

typedef struct {
    gear   g[2];
    double f, ang[2], s0, pb, ss, se, e, r1s, r2s, fn, bh, ft[2];
} kin;

static void kin_init(const cv_sb* b, int step, kin* K) {
    const double* p = b->p;
    layout(p, K->g);
    const gear *a = &K->g[0], *c = &K->g[1];
    K->f = (step + 1.0) / p[P_INCS];
    K->ang[0] = a->pitch * K->f; K->ang[1] = -c->pitch * K->f;
    K->r1s = a->r * sin(ALPHA); K->r2s = c->r * sin(ALPHA);
    K->pb = PI * p[P_M] * cos(ALPHA);
    K->s0 = K->pb / 4 - a->thin * cos(ALPHA) / 2;            /* where the first pair touches at the start */
    K->ss = K->r2s - sqrt(c->ra * c->ra - c->rb * c->rb);    /* the wheel's tip meets the pinion's flank */
    K->se = sqrt(a->ra * a->ra - a->rb * a->rb) - K->r1s;    /* the pinion's tip leaves the wheel's flank */
    K->e = CV_MAX(K->se - K->ss - K->pb, 0.05 * K->pb);
    K->fn = p[P_TORQUE] * 1000 / (a->rb * a->wid);           /* N per mm of face width */
    K->bh = 0.5 * p[P_M];                                    /* wider than the Hertz strip: the mesh must catch it */
    K->ft[0] = p[P_TORQUE] * 1000 / a->r; K->ft[1] = K->ft[0];
}

static double wrap(double a) { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; }
static int wrapk(int k, int z) { k = ((k % z) + z) % z; return k > z / 2 ? k - z : k; }

/* where on the line of action tooth k of gear gi touches (past the window: no contact) */
static double tooth_s(const kin* K, int gi, int k) {
    return gi == 0 ? K->s0 + K->pb * (K->f + wrapk(k, K->g[0].z)) : K->s0 + K->pb * (K->f - wrapk(k + 1, K->g[1].z));
}
static double share(const kin* K, double s) {               /* its share of the load: 1 alone, handing over smoothly */
    if (s <= K->ss || s >= K->se) return 0;
    return cv_s_smooth(K->ss, K->ss + K->e, s) * (1 - cv_s_smooth(K->se - K->e, K->se, s));
}
static double hertz(const kin* K, double s, double w) {
    double r1 = CV_MAX(K->r1s + s, 3.0), r2 = CV_MAX(K->r2s - s, 3.0);
    return 0.8 * sqrt(w * K->fn * ESTAR / (PI * r1 * r2 / (r1 + r2)));
}

static void stress(const kin* K, int gi, int tag, const float* x, const float* q, double rho, double th0, float* o) {
    const gear* g = &K->g[gi];
    double m = g->m, th = th0 + K->ang[gi], c = cos(th), s = sin(th);
    /* torsion: the torque goes through the web (thin: higher) towards the teeth */
    double inweb = cv_s_smooth(g->rh, g->rh + m, rho) * (1 - cv_s_smooth(g->ri - m, g->ri, rho));
    double tau = K->ft[gi] * g->r / (2 * PI * rho * rho * (g->wid - (g->wid - g->tw) * inweb)) * (1 - cv_s_smooth(g->ri, g->rf, rho));
    o[0] += (float)(-2 * tau * c * s); o[1] += (float)(2 * tau * c * s); o[3] += (float)(tau * (c * c - s * s));
    if (tag <= 2) {                                          /* bending of the loaded teeth and of their neighbour's gap */
        int k = (int)(q[2] + 0.5);
        double a = wrap(th0 - (g->c0 + k * g->pitch)), sf = 4.9 - 0.02 * g->z, s2 = g->rs * sin(g->hs);
        for (int n = 0; n < 2; n++) {
            int kk = n ? k + (a > 0 ? 1 : -1) : k;
            double aa = n ? a - (a > 0 ? 1 : -1) * g->pitch : a, L = share(K, tooth_s(K, gi, kk));
            if (L < 1e-4) continue;
            double xt = rho * sin(aa), y = rho * cos(aa) - g->rf, ax = fabs(xt);
            double tl = ax < s2 ? xt / s2 : (xt > 0 ? 1 : -1) * exp(-pow((ax - s2) / (0.35 * m), 2));
            double d = y > 0 ? pow(CV_MAX(1 - y / (g->ra - g->rf), 0.0), 2) : exp(-pow(y / (1.4 * m), 2));
            double sb = sf * K->ft[gi] / (g->wid * m) * L * tl * d * (1 + 0.3 * exp(-pow(y / (0.5 * m), 2)));
            double ph = g->c0 + (k + (n ? (a > 0 ? 1 : -1) : 0)) * g->pitch + K->ang[gi], dir[3] = { cos(ph), sin(ph), 0 }, hoop[3] = { -dir[1], dir[0], 0 };
            cv_s_uniaxial(sb, dir, o);
            cv_s_uniaxial(0.25 * sb, hoop, o);
        }
    }
    /* the Hertz spots, one per pair in contact, fixed in space */
    double u = (K->s0 + K->pb * K->f - K->ss) / K->pb, sa = K->ss + K->pb * (u - floor(u));
    double X = g->cx + rho * c, Y = rho * s, edge = 1 - 0.2 * cv_s_smooth(0.75, 1, fabs(x[2]) / (g->wid / 2));
    static const double zd[3] = { 0, 0, 1 };
    for (int j = 0; j < 2; j++) {
        double sj = sa + j * K->pb, w = share(K, sj);
        if (w < 1e-4) continue;
        double nx = sin(ALPHA), ny = cos(ALPHA), dx = X - (K->r1s / sin(ALPHA) + sj * nx), dy = Y - sj * ny;
        double dn = dx * nx + dy * ny, dt = dx * ny - dy * nx, rr = (dn * dn + dt * dt) / (K->bh * K->bh);
        if (rr > 12) continue;
        double h = hertz(K, sj, w) * exp(-rr) * edge, nv[3] = { nx, ny, 0 }, tv[3] = { ny, -nx, 0 }, sh = 0.3 * h * dt / K->bh;
        cv_s_uniaxial(-h, nv, o); cv_s_uniaxial(-0.5 * h, tv, o); cv_s_uniaxial(-0.1 * h, zd, o);
        o[0] += (float)(2 * sh * nx * ny); o[1] -= (float)(2 * sh * nx * ny); o[3] += (float)(sh * (ny * ny - nx * nx));
    }
}

static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    kin K;
    kin_init(b, step, &K);
    for (uint32_t i = i0; i < i1; i++) {
        const float *x = b->xyz + 3 * (size_t)i, *q = b->q.a + 4 * (size_t)i;
        int tag = b->tag.a[i], gi = (tag - 1) & 1;
        if (tag > 4) { if (field < 2) memset(out + (field ? 6 : 3) * (size_t)i, 0, (field ? 6 : 3) * sizeof(float)); continue; }
        const gear* g = &K.g[gi];
        double dx = x[0] - g->cx, rho = sqrt(dx * dx + (double)x[1] * x[1]), th0 = atan2(x[1], dx), th = th0 + K.ang[gi];
        if (field == 0) {
            out[3 * (size_t)i] = (float)(g->cx + rho * cos(th) - x[0]);
            out[3 * (size_t)i + 1] = (float)(rho * sin(th) - x[1]);
            out[3 * (size_t)i + 2] = 0;
        } else if (field == 1) {
            float* o = out + 6 * (size_t)i;
            for (int c = 0; c < 6; c++) o[c] = 0;
            stress(&K, gi, tag, x, q, rho, th0, o);
        } else if (tag == 1 && q[0] > 0.5f) {                /* the pinion's driving flank */
            const gear* a = &K.g[0];
            int k = (int)(q[2] + 0.5);
            double sk = tooth_s(&K, 0, k);
            if (sk < K.ss - 0.5 * K.pb || sk > K.se + 0.5 * K.pb) continue;      /* far from the other gear: no contact node */
            double d = sqrt(CV_MAX(rho * rho - a->rb * a->rb, 0.0)) - K.r1s - sk;
            double r1 = CV_MAX(K.r1s + sk, 3.0), r2 = CV_MAX(K.r2s - sk, 3.0), cap = 0.3 * a->m, raw = 0.5 * (1 / r1 + 1 / r2) * d * d;
            double pr = hertz(&K, sk, share(&K, sk)) * exp(-d * d / (K.bh * K.bh)) * (1 - 0.2 * cv_s_smooth(0.75, 1, fabs(x[2]) / (a->wid / 2)));
            float* o = out + 6 * (size_t)i;
            o[0] = (float)(cap * tanh(raw / cap)); o[1] = o[2] = o[5] = 0; o[3] = (float)pr;
            o[4] = (float)(-0.08 * pr * tanh(sk / (0.2 * a->m)));
        }
    }
}

const cv_sample cv_sample_gears = {
    .id = "gears", .name = "Gear pair",
    .shows = "Two involute gears roll one tooth pitch: the contact spot, root bending and contact pressure travel with the teeth.",
    .par = {
        { "z1", "teeth, pinion", 17, 12, 30, 1, "Number of teeth of the small gear on the left" },
        { "z2", "teeth, wheel", 29, 17, 60, 1, "Number of teeth of the large gear on the right" },
        { "m", "module (mm)", 5, 2, 10, 0.5, "Tooth size: the pitch diameter is module times teeth" },
        { "width", "face width (mm)", 20, 8, 60, 1, "Length of the teeth along the axis" },
        { "fine", "mesh fineness (elements across a tooth)", 10, 5, 20, 1, "Size of the mesh: elements across the thickness of a tooth" },
        { "torque", "torque on the pinion (N m)", 600, 20, 1000, 1, "Sets the contact and root stress" },
        { "incs", "increments", 24, 6, 120, 1, "Frames of the rolling: one tooth pitch of the pinion" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "STRESS", .comp = "von Mises", .true_scale = true, .play = true,
};
