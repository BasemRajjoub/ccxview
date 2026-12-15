/* sample_bridge.c -- a cable-stayed bridge with a truck driving over it, end to end.

   Geometry (X along the bridge, Y up, Z across, the road surface at y = 0, the middle of the main
   span at x = 0): a concrete slab (Hex8) on two steel I girders (quad4 shells: web and bottom flange)
   and cross beams under every cable; two H shaped pylons (Hex8, tapered, with a cap and a pier
   beam) standing on the ground beside the deck; side spans ending on abutments; fans of cables
   (beam2 chains) from deck edge to pylon; the truck, a part of its own (chassis, box, cab and
   round wheels of Hex8), moving over the road as a rigid body.

   Fields: no solver. The deck deflection is the influence line of the loads of the truck's three
   axles on a girder over three spans (Green's functions of one span, uplift in the neighbours with
   the same slope at the supports), exaggerated to span / 150. Girder and slab stress come from
   its curvature plus a dead load state, cables follow their ends linearly and carry more where the
   deck sags, the pylons lean toward the loaded span, the truck follows the deflected road with
   its pitch. Under each wheel the slab has a local pressure spot. q: cables hold (position along
   the cable 0 deck .. 1 pylon, the deck anchor's x, the pylon anchor's height, which pylon). */
#include "sample.h"
#include <math.h>

enum { P_SPAN, P_WIDTH, P_PYLON, P_CABLES, P_TRUCK, P_GIRDER, P_FINE, P_INCS };
enum { T_SLAB = 1, T_GIRDER, T_PYLON, T_ABUT, T_CABLE, T_TRUCK };      /* tag and group */
#define PI    3.141592653589793
#define SLAB  250.0              /* slab thickness, mm */
#define SEG   8                  /* beam elements per cable */
#define EC    33000.0
#define ES    210000.0
#define SPEED 16667.0            /* mm/s: 60 km/h */
#define WHEELR 520.0
#define WHEELW 320.0

typedef struct {
    double S, B, hp, Hp, Dg, zg, zin, h, ds, dm, a, lend, A0, tw, yna, wx0, wz0, ht, dy;
    int nc, nzs, nyw, ncz, nxl, nyl, nzl, nxa, nya, nza, nzc, njt, njp;
} geo;

static void geom(const double* p, geo* g) {
    double fine = p[P_FINE];
    g->S = p[P_SPAN]; g->B = p[P_WIDTH]; g->Dg = p[P_GIRDER]; g->tw = p[P_TRUCK]; g->nc = (int)p[P_CABLES];
    g->hp = CV_MAX(p[P_PYLON], 0.15 * g->S);
    g->Hp = 0.15 * g->S;                                   /* the piers, under the deck */
    g->h = CV_MAX(g->S / (110 * fine), g->B / (16 * fine));
    g->ht = 900 / fine;
    g->dm = 0.5 * g->S / (g->nc + 0.5); g->ds = 0.4 * g->S / (g->nc + 0.5);
    g->a = 0.9 * g->S; g->lend = g->a + CV_MAX(0.15 * g->S, 14000.0);
    g->A0 = g->S / 150 * 1.3;
    g->zg = g->B / 2 - 400; g->zin = g->B / 2 + 200;
    g->yna = -SLAB - 0.4 * g->Dg;
    g->wx0 = g->S / 40; g->wz0 = g->S / 55;
    g->nzs = 2 * (int)ceil(g->B / (2 * g->h));
    g->nyw = 2 * (int)ceil(g->Dg / (4 * g->h));
    g->ncz = CV_MAX(2, (int)ceil(2 * g->zg / (2 * g->h)));
    double H = g->Hp + g->hp;
    g->nxl = CV_MAX(3, (int)ceil(g->wx0 / (2 * g->h))); g->nzl = CV_MAX(2, (int)ceil(g->wz0 / (2 * g->h)));
    g->nyl = (int)ceil(H / (2 * g->h)); g->dy = H / g->nyl;
    g->nzc = CV_MAX(2, (int)ceil(g->zin / g->h));
    g->njt = (int)ceil(2400 / g->dy); g->njp = (int)ceil(2000 / g->dy);
    g->nxa = (int)ceil((g->lend - g->a) / (2 * g->h)); g->nya = (int)ceil((g->Hp - SLAB) / (2 * g->h));
    g->nza = (int)ceil((g->B + 3000) / (2 * g->h));
}

