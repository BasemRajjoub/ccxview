/* sample_flange.c -- a bolted pipe flange joint, axis along Y: two pipes with welding-neck
   flanges, a thin gasket ring between and nb bolts with hexagonal heads and nuts.
   Three steps: 1 bolt preload, 2 internal pressure and end thrust, 3 hot fluid.

   Mesh: one bolt sector (angle 2 pi / nb, the bolt on its middle line) is a polar map of
   (r, angle, depth) in blocks: a clean O-grid of four blocks round the bolt hole (a polar
   rectangle with a circle cut out), two side blocks, the inner column (bore to the hub, which
   goes on as the tapering hub and the pipe) and the outer rim. The sector is stacked in Y,
   copied round and welded; the upper half is the lower one mirrored. The bolt is a square
   core in an O-grid of round and hexagonal rings, its head and nut one body with the shank.
   Parts that touch (flanges, gasket, bolts) are separate and in contact.

   The results are closed-form: Lame hoop and axial stress in the pipe, the flange's bending
   moment from the bolts (largest on the back face at the hub, decaying along the pipe with
   sqrt(r t)), the pressure cone under each head, the bolt's tension with bending and a thread
   root peak, the gasket's pressure with its inner edge opening under pressure.
   q[0]: 1 on a gasket face, 2 on the bearing face of a head or nut (contact nodes).
   Tags: 1 lower body, 2 upper body, 3 gasket, 4 bolts, 5 reference nodes. */
#include "sample.h"
#include <math.h>

enum { P_NB, P_BORE, P_WALL, P_THICK, P_PRESS, P_PRELOAD, P_FINE, P_INCS };
#define PI 3.14159265358979323846
#define NQB 6                                   /* elements along a side of a bolt's core: hex corners fall on nodes */
#define EG  1000.0                              /* gasket modulus, MPa */
#define ALP 1.2e-5

typedef struct {
    int    nb, nl, nq, nth, nri, nro, nrg, nzf, nzh, nzp, nyh, nys, nyn;
    double ri, ro, r0, r1, rfl, rbc, R1, Rh, thc, d, rs, af, tf, tg, Lh, Lp, hh, hn, F0, p;
} geo;

static void geometry(const double* p, geo* g) {
    double wall = p[P_WALL], tf = p[P_THICK];
    g->nb = (int)p[P_NB]; g->tf = tf; g->p = p[P_PRESS]; g->F0 = p[P_PRELOAD] * 1000;
    g->d = CV_MIN(CV_MAX(floor(1.1 * sqrt(4 * g->F0 / (PI * 400)) + 0.5), 6.0), 30.0);
    g->rs = g->d / 2; g->af = 1.6 * g->d; g->Rh = g->d / 2 + 1; g->tg = 3;
    g->ri = p[P_BORE] / 2; g->ro = g->ri + wall;
    double ac = g->af / cos(PI / 6), rhub = g->ro + 0.3 * wall + 0.25 * tf;
    g->rbc = CV_MAX(rhub + 1.9 * g->Rh, g->nb * (ac + 4) / (2 * PI));
    g->R1 = CV_MIN(1.9 * g->Rh, 0.9 * PI * g->rbc / g->nb);
    g->r0 = g->rbc - g->R1; g->r1 = g->rbc + g->R1; g->rfl = g->r1 + 0.5 * g->d + 2;
    g->thc = g->R1 / g->rbc;
    g->Lh = 1.4 * tf; g->Lp = 3.2 * sqrt(g->ri * wall) + 10;
    g->hh = 0.65 * g->d; g->hn = 0.8 * g->d;
    double he = CV_MAX(tf / p[P_FINE], (g->rfl - g->ri) / 48);
    g->nri = CV_MAX(4, (int)ceil((g->r0 - g->ri) / he));
    g->nq = CV_MAX(4, (int)ceil(2 * g->R1 / he));
    g->nrg = CV_MAX(2, (int)ceil((g->R1 - g->Rh) / he));
    g->nro = CV_MAX(2, (int)ceil((g->rfl - g->r1) / he));
    g->nl = CV_MAX(1, (int)ceil((PI / g->nb - g->thc) * g->rbc / he));
    g->nth = 2 * g->nl + g->nq;
    g->nzf = (int)p[P_FINE]; g->nzh = CV_MAX(3, (int)ceil(g->Lh / he)); g->nzp = CV_MAX(3, (int)ceil(g->Lp / (1.6 * he)));
    g->nyh = CV_MAX(3, (int)ceil(g->hh / (0.7 * he))); g->nyn = CV_MAX(3, (int)ceil(g->hn / (0.7 * he)));
    g->nys = CV_MAX(3, (int)ceil((tf + g->tg / 2) / (0.9 * he)));
}