static int knots(const geo* g, double* k) {                /* every x the deck's mesh has a node at, in order */
    int n = 0, nc = g->nc;
    double p1 = -g->S / 2;
    k[n++] = -g->lend; k[n++] = -g->a;
    for (int i = nc; i >= 1; i--) k[n++] = p1 - i * g->ds;
    k[n++] = p1;
    for (int i = 1; i <= nc; i++) k[n++] = p1 + i * g->dm;
    for (int i = nc; i >= 1; i--) k[n++] = -p1 - i * g->dm;
    k[n++] = -p1;
    for (int i = 1; i <= nc; i++) k[n++] = -p1 + i * g->ds;
    k[n++] = g->a; k[n++] = g->lend;
    return n;
}
static int xgrid(const geo* g, double* xs, int* ix) {      /* elements along the deck; xs: their x, ix: of each knot */
    double k[80];
    int nk = knots(g, k), n = 0;
    if (xs) xs[0] = k[0];
    for (int i = 0; i < nk; i++) {
        int m = i ? CV_MAX(1, (int)ceil((k[i] - k[i - 1]) / g->h - 1e-9)) : 0;
        for (int j = 1; j <= m; j++) { n++; if (xs) xs[n] = k[i - 1] + (k[i] - k[i - 1]) * j / m; }
        if (ix) ix[i] = n;
    }
    return n;
}

/* the truck, in its own axes: x forward, y up from the road, z across */
typedef struct { double x0, x1, y0, y1, z0, z1, taper; } tbox;
static const tbox TB[3] = { { -7000, 4800, 700, 1090, -800, 800, 0 }, { -7000, 1900, 1100, 3500, -1250, 1250, 0 },
                            { 2100, 4800, 1100, 3500, -1250, 1250, 0.35 } };
static const double AXLE[3] = { 3600, -4500, -5900 };       /* x of the axles, and their share of the weight */
static const double SHARE[3] = { 0.3, 0.35, 0.35 };
enum { WN = 4, WR = 2, WZ = 2 };                            /* wheel: elements of the middle square's side, of the ring, across */

static int tn(const geo* g, double len) { return CV_MAX(2, (int)ceil(len / g->ht)); }
static uint64_t truck_count(const geo* g) {
    uint64_t n = 6 * (uint64_t)(WN * WN + 4 * WN * WR) * WZ;
    for (int i = 0; i < 3; i++) n += (uint64_t)tn(g, TB[i].x1 - TB[i].x0) * (uint64_t)tn(g, TB[i].y1 - TB[i].y0) * (uint64_t)tn(g, TB[i].z1 - TB[i].z0);
    return n;
}

static uint64_t count(const double* p) {
    geo g;
    geom(p, &g);
    uint64_t nx = (uint64_t)xgrid(&g, NULL, NULL), nk = (uint64_t)(4 * g.nc + 6), ng = nx;
    double k[80];
    knots(&g, k);
    ng -= (uint64_t)CV_MAX(1, (int)ceil((k[1] - k[0]) / g.h - 1e-9)) + (uint64_t)CV_MAX(1, (int)ceil((k[nk - 1] - k[nk - 2]) / g.h - 1e-9));
    uint64_t n = nx * (uint64_t)g.nzs * 2 + 2 * ng * (uint64_t)(g.nyw + 4) + (nk - 4) * (uint64_t)g.ncz * (uint64_t)(g.nyw / 2);
    n += 2 * (2 * (uint64_t)g.nxl * (uint64_t)g.nyl * (uint64_t)g.nzl + (uint64_t)g.nxl * (uint64_t)(g.njt + g.njp) * (uint64_t)g.nzc);
    n += 2 * (uint64_t)g.nxa * (uint64_t)g.nya * (uint64_t)g.nza + 8 * (uint64_t)g.nc * SEG + truck_count(&g);
    return n;
}

/* ---- the mesh ------------------------------------------------------------------------- */