static uint64_t count(const double* p) {
    geo g;
    geometry(p, &g);
    uint64_t col = (uint64_t)g.nri * (uint64_t)g.nth;
    uint64_t body = (uint64_t)g.nzf * (col + (uint64_t)(g.nro * g.nth + 2 * g.nl * g.nq + 4 * g.nq * g.nrg)) + (uint64_t)(g.nzh + g.nzp) * col;
    uint64_t bolt = (uint64_t)(g.nyh + g.nyn) * (NQB * NQB + 4 * NQB * 5) + (uint64_t)(2 * g.nys) * (NQB * NQB + 4 * NQB * 3);
    return (uint64_t)g.nb * (2 * body + 2 * col + bolt);
}

/* ---- the blocks ------------------------------------------------------------------- */

typedef struct { const geo* g; double phi, a0, a1, r0, r1, z0, z1, y0, y1; int sy, side, kind, bear; } bctx;
enum { K_POLAR, K_HUB, K_FULL, K_HOLE, K_CORE, K_RING1, K_RING2 };

static double ang(const geo* g, double j) {         /* the sector's angular nodes: the polar rectangle round the hole has its own */
    double th = PI / g->nb;
    if (j <= g->nl) return -th + (th - g->thc) * j / g->nl;
    if (j <= g->nl + g->nq) return -g->thc + 2 * g->thc * (j - g->nl) / g->nq;
    return g->thc + (th - g->thc) * (j - g->nl - g->nq) / g->nl;
}
static double hubr(const geo* g, double zp) {         /* the hub's outer radius at depth zp from the mating plane */
    double s = 1 - (zp - g->tf) / g->Lh;
    return g->ro + (g->r0 - g->ro) * 0.5 * (s * s + s * s * s);
}
static void polar(const bctx* c, double r, double a, double x[3]) { x[0] = r * cos(c->phi + a); x[2] = r * sin(c->phi + a); }

static void m_polar(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const bctx* c = ctx;
    double a = c->kind == K_POLAR ? c->a0 + u * (c->a1 - c->a0) : ang(c->g, floor(u * c->g->nth + 0.5));
    double zp = c->z0 + w * (c->z1 - c->z0), r1 = c->kind == K_HUB ? hubr(c->g, zp - c->g->tg / 2) : c->r1;
    polar(c, c->r0 + v * (r1 - c->r0), a, x);
    x[1] = c->sy * zp;
    q[0] = c->bear && (w == 0 || w == 1);
}
static void m_hole(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const bctx* c = ctx;
    const geo* g = c->g;
    double lo = g->r0, hi = g->r1, t = g->thc, o[3], h[3], s = c->side;
    double ro = s == 0 ? lo : s == 1 ? lo + (hi - lo) * u : s == 2 ? hi : hi - (hi - lo) * u;
    double ao = s == 0 ? -t + 2 * t * u : s == 1 ? t : s == 2 ? t - 2 * t * u : -t;
    double ph = (225 - 90 * (s + u)) * PI / 180;
    polar(c, ro, ao, o);
    double hx = g->rbc + g->Rh * cos(ph), hz = g->Rh * sin(ph);
    polar(c, sqrt(hx * hx + hz * hz), atan2(hz, hx), h);                                      /* the hole's point */
    x[0] = (1 - v) * h[0] + v * o[0]; x[2] = (1 - v) * h[2] + v * o[2];
    x[1] = c->sy * (c->z0 + w * (c->z1 - c->z0));
    (void)q;
}
static double hexr(const geo* g, double ph) {
    double k = fmod(ph * 180 / PI + 30 + 720, 60) - 30;
    return g->af / 2 / cos(k * PI / 180);
}
/* the bolt: x, z in the plane through its axis, as an O-grid; ring1 reaches the shank's circle, ring2 the hexagon */
static void m_bolt(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const bctx* c = ctx;
    const geo* g = c->g;
    double cs = 0.45 * g->rs, px, pz;
    if (c->kind == K_CORE) { px = cs * (2 * u - 1); pz = cs * (2 * v - 1); }
    else {
        double ph = (c->side * 90 + (u - 0.5) * 90) * PI / 180, ca = cos(c->side * PI / 2), sa = sin(c->side * PI / 2);
        double ix = cs, iz = cs * (2 * u - 1), ox, oz, rr;
        if (c->kind == K_RING1) rr = g->rs; else { ix = g->rs * cos(ph); iz = g->rs * sin(ph); rr = hexr(g, ph); }
        if (c->kind == K_RING1) { double t = ix; ix = t * ca - iz * sa; iz = t * sa + iz * ca; }
        ox = rr * cos(ph); oz = rr * sin(ph);
        px = (1 - v) * ix + v * ox; pz = (1 - v) * iz + v * oz;
    }
    x[0] = g->rbc * cos(c->phi) + px * cos(c->phi) - pz * sin(c->phi);
    x[2] = g->rbc * sin(c->phi) + px * sin(c->phi) + pz * cos(c->phi);
    x[1] = c->y0 + w * (c->y1 - c->y0);
    q[0] = c->kind == K_RING2 && ((c->bear > 0 && w == 1) || (c->bear < 0 && w == 0)) ? 2 : 0;
}