static double leg_wx(const geo* g, double y) { return g->wx0 * (1 - 0.4 * (y + g->Hp) / (g->Hp + g->hp)); }
static double leg_wz(const geo* g, double y) { return g->wz0 * (1 - 0.3 * (y + g->Hp) / (g->Hp + g->hp)); }

/* the two ends of a cable: on the slab's edge, and on the pylon's face that looks at it */
static void anchors(const geo* g, double xa, double yk, int sp, int sz, double d[3], double q[3]) {
    double xp = sp * g->S / 2;
    d[0] = xa; d[1] = -SLAB / 2; d[2] = sz * g->B / 2;
    q[0] = xp + (xa > xp ? 0.5 : -0.5) * leg_wx(g, yk); q[1] = yk; q[2] = sz * (g->zin + 150);
}
static double anchor_y(const geo* g, int k) {                /* height on the pylon of the k-th cable (1 ..) */
    double lo = 0.42 * g->hp, hi = g->hp - 3300;
    return lo + (g->nc > 1 ? (k - 1.0) / (g->nc - 1) : 0.5) * (hi - lo);
}

typedef struct { const geo* g; const double* xs; int nx, sg; double x0, x1, y0, y1, z0, z1, taper; int j0, nv, k; double xp; } ctx;

static void slab_map(void* c, double u, double v, double w, double x[3], float q[4]) {
    const ctx* m = c;
    (void)q;
    x[0] = m->xs[(int)floor(u * m->nx + 0.5)]; x[1] = -SLAB * (1 - w); x[2] = (2 * v - 1) * m->g->B / 2;
}
static void leg_map(void* c, double u, double v, double w, double x[3], float q[4]) {     /* a leg, or (j0 .. j0 + nv rows) a beam between them */
    const ctx* m = c;
    double H = m->g->Hp + m->g->hp, y = -m->g->Hp + (m->j0 + v * m->nv) / m->g->nyl * H;
    (void)q;
    x[0] = m->xp + (u - 0.5) * leg_wx(m->g, y); x[1] = y;
    x[2] = m->k ? (2 * w - 1) * m->g->zin : m->sg * (m->g->zin + w * leg_wz(m->g, y));
}
static void abut_map(void* c, double u, double v, double w, double x[3], float q[4]) {
    const ctx* m = c;
    (void)q;
    x[0] = m->sg * (m->g->a + u * (m->g->lend - m->g->a)); x[1] = -m->g->Hp + v * (m->g->Hp - SLAB); x[2] = (2 * w - 1) * (m->g->B / 2 + 1500);
}
static void box_map(void* c, double u, double v, double w, double x[3], float q[4]) {
    const ctx* m = c;
    (void)q;
    x[0] = m->x0 + u * (m->x1 - m->x0);
    x[1] = m->y0 + v * (m->y1 - m->y0) * (1 - m->taper * cv_s_smooth(0.72, 1, u));
    x[2] = m->z0 + w * (m->z1 - m->z0);
}
static void wheel_map(void* c, double u, double v, double w, double x[3], float q[4]) {   /* centre: the square; k < 4: a ring part around it */
    const ctx* m = c;
    double r = WHEELR, s = 0.5 * r, t = 2 * v - 1, px = (2 * u - 1) * s, py = t * s;
    (void)q;
    if (m->k < 4) {
        double th = 0.5 * (atan(t) + 0.25 * PI * t), cx = r * cos(th), cy = r * sin(th);
        px = s + u * (cx - s); py = t * s + u * (cy - t * s);
        for (int i = 0; i < m->k; i++) { double a = px; px = -py; py = a; }
    }
    x[0] = m->x0 + px; x[1] = WHEELR + py; x[2] = m->z0 + (w - 0.5) * WHEELW;
}

static void quads(cv_sb* b, const uint32_t* id, int n1, int n2, int grp, int mat) {
    for (int j = 0; j < n2; j++) for (int i = 0; i < n1; i++) {
        uint32_t c[4] = { id[j * (n1 + 1) + i], id[j * (n1 + 1) + i + 1], id[(j + 1) * (n1 + 1) + i + 1], id[(j + 1) * (n1 + 1) + i] };
        cv_sb_elem(b, 9, c, mat, grp);
    }
}

static bool build(cv_sb* b) {
    geo g;
    geom(b->p, &g);
    double kn[80];
    int nk = knots(&g, kn), ix[80], nx = xgrid(&g, NULL, NULL);
    double* xs = malloc((size_t)(nx + 1) * sizeof *xs);
    uint32_t* id = malloc((size_t)(nx + 2) * (size_t)(g.nyw + 5) * sizeof *id);
    if (!xs || !id) { free(xs); free(id); b->oom = true; return false; }
    xgrid(&g, xs, ix);
    ctx m = { .g = &g, .xs = xs, .nx = nx };
    uint32_t e1, ea;

    cv_sb_block(b, nx, g.nzs, 2, slab_map, &m, T_SLAB, 1, T_SLAB);
    cv_sb_elset(b, "SLAB", 0, (uint32_t)b->etype.n);

    /* girders: web and bottom flange, the same x grid, welded to each other; a cross beam at every knot between */
    e1 = (uint32_t)b->etype.n;
    int ia = ix[1], ib = ix[nk - 2], nxg = ib - ia, nyw = g.nyw, nzf = 4;
    for (int sz = -1; sz <= 1; sz += 2) {
        for (int j = 0; j <= nyw; j++) for (int i = 0; i <= nxg; i++) {
            id[j * (nxg + 1) + i] = cv_sb_node(b, xs[ia + i], -SLAB - g.Dg * j / nyw, sz * g.zg, NULL, T_GIRDER);
            if (j == nyw && (ia + i == ix[1] || ia + i == ix[nk - 2] || ia + i == ix[2 + g.nc] || ia + i == ix[nk - 3 - g.nc])) cv_sb_nset(b, "DECKSUP", id[j * (nxg + 1) + i]);
            if (j == nyw && ia + i == ix[1]) cv_sb_nset(b, "DECKFIX", id[j * (nxg + 1) + i]);
        }
        quads(b, id, nxg, nyw, T_GIRDER, 2);
        for (int l = 0; l <= nzf; l++) for (int i = 0; i <= nxg; i++)
            id[l * (nxg + 1) + i] = cv_sb_node(b, xs[ia + i], -SLAB - g.Dg, sz * g.zg + (l / (double)nzf - 0.5) * 900, NULL, T_GIRDER);
        quads(b, id, nxg, nzf, T_GIRDER, 2);
    }
    for (int i = 2; i <= nk - 3; i++) {
        int nyc = nyw / 2;
        for (int j = 0; j <= nyc; j++) for (int l = 0; l <= g.ncz; l++)
            id[j * (g.ncz + 1) + l] = cv_sb_node(b, xs[ix[i]], -SLAB - 0.5 * g.Dg * j / nyc, -g.zg + 2 * g.zg * l / g.ncz, NULL, T_GIRDER);
        quads(b, id, g.ncz, nyc, T_GIRDER, 2);
    }
    cv_sb_elset(b, "GIRDERS", e1, (uint32_t)b->etype.n - e1);

    /* pylons: two legs each, a cap beam on top and a pier beam under the deck, down to the ground */
    e1 = (uint32_t)b->etype.n;
    for (int sp = -1; sp <= 1; sp += 2) {
        int jt = g.nyl - g.njt, jp = (int)floor((-SLAB - g.Dg - 150 + g.Hp) / g.dy), jp0 = jp - g.njp;
        for (int sz = -1; sz <= 1; sz += 2) {
            ctx l = { .g = &g, .sg = sz, .xp = sp * g.S / 2, .j0 = 0, .nv = g.nyl };
            cv_sb_blk lk = cv_sb_block(b, g.nxl, g.nyl, g.nzl, leg_map, &l, T_PYLON, 1, T_PYLON);
            for (int w = 0; w <= g.nzl; w += g.nzl) for (int u = 0; u <= g.nxl; u += g.nxl) cv_sb_nset(b, "BASE", cv_sb_at(&lk, u, 0, w));
        }
        ctx c1 = { .g = &g, .k = 1, .xp = sp * g.S / 2, .j0 = jt, .nv = g.njt }, c2 = c1;
        c2.j0 = jp0; c2.nv = g.njp;
        cv_sb_block(b, g.nxl, g.njt, g.nzc, leg_map, &c1, T_PYLON, 1, T_PYLON);
        cv_sb_block(b, g.nxl, g.njp, g.nzc, leg_map, &c2, T_PYLON, 1, T_PYLON);
    }
    cv_sb_elset(b, "PYLONS", e1, (uint32_t)b->etype.n - e1);
    ea = (uint32_t)b->etype.n;
    for (int sx = -1; sx <= 1; sx += 2) {
        ctx a = { .g = &g, .sg = sx };
        cv_sb_blk ak = cv_sb_block(b, g.nxa, g.nya, g.nza, abut_map, &a, T_ABUT, 1, T_ABUT);
        for (int w = 0; w <= g.nza; w += g.nza / 3) for (int u = 0; u <= g.nxa; u += g.nxa / 2) cv_sb_nset(b, "BASE", cv_sb_at(&ak, u, 0, w));
    }
    cv_sb_elset(b, "ABUTMENTS", ea, (uint32_t)b->etype.n - ea);

    /* cables: from every anchor on the deck to its pylon, chains of SEG elements */
    uint32_t c0 = (uint32_t)b->etype.n;
    for (int sp = -1; sp <= 1; sp += 2) for (int side = 0; side < 2; side++) for (int kk = 1; kk <= g.nc; kk++) for (int sz = -1; sz <= 1; sz += 2) {
        double xa = sp * g.S / 2 + (side ? sp * kk * g.ds : -sp * kk * g.dm), yk = anchor_y(&g, kk), d[3], q[3];
        uint32_t prev = 0;
        anchors(&g, xa, yk, sp, sz, d, q);
        for (int i = 0; i <= SEG; i++) {
            double t = (double)i / SEG;
            float qq[4] = { (float)t, (float)xa, (float)yk, (float)sp };
            uint32_t n = cv_sb_node(b, d[0] + t * (q[0] - d[0]), d[1] + t * (q[1] - d[1]), d[2] + t * (q[2] - d[2]), qq, T_CABLE), ce[2] = { prev, n };
            if (i) cv_sb_elem(b, 11, ce, 3, T_CABLE);
            prev = n;
        }
    }
    cv_sb_elset(b, "CABLES", c0, (uint32_t)b->etype.n - c0);

    /* the truck at its first place, three boxes and six wheels */
    uint32_t t0 = (uint32_t)b->etype.n;
    double xin = -g.lend + 7500;
    for (int i = 0; i < 3; i++) {
        ctx t = { .x0 = xin + TB[i].x0, .x1 = xin + TB[i].x1, .y0 = TB[i].y0, .y1 = TB[i].y1, .z0 = TB[i].z0, .z1 = TB[i].z1, .taper = TB[i].taper };
        cv_sb_block(b, tn(&g, TB[i].x1 - TB[i].x0), tn(&g, TB[i].y1 - TB[i].y0), tn(&g, TB[i].z1 - TB[i].z0), box_map, &t, T_TRUCK, 2, T_TRUCK);
    }
    for (int a = 0; a < 3; a++) for (int sz = -1; sz <= 1; sz += 2) for (int k4 = 4; k4 >= 0; k4--) {
        ctx w = { .k = k4, .x0 = xin + AXLE[a], .z0 = sz * 1170.0 };
        cv_sb_blk wk = cv_sb_block(b, k4 == 4 ? WN : WR, WN, WZ, wheel_map, &w, T_TRUCK, 2, T_TRUCK);
        if (k4 == 4) cv_sb_nset(b, "WHEELS", cv_sb_at(&wk, WN / 2, WN / 2, WZ / 2));
    }
    cv_sb_elset(b, "TRUCK", t0, (uint32_t)b->etype.n - t0);
    free(xs); free(id);
    if (b->oom || !cv_sb_weld(b, 0.5)) return false;

    int ni = (int)b->p[P_INCS];
    for (int s = 0; s < ni; s++) {
        cv_sb_step(b, 1, s + 1, (double)s / (ni - 1) * (2 * g.lend - 12800) / SPEED, 0);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
    }
    cv_sb_deck(b, "*MATERIAL, NAME=CONCRETE\n*ELASTIC\n%.1f, 0.2\n*DENSITY\n2.4E-9\n*MATERIAL, NAME=STEEL\n*ELASTIC\n%.1f, 0.3\n*DENSITY\n7.85E-9\n"
                  "*MATERIAL, NAME=CABLE\n*ELASTIC\n195000., 0.3\n*DENSITY\n7.85E-9\n"
                  "*SOLID SECTION, ELSET=SLAB, MATERIAL=CONCRETE\n*SOLID SECTION, ELSET=PYLONS, MATERIAL=CONCRETE\n"
                  "*SOLID SECTION, ELSET=ABUTMENTS, MATERIAL=CONCRETE\n*SOLID SECTION, ELSET=TRUCK, MATERIAL=STEEL\n"
                  "*SHELL SECTION, ELSET=GIRDERS, MATERIAL=STEEL\n30.\n*BEAM SECTION, ELSET=CABLES, MATERIAL=CABLE, SECTION=CIRC\n60.\n0., 0., -1.\n",
                  EC, ES);
    cv_sb_deck(b, "*BOUNDARY\nBASE, 1, 3\nDECKSUP, 2, 3\nDECKFIX, 1, 1\n"
                  "*STEP, INC=%d\n*STATIC\n%.4f, 1.\n*DLOAD\nSLAB, GRAV, 9810., 0., -1., 0.\nGIRDERS, GRAV, 9810., 0., -1., 0.\n"
                  "PYLONS, GRAV, 9810., 0., -1., 0.\nCABLES, GRAV, 9810., 0., -1., 0.\n*CLOAD\nWHEELS, 2, %.1f\n"
                  "*NODE FILE\nU\n*EL FILE\nS\n*END STEP\n", 10 * ni, 1.0 / ni, -g.tw * 9810 / 6);
    return true;
}