static bool build(cv_sb* b) {
    const double* p = b->p;
    geo G;
    geometry(p, &G);
    const geo* g = &G;
    uint64_t want = count(p);
    if (!cv_reserve(b->conn, (size_t)(want * 8)) || !cv_reserve(b->vxyz, (size_t)(want * 4))) { b->oom = true; return false; }
    double zf = g->tg / 2 + g->tf, zh = zf + g->Lh, ze = zh + g->Lp, pit = 2 * PI / g->nb;
    static const char *bodyn[2] = { "FLANGE_LOWER", "FLANGE_UPPER" };
    char nm[64];
    uint32_t e0;
    for (int sd = 0; sd < 2; sd++) {
        e0 = (uint32_t)b->etype.n;
        for (int i = 0; i < g->nb; i++) {
            bctx c = { g, i * pit, 0, 0, g->ri, 0, 0, 0, 0, 0, sd ? 1 : -1, 0, K_FULL, 0 };
            c.r1 = g->ro; c.z0 = zh; c.z1 = ze;                                          /* pipe */
            cv_sb_blk pipe = cv_sb_block(b, g->nth, g->nri, g->nzp, m_polar, &c, 1 + sd, 1, 1 + sd);
            c.kind = K_HUB; c.z0 = zf; c.z1 = zh;                                        /* hub */
            cv_sb_blk hub = cv_sb_block(b, g->nth, g->nri, g->nzh, m_polar, &c, 1 + sd, 1, 1 + sd);
            c.kind = K_FULL; c.r1 = g->r0; c.z0 = g->tg / 2; c.z1 = zf;                  /* flange: the inner column ... */
            cv_sb_blk in = cv_sb_block(b, g->nth, g->nri, g->nzf, m_polar, &c, 1 + sd, 1, 1 + sd);
            cv_sb_blk bk[7];
            c.kind = K_FULL; c.r0 = g->r1; c.r1 = g->rfl;                                /* ... the rim ... */
            bk[0] = cv_sb_block(b, g->nth, g->nro, g->nzf, m_polar, &c, 1 + sd, 1, 1 + sd);
            c.kind = K_POLAR; c.r0 = g->r0; c.r1 = g->r1;                                /* ... the sides ... */
            c.a0 = -PI / g->nb; c.a1 = -g->thc;
            bk[1] = cv_sb_block(b, g->nl, g->nq, g->nzf, m_polar, &c, 1 + sd, 1, 1 + sd);
            c.a0 = g->thc; c.a1 = PI / g->nb;
            bk[2] = cv_sb_block(b, g->nl, g->nq, g->nzf, m_polar, &c, 1 + sd, 1, 1 + sd);
            c.kind = K_HOLE;                                                             /* ... and round the hole */
            for (int s = 0; s < 4; s++) { c.side = s; bk[3 + s] = cv_sb_block(b, g->nq, g->nrg, g->nzf, m_hole, &c, 1 + sd, 1, 1 + sd); }
            cv_sb_surface(b, "BORE", &pipe, CV_SB_VMIN); cv_sb_surface(b, "BORE", &hub, CV_SB_VMIN); cv_sb_surface(b, "BORE", &in, CV_SB_VMIN);
            if (sd) cv_sb_surface(b, "UPEND", &pipe, CV_SB_WMAX);
            else for (int l = 0; l <= pipe.nw; l += pipe.nw) for (int j = 0; j < pipe.nu; j += CV_MAX(pipe.nu / 2, 1)) {
                for (int r = 0; r <= pipe.nv; r += CV_MAX(pipe.nv / 2, 1)) if (l) cv_sb_nset(b, "FIXED", cv_sb_at(&pipe, j, r, l));
                if (!l) cv_sb_nset(b, "HOT", cv_sb_at(&pipe, j, 0, l));
            }
            snprintf(nm, sizeof nm, "%s_FACE", sd ? "UPPER" : "LOWER");
            cv_sb_surface(b, nm, &in, CV_SB_WMIN);
            snprintf(nm, sizeof nm, "%s_BACK", sd ? "UPPER" : "LOWER");
            for (int k = 0; k < 7; k++) cv_sb_surface(b, nm, &bk[k], CV_SB_WMAX);
        }
        cv_sb_elset(b, bodyn[sd], e0, (uint32_t)b->etype.n - e0);
    }
    e0 = (uint32_t)b->etype.n;
    for (int i = 0; i < g->nb; i++) {                                                    /* the gasket, between the hub radii */
        bctx c = { g, i * pit, 0, 0, g->ri, g->r0, -g->tg / 2, g->tg / 2, 0, 0, 1, 0, K_FULL, 1 };
        cv_sb_blk gk = cv_sb_block(b, g->nth, g->nri, 2, m_polar, &c, 3, 2, 3);
        cv_sb_surface(b, "GASKET_BOT", &gk, CV_SB_WMIN); cv_sb_surface(b, "GASKET_TOP", &gk, CV_SB_WMAX);
        cv_sb_surface(b, "BORE", &gk, CV_SB_VMIN);
    }
    cv_sb_elset(b, "GASKET", e0, (uint32_t)b->etype.n - e0);
    e0 = (uint32_t)b->etype.n;
    /* the bolts, bottom to top: head, shank below and above the gasket plane, nut; the cut for the preload is at y = 0 */
    double yv[5] = { -zf - g->hh, -zf, 0, zf, zf + g->hn };
    int ny[4] = { g->nyh, g->nys, g->nys, g->nyn };
    for (int i = 0; i < g->nb; i++) {
        for (int sl = 0; sl < 4; sl++) {
            bctx c = { g, i * pit, 0, 0, 0, 0, 0, 0, yv[sl], yv[sl + 1], 1, 0, K_CORE, sl == 0 ? 1 : sl == 3 ? -1 : 0 };
            for (int part = 0; part < (sl == 0 || sl == 3 ? 3 : 2); part++) {
                for (int s = 0; s < (part ? 4 : 1); s++) {
                    c.kind = part == 0 ? K_CORE : part == 1 ? K_RING1 : K_RING2; c.side = s;
                    cv_sb_blk k = cv_sb_block(b, NQB, part == 0 ? NQB : part == 1 ? 3 : 2, ny[sl], m_bolt, &c, 4, 1, 4);
                    if (sl == 2 && part < 2) { snprintf(nm, sizeof nm, "CUT_%d", i + 1); cv_sb_surface(b, nm, &k, CV_SB_WMIN); }
                    if (part == 2) cv_sb_surface(b, sl == 0 ? "HEADS" : "NUTS", &k, sl == 0 ? CV_SB_WMAX : CV_SB_WMIN);
                }
            }
        }
    }
    cv_sb_elset(b, "BOLTS", e0, (uint32_t)b->etype.n - e0);
    if (b->oom || !cv_sb_weld(b, 0.002)) return false;
    int ni = (int)p[P_INCS];
    for (int st = 1; st <= 3; st++)
        for (int s = 1; s <= ni; s++) {
            cv_sb_step(b, st, s, (double)s / ni, 0);
            cv_sb_field(b, "DISP", "D1 D2 D3");
            cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
            cv_sb_field(b, "NDTEMP", "T");
            cv_sb_field(b, "CONTACT", "COPEN CSLIP1 CSLIP2 CPRESS CSHEAR1 CSHEAR2");
        }
    cv_sb_deck(b, "*MATERIAL, NAME=STEEL\n*ELASTIC\n210000., 0.3\n*DENSITY\n7.85e-9\n*EXPANSION\n1.2e-5\n"
                  "*MATERIAL, NAME=GASKET\n*ELASTIC\n1000., 0.3\n*DENSITY\n2.e-9\n*EXPANSION\n1.2e-5\n"
                  "*SOLID SECTION, ELSET=FLANGE_LOWER, MATERIAL=STEEL\n*SOLID SECTION, ELSET=FLANGE_UPPER, MATERIAL=STEEL\n"
                  "*SOLID SECTION, ELSET=GASKET, MATERIAL=GASKET\n*SOLID SECTION, ELSET=BOLTS, MATERIAL=STEEL\n"
                  "*SURFACE INTERACTION, NAME=SEAT\n*SURFACE BEHAVIOR, PRESSURE-OVERCLOSURE=LINEAR\n1.e5\n*FRICTION\n0.15\n"
                  "*CONTACT PAIR, INTERACTION=SEAT, TYPE=SURFACE TO SURFACE\nGASKET_BOT, LOWER_FACE\n"
                  "*CONTACT PAIR, INTERACTION=SEAT, TYPE=SURFACE TO SURFACE\nGASKET_TOP, UPPER_FACE\n"
                  "*CONTACT PAIR, INTERACTION=SEAT, TYPE=SURFACE TO SURFACE\nHEADS, LOWER_BACK\n"
                  "*CONTACT PAIR, INTERACTION=SEAT, TYPE=SURFACE TO SURFACE\nNUTS, UPPER_BACK\n"
                  "*INITIAL CONDITIONS, TYPE=TEMPERATURE\nHOT, 20.\n");
    uint32_t* ref = malloc((size_t)g->nb * sizeof *ref);
    if (!ref) { b->oom = true; return false; }
    for (int i = 0; i < g->nb; i++) {
        ref[i] = cv_sb_node(b, g->rbc * cos(i * pit), 0, g->rbc * sin(i * pit), NULL, 5) + 1;       /* the bolt's pre-tension node */
        cv_sb_deck(b, "*PRE-TENSION SECTION, SURFACE=CUT_%d, NODE=%u\n0., 1., 0.\n", i + 1, ref[i]);
    }
    double thrust = g->p * g->ri * g->ri / (g->ro * g->ro - g->ri * g->ri);        /* the end load as a pull on the pipe's end face */
    cv_sb_deck(b, "*STEP, NLGEOM, INC=100\n*STATIC\n%.4f, 1.\n*BOUNDARY\nFIXED, 1, 3\n*CLOAD\n", 1.0 / ni);
    for (int i = 0; i < g->nb; i++) cv_sb_deck(b, "%u, 1, %.1f\n", ref[i], g->F0);
    cv_sb_deck(b, "*NODE FILE\nU, NT\n*EL FILE\nS\n*CONTACT FILE\nCDIS, CSTR\n*END STEP\n"
                  "*STEP, NLGEOM, INC=100\n*STATIC\n%.4f, 1.\n*BOUNDARY\nFIXED, 1, 3\n", 1.0 / ni);
    for (int i = 0; i < g->nb; i++) cv_sb_deck(b, "%u, 1, 1\n", ref[i]);
    cv_sb_deck(b, "*DSLOAD\nBORE, P, %.3f\nUPEND, P, %.3f\n*NODE FILE\nU, NT\n*EL FILE\nS\n*CONTACT FILE\nCDIS, CSTR\n*END STEP\n"
                  "*STEP, NLGEOM, INC=100\n*STATIC\n%.4f, 1.\n*BOUNDARY\nFIXED, 1, 3\n", g->p, -thrust, 1.0 / ni);
    for (int i = 0; i < g->nb; i++) cv_sb_deck(b, "%u, 1, 1\n", ref[i]);
    cv_sb_deck(b, "*DSLOAD\nBORE, P, %.3f\nUPEND, P, %.3f\n*TEMPERATURE\nHOT, 150.\n*NODE FILE\nU, NT\n*EL FILE\nS\n*CONTACT FILE\nCDIS, CSTR\n*END STEP\n",
               g->p, -thrust);
    free(ref);
    return true;
}