/* ---- the fields ------------------------------------------------------------------------ */

/* The deck's deflection at x: o = w, dw/dx, d2w/dx2, from the loads at ld[] (their shares SHARE).
   Spans: abutment - pylon - pylon - abutment. */
static void defl(const geo* g, const double* ld, double x, double o[3]) {
    double sp[4] = { -g->a, -g->S / 2, g->S / 2, g->a };
    int jx = -1;
    o[0] = o[1] = o[2] = 0;
    for (int j = 0; j < 3; j++) if (x >= sp[j] && x < sp[j + 1]) jx = j;
    if (jx < 0) return;
    double lj = sp[jx + 1] - sp[jx], z = (x - sp[jx]) / lj;
    for (int k = 0; k < 3; k++) {
        int i = -1;
        for (int j = 0; j < 3; j++) if (ld[k] >= sp[j] && ld[k] < sp[j + 1]) i = j;
        if (i < 0 || abs(jx - i) > 1) continue;
        double li = sp[i + 1] - sp[i], xi = (ld[k] - sp[i]) / li, A = g->A0 * sqrt(li / g->S) * SHARE[k];
        if (jx == i) {
            double e = z <= xi ? z : 1 - z, f = z <= xi ? 1 - xi : xi, s = z <= xi ? 1 : -1;      /* near the nearer support */
            o[0] -= A * 48 * e * f * (1 - e * e - f * f) / 6;
            o[1] -= A * 48 * s * f * (1 - 3 * e * e - f * f) / 6 / lj;
            o[2] += A * 48 * e * f / (lj * lj);
        } else {
            double e = jx < i ? xi : 1 - xi, c = 4 * A * e * (1 - e) * (2 - e) * CV_MIN(lj / li, 1), zz = jx < i ? 1 - z : z;
            o[0] += c * zz * (1 - zz) * (1 - zz);
            o[1] += (jx < i ? -1 : 1) * c * (1 - 4 * zz + 3 * zz * zz) / lj;
            o[2] += c * (6 * zz - 4) / (lj * lj);
        }
    }
}

typedef struct { double ld[3], xt, yp, co, si, lean[2], load[2], x0; } state;

static void pose(const geo* g, int step, int ni, state* s) {
    double xin = -g->lend + 7500, xout = g->lend - 5300, o[3], of[3], orr[3];
    s->x0 = xin;
    s->xt = xin + (xout - xin) * step / (ni - 1);
    for (int k = 0; k < 3; k++) s->ld[k] = s->xt + AXLE[k];
    defl(g, s->ld, s->xt + AXLE[0], of);
    defl(g, s->ld, s->xt - 5200, orr);
    double th = atan2(of[0] - orr[0], AXLE[0] + 5200);
    s->yp = orr[0] + (of[0] - orr[0]) * 5200 / (AXLE[0] + 5200);
    s->co = cos(th); s->si = sin(th);
    for (int i = 0; i < 2; i++) {
        double sg = i ? 1 : -1, xp = sg * g->S / 2, dm, ds;
        defl(g, s->ld, xp - sg * 0.25 * g->S, o); dm = -o[0];
        defl(g, s->ld, xp + sg * 0.2 * g->S, o); ds = -o[0];
        s->lean[i] = -sg * 0.3 * (dm - ds);
        s->load[i] = 0;
        for (int k = 0; k < 3; k++) s->load[i] += SHARE[k] * CV_MAX(0, 1 - fabs(s->ld[k] - xp) / (0.45 * g->S));
    }
}