/* ---- the results ---------------------------------------------------------------- */

typedef struct { geo g; double l1, l2, l3, F, Q, kap, sfb, th, clos; } state;

static void state_init(const cv_sb* b, int step, state* s) {
    geometry(b->p, &s->g);
    const geo* g = &s->g;
    int ni = (int)b->p[P_INCS], st = step / ni;
    double t = (step % ni + 1.0) / ni;
    s->l1 = st == 0 ? t : 1; s->l2 = st == 0 ? 0 : st == 1 ? t : 1; s->l3 = st < 2 ? 0 : t;
    double dFp = 0.3 * g->p * PI * g->r0 * g->r0 / g->nb, gm = (g->ri + g->r0) / 2;
    s->F = g->F0 * s->l1 + dFp * s->l2 + 0.05 * g->F0 * s->l3;
    s->Q = CV_MAX(g->nb * s->F - s->l2 * g->p * PI * gm * gm, 0.0) / (PI * (g->r0 * g->r0 - g->ri * g->ri));    /* the gasket's mean pressure: bolts less the end thrust */
    s->kap = 0.45 + 0.9 * s->l2;
    s->sfb = 0.55 * 6 * g->nb * s->F * (g->rbc - gm) / (2 * PI * g->r0 * g->tf * g->tf);
    s->th = 1.5e-3 * s->F / g->F0;                                      /* the flange's rotation, rad */
    s->clos = g->tg * s->Q / EG;
}
static double gasket_p(const state* s, double r, double psi) {  /* may be negative: the edge opens; higher by the bolts */
    double xi = (r - s->g.ri) / (s->g.r0 - s->g.ri);
    return s->Q * (1 + s->kap * (2 * xi - 1)) * (1 + 0.25 * xi * cos(s->g.nb * psi));
}
static double temp(const state* s, int tag, double r) {
    const geo* g = &s->g;
    double rr = tag == 4 ? g->rbc : r;
    return 20 + s->l3 * 130 * exp(-CV_MAX(rr - g->ri, 0.0) / (0.9 * (g->rfl - g->ri)));
}
static void bolt_frame(const geo* g, double r, double psi, double* dr, double* dt, double* pb) {   /* offset from the nearest bolt's axis */
    double pit = 2 * PI / g->nb;
    *pb = floor(psi / pit + 0.5) * pit;
    *dr = r * cos(psi - *pb) - g->rbc; *dt = r * sin(psi - *pb);
}
static void cyl(float* o, double psi, double sr, double st, double sy, double sry) {   /* radial, hoop, axial, radial-axial to the global tensor */
    double er[3] = { cos(psi), 0, sin(psi) }, et[3] = { -sin(psi), 0, cos(psi) }, ey[3] = { 0, 1, 0 };
    cv_s_uniaxial(sr, er, o); cv_s_uniaxial(st, et, o); cv_s_uniaxial(sy, ey, o);
    o[3] += (float)(sry * er[0]); o[4] += (float)(sry * er[2]);
}

static void body_stress(const state* s, double r, double psi, double y, double T, float* o) {
    const geo* g = &s->g;
    double zp = fabs(y) - g->tg / 2, tf = g->tf, wall = g->ro - g->ri, sr = 0, st = 0, sy = 0;
    double ro = zp <= tf ? g->r0 : zp < tf + g->Lh ? hubr(g, zp) : g->ro;
    double k = g->p * s->l2 * g->ri * g->ri / (ro * ro - g->ri * g->ri), rr = CV_MIN(r, ro), fo = exp(-pow(CV_MAX(r - ro, 0.0) / (0.3 * tf), 2));
    sr += k * (1 - ro * ro / (rr * rr)) * fo; st += k * (1 + ro * ro / (rr * rr)) * fo; sy += k * fo;           /* Lame, closed ends */
    double kb = 1 + 0.7 * exp(-((r - g->r0) * (r - g->r0) + (zp - tf) * (zp - tf)) / pow(0.35 * tf, 2));      /* the hub's junction */
    double chi = CV_MAX(-1.0, CV_MIN(1.0, (2 * r - g->ri - ro) / (ro - g->ri)));
    if (zp <= tf) {
        double eta = 2 * zp / tf - 1, gr = r < g->r0 ? cv_s_smooth(g->ri + wall, g->r0, r) : 1 - cv_s_smooth(g->r0, g->rfl, r);
        double sf = s->sfb * (1 + 0.15 * cos(g->nb * psi));       /* the bolts' moment is stronger by each bolt */
        sr += sf * eta * gr * kb; st += 0.3 * sf * eta * gr;
        if (r < g->r0) sy += 0.9 * s->sfb * chi;
        double db, dt, pb;
        bolt_frame(g, r, psi, &db, &dt, &pb);
        db = sqrt(db * db + dt * dt);                          /* the pressure cone under the head or nut, 40 degrees */
        double rc = 0.86 * g->d + 0.7 * (tf - zp), pc = -s->F / (PI * (rc * rc - g->Rh * g->Rh));
        pc *= cv_s_smooth(g->Rh, g->Rh + 1.5, db) * (1 - cv_s_smooth(rc - 2, rc + 1, db));
        sy += pc; sr += 0.25 * pc; st += 0.25 * pc;
    } else {
        double x = zp - tf, be = 1.285 / sqrt((g->ri + g->ro) / 2 * wall);
        sy += 0.9 * s->sfb * chi * exp(-be * x) * cos(be * x);
    }
    double dT = (T - 20) - 0.6 * 130 * s->l3;
    st -= 1.26 * dT; sy -= 0.76 * dT;
    cyl(o, psi, sr, st, sy, 0);
}