static void pylon_disp(const geo* g, const state* s, int sp, double y, double o[3]) {
    double t = (y + g->Hp) / (g->Hp + g->hp);
    o[0] = s->lean[sp > 0] * t * t; o[1] = 0; o[2] = 0;
}
static void deck_disp(const geo* g, const state* s, double x, double y, double o[3]) {
    double w[3];
    defl(g, s->ld, x, w);
    o[0] = -(y - g->yna) * w[1]; o[1] = w[0]; o[2] = 0;
}

static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    geo g;
    state s;
    geom(b->p, &g);
    pose(&g, step, (int)b->p[P_INCS], &s);
    double pw = 0.04 * g.tw, Htot = g.Hp + g.hp, w1ref = g.S / 150;
    for (uint32_t i = i0; i < i1; i++) {
        const float *r = b->xyz + 3 * (size_t)i, *q = b->q.a + 4 * (size_t)i;
        double x = r[0], y = r[1], z = r[2], d[3] = { 0, 0, 0 }, e[3];
        int tag = b->tag.a[i];
        if (field == 0) {
            float* o = out + 3 * (size_t)i;
            if (tag == T_SLAB || tag == T_GIRDER) deck_disp(&g, &s, x, y, d);
            else if (tag == T_PYLON) pylon_disp(&g, &s, x > 0 ? 1 : -1, y, d);
            else if (tag == T_CABLE) {
                double xa = q[1], t = q[0];
                deck_disp(&g, &s, xa, -SLAB / 2, d);
                pylon_disp(&g, &s, (int)q[3], q[2], e);
                for (int c = 0; c < 3; c++) d[c] = (1 - t) * d[c] + t * e[c];
            } else if (tag == T_TRUCK) {
                double lx = x - s.x0;
                d[0] = s.xt + s.co * lx - s.si * y - x; d[1] = s.yp + s.si * lx + s.co * y - y;
            }
            o[0] = (float)d[0]; o[1] = (float)d[1]; o[2] = (float)d[2];
            continue;
        }
        float* o = out + 6 * (size_t)i;
        for (int c = 0; c < 6; c++) o[c] = 0;
        if (tag == T_SLAB || tag == T_GIRDER) {
            double w[3], sp[4] = { -g.a, -g.S / 2, g.S / 2, g.a }, dead, bend = 0, sg = 0;
            defl(&g, s.ld, x, w);
            double E = tag == T_SLAB ? EC : ES, ax = -(30 * exp(-pow((fabs(x) - g.S / 2) / (0.2 * g.S), 2)) + 6) * (tag == T_SLAB ? 0.15 : 1);
            for (int j = 0; j < 3; j++) if (x >= sp[j] && x < sp[j + 1]) { double zz = (x - sp[j]) / (sp[j + 1] - sp[j]); bend = 4 * zz * (1 - zz) - 0.55; }
            dead = ax - (y - g.yna) / (0.6 * g.Dg) * 50 * bend * (tag == T_SLAB ? 0.15 : 1);
            sg = dead - E * w[2] * (y - g.yna);
            o[0] = (float)sg;
            if (tag == T_SLAB) {
                o[2] = (float)(0.2 * sg);
                double dy = CV_MAX(0, CV_MIN(1, -y / SLAB));
                for (int k = 0; k < 3; k++) for (int sz = -1; sz <= 1; sz += 2) {      /* a pressure spot under each wheel */
                    double dx = x - (s.xt + AXLE[k]), dz = z - sz * 1170.0, gs = exp(-(dx * dx + dz * dz) / (2 * 600.0 * 600.0)), ip = pw * gs * (2 * dy - 1);
                    o[0] += (float)(0.8 * ip); o[2] += (float)(0.8 * ip); o[1] -= (float)(pw * gs * (1 - 0.6 * dy));
                }
            } else o[2] = (float)(0.05 * sg);
        } else if (tag == T_PYLON) {
            int sp = x > 0 ? 1 : -1;
            double t = (y + g.Hp) / Htot, sa = 3 + 14 * (1 - t), k2 = 2 / (Htot * Htot);
            o[1] = (float)(-sa * (1 + 0.3 * s.load[sp > 0]) - EC * k2 * s.lean[sp > 0] * (x - sp * g.S / 2));
            o[0] = (float)(0.1 * o[1]); o[2] = (float)(0.1 * o[1]);
        } else if (tag == T_ABUT) {
            double depth = CV_MAX(0, -y - SLAB), near = fabs(fabs(x) - g.a), live = 0;
            for (int k = 0; k < 3; k++) live += SHARE[k] * CV_MAX(0, 1 - fabs(fabs(s.ld[k]) - g.a) / (0.3 * g.S));
            o[1] = (float)(-2.35e-5 * depth - 0.6 * live * exp(-near / 8000) - 0.3 * exp(-near / 8000));
            o[0] = (float)(0.3 * o[1]); o[2] = (float)(0.3 * o[1]);
        } else if (tag == T_CABLE) {
            int sp = (int)q[3], sz = z > 0 ? 1 : -1;
            double xp = sp * g.S / 2, xa = q[1], dd[3], pp[3], f = fabs(xa - xp) / (xa > -g.S / 2 && xa < g.S / 2 ? 0.5 * g.S : 0.4 * g.S);
            deck_disp(&g, &s, xa, -SLAB / 2, e);
            anchors(&g, xa, q[2], sp, sz, dd, pp);
            double sig = (380 + 260 * f) * (1 + 0.25 * e[1] / -w1ref), dir[3] = { dd[0] - pp[0], dd[1] - pp[1], dd[2] - pp[2] };
            cv_s_uniaxial(sig, dir, o);
        }
    }
}

const cv_sample cv_sample_bridge = {
    .id = "bridge", .name = "Bridge and truck",
    .shows = "A truck crosses a cable-stayed bridge: the deck dips under it, girder and cable stresses follow. Press play.",
    .par = {
        { "span", "main span (mm)", 120000, 60000, 250000, 1000, "Between the two pylons; the side spans are 40 % of it" },
        { "width", "deck width (mm)", 14000, 8000, 24000, 100, "Between the cable planes" },
        { "pylon", "pylon height above the deck (mm)", 30000, 15000, 80000, 500, "At least 15 % of the span" },
        { "cables", "cables per fan", 10, 3, 16, 1, "Each pylon, side and cable plane carries this many" },
        { "truck", "truck weight (t)", 40, 10, 60, 1, "Loads the deck more, the road more under the wheels" },
        { "girder", "girder depth (mm)", 1800, 800, 3500, 100, "Of the two edge girders" },
        { "fine", "mesh fineness", 3, 1, 4, 1, "Element size of the deck, the pylons and the truck" },
        { "incs", "truck positions", 60, 10, 200, 1, "Increments from the truck entering to leaving" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "DISP", .comp = "D2", .true_scale = true, .play = true,
};