static void bolt_stress(const state* s, double r, double psi, double y, float* o) {
    const geo* g = &s->g;
    double dr, dt, pb, zf = g->tg / 2 + g->tf;
    bolt_frame(g, r, psi, &dr, &dt, &pb);
    double rb = sqrt(dr * dr + dt * dt), ax = s->F / (PI * g->rs * g->rs), ya = fabs(y);
    double core = 1 - cv_s_smooth(g->rs * 0.95, g->rs * 1.1, rb);
    double pbear = s->F / (0.866 * g->af * g->af - PI * g->Rh * g->Rh);
    double sy;
    if (ya <= zf) {
        double sp = (y + zf) / (2 * zf), bend = 0.2 * ax * (dr / g->rs) * (1 - 2 * sp);
        sy = ax + bend;
    } else {
        double h = ya - zf, len = y < 0 ? g->hh : g->hn, ez = cv_s_smooth(0, len, h);
        double peak = y > 0 ? 1 + 0.8 * exp(-h / (0.25 * g->d)) * cv_s_smooth(g->rs * 0.6, g->rs, rb) : 1;    /* thread root under the nut */
        sy = (core * ax * peak - (1 - core) * pbear) * (1 - ez);
    }
    double ey[3] = { 0, 1, 0 };
    cv_s_uniaxial(sy, ey, o);
    double er[3] = { cos(pb), 0, sin(pb) };
    cv_s_uniaxial(-0.15 * sy * (1 - core), er, o);
}

/* axial displacement of a flange: its rotation about the gasket circle, fading along the hub, and the gasket's closure */
static double ring_dy(const state* s, double r, double y) {
    const geo* g = &s->g;
    double rot = s->th * CV_MAX(r - g->r0, 0.0) * (1 - cv_s_smooth(0, g->tf + 0.6 * g->Lh, fabs(y) - g->tg / 2));
    return y < 0 ? rot : -s->clos - rot;
}

static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    state s;
    state_init(b, step, &s);
    const geo* g = &s.g;
    for (uint32_t i = i0; i < i1; i++) {
        const float *x = b->xyz + 3 * (size_t)i, *q = b->q.a + 4 * (size_t)i;
        int tag = b->tag.a[i];
        int nc = field == 0 ? 3 : field == 1 ? 6 : field == 2 ? 1 : 6;
        float* o = out + (size_t)nc * i;
        if (tag > 4) { if (field < 3) memset(o, 0, (size_t)nc * sizeof *o); continue; }
        double r = sqrt((double)x[0] * x[0] + (double)x[2] * x[2]), psi = atan2(x[2], x[0]), y = x[1], T = temp(&s, tag, r);
        if (field == 2) { o[0] = (float)T; continue; }
        if (field == 1) {
            for (int c = 0; c < 6; c++) o[c] = 0;
            if (tag == 4) bolt_stress(&s, r, psi, y, o);
            else if (tag == 3) {
                double pg = CV_MAX(gasket_p(&s, r, psi), 0.0);
                cyl(o, psi, -0.3 * pg - s.l2 * g->p * exp(-10 * (r - g->ri) / (g->r0 - g->ri)), -0.3 * pg, -pg, 0);
            } else body_stress(&s, r, psi, y, T, o);
        } else if (field == 0) {
            double tb = temp(&s, 1, r), dy, dr = ALP * (tb - 20) * r;       /* bolts move with the flange round them */
            if (tag == 4) {                                  /* head and nut stay on their seats, the shank goes between */
                double zf = g->tg / 2 + g->tf, sp = (CV_MAX(-zf, CV_MIN(zf, y)) + zf) / (2 * zf);
                dy = (1 - sp) * ring_dy(&s, r, -zf) + sp * ring_dy(&s, r, zf);
            } else if (tag == 3) dy = -s.clos * (y + g->tg / 2) / g->tg;     /* the gasket's bottom stays with the lower face, its top goes down */
            else dy = ring_dy(&s, r, y);
            double ye = g->tg / 2 + g->tf + g->Lh + g->Lp;
            dy += ALP * (tb - 20) * (y + ye);
            o[0] = (float)(dr * cos(psi)); o[1] = (float)dy; o[2] = (float)(dr * sin(psi));
        } else if (q[0] > 0) {
            double cp, co;
            if (q[0] < 1.5f) { double pg = gasket_p(&s, r, psi); cp = CV_MAX(pg, 0.0); co = CV_MAX(-pg, 0.0) / (EG / g->tg); }
            else {
                double dr, dt, pb;
                bolt_frame(g, r, psi, &dr, &dt, &pb);
                double db = sqrt(dr * dr + dt * dt), pbear = s.F / (0.866 * g->af * g->af - PI * g->Rh * g->Rh);
                cp = pbear * (1 + 0.35 * dr / (0.86 * g->d)) * cv_s_smooth(g->Rh, g->Rh + 1.5, db);
                co = 0.3 * (1 - cv_s_smooth(g->Rh - 2, g->Rh, db));
            }
            o[0] = (float)co; o[1] = o[2] = o[5] = 0; o[3] = (float)cp; o[4] = (float)(0.15 * cp);
        }
    }
}

const cv_sample cv_sample_flange = {
    .id = "flange", .name = "Bolted flange",
    .shows = "A pipe flange with bolts, gasket and contact: preload, internal pressure, hot fluid; use the clip plane to look inside.",
    .par = {
        { "nb", "bolts", 8, 4, 24, 1, "Number of bolts round the flange" },
        { "bore", "pipe inner diameter (mm)", 100, 40, 300, 1, "Bore of the pipe" },
        { "wall", "pipe wall (mm)", 8, 3, 20, 0.5, "Thickness of the pipe wall" },
        { "thick", "flange thickness (mm)", 24, 10, 60, 1, "Thickness of the flange ring" },
        { "press", "internal pressure (MPa)", 16, 1, 25, 0.5, "Pressure of the fluid in the second step" },
        { "preload", "bolt preload (kN)", 60, 10, 300, 1, "Tightening force of each bolt: sets the bolt size" },
        { "fine", "mesh fineness (elements through the flange)", 8, 4, 12, 1, "Size of the mesh" },
        { "incs", "increments per step", 5, 2, 20, 1, "Frames of each of the three steps" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "STRESS", .comp = "von Mises", .true_scale = true, .play = false,
};
