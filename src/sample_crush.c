/* sample_crush.c -- a thin-walled tube standing on a fixed plate, crushed from above by a
   moving plate (axis +Y). The wall folds like in real axial crushing: lobe after lobe from
   the top, each one closing nearly completely while the next one begins.

   The wall's mid line is a chain of 2 * folds straight legs, alternately leaning out and
   in by an angle a, between two vertical stubs; the corners between them are rounded by
   integrating a smooth inclination theta(s) along the arc length (so the length is kept).
   Per increment a table at the mesh's rows holds the height, the lateral offset, theta and
   its slope, so eval is O(1). A round tube folds in the concertina mode (lobes out); a
   square one in the symmetric mode: opposite faces out while the other two go in, blending
   over the flats next to the corners. The wall's thickness is kept by offsetting along the
   deformed normal. How far the legs may close is found from the clearance between layers.
   q: the position along the section's contour, the mesh row, -1 .. 1 through the wall.
   PE follows the hinge curvature and the stretch of the lobes, the stress is the load
   (peak, then a wave with every fold) plus bending, capped at the plateau. */
#include "sample.h"
#include <math.h>

enum { P_SIDE, P_HEIGHT, P_WALL, P_CORNER, P_STROKE, P_FOLDS, P_ELEMS, P_INCS };
#define PI    3.141592653589793
#define PLATE 12.0                       /* the plates' thickness, mm */
#define OVER  0.35                       /* a fold starts this much before the one above it is done */
#define PEAK  340.0                      /* the load, as stress in the wall, MPa */

typedef struct {
    double side, h, t, m, rc, per, stroke, ell, wt;     /* m: mid line half width, rc: its corner radius, per: its length */
    bool circ;
    int nf, nt, nu, nw;
} geo;

static void derive(const double* p, geo* g) {
    g->side = p[P_SIDE]; g->h = p[P_HEIGHT]; g->t = p[P_WALL];
    g->m = (g->side - g->t) / 2;
    g->rc = CV_MAX(CV_MIN(p[P_CORNER], g->m), 1.5 * g->t);
    g->circ = g->rc >= 0.75 * g->m;
    if (g->circ) g->rc = g->m;
    g->rc = CV_MIN(g->rc, g->m);
    g->per = 8 * (g->m - g->rc) + 2 * PI * g->rc;
    int hi = CV_MAX((int)floor((g->h / (4.5 * g->t) - 1) / 2), 1);      /* legs of at least 4.5 walls */
    int lo = g->circ ? 1 : (int)ceil((g->h / (0.55 * g->m) - 1) / 2);   /* inward lobes stay inside */
    g->nf = CV_MIN(CV_MAX((int)p[P_FOLDS], lo), hi);
    g->ell = g->h / (2 * g->nf + 1);
    g->wt = 0.9 * g->ell;
    double n = p[P_ELEMS] * 1000 - 144;
    g->nt = p[P_ELEMS] < 50 ? 2 : 3;
    double dz = sqrt(g->nt * g->per * g->h / (1.5 * n));
    g->nw = (int)CV_MIN(CV_MAX(floor(g->h / dz + 0.5), 16 * (2 * g->nf + 1)), 1500);
    g->nu = CV_MAX(8 * (int)floor(n / ((double)g->nt * g->nw) / 8 + 0.5), 48);
}
static uint64_t count(const double* p) { geo g; derive(p, &g); return (uint64_t)g.nt * (uint64_t)g.nu * (uint64_t)g.nw + 144; }

/* ---- the section's contour (mid line): from the middle of the +X face, counter clockwise ---- */
typedef struct { double px, pz, nx, nz, tx, tz, kap; } cont;

static cont contour(const geo* g, double u) {
    double q = g->per / 4, a0 = g->m - g->rc, arc = PI * g->rc / 2, r = fmod(u, q), x, z, nx, nz, tx, tz, kap = 0;
    int qi = (int)(u / q); qi = CV_MIN(qi, 3);
    if (r < a0) { x = g->m; z = r; nx = 1; nz = 0; tx = 0; tz = 1; }
    else if (r < a0 + arc) {
        double s = (r - a0) / g->rc, c = cos(s), n = sin(s);
        x = a0 + g->rc * c; z = a0 + g->rc * n; nx = c; nz = n; tx = -n; tz = c; kap = 1 / g->rc;
    } else { double e = r - a0 - arc; x = a0 - e; z = g->m; nx = 0; nz = 1; tx = -1; tz = 0; }
    double ca = cos(qi * PI / 2), sa = sin(qi * PI / 2);
    cont o = { x * ca - z * sa, x * sa + z * ca, nx * ca - nz * sa, nx * sa + nz * ca, tx * ca - tz * sa, tx * sa + tz * ca, kap };
    return o;
}

static double quint(double x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * x * (x * (6 * x - 15) + 10); }

/* how the lateral shift varies round the section: +1 on two faces, -1 on the others, 0 at the corners */
static double lateral(const geo* g, double u) {
    if (g->circ) return 1;
    double q = g->per / 4, r = fmod(u, q), e = fabs(r - q / 2) - PI * g->rc / 4;
    int face = (int)floor(u / q + 0.5) & 3;
    return (face & 1 ? -1 : 1) * quint(e / (0.85 * (g->m - g->rc)));
}

/* ---- the profile of the wall's mid line ---- */
/* inclination at arc length s (from the bottom) and its slope; av: the angle of fold jb from the bottom */
static double theta(const geo* g, const double* av, double s, double* slope) {
    double th = 0, sl = 0, prev = 0;
    for (int i = 0; i <= 2 * g->nf; i++) {
        double v = i < 2 * g->nf ? (i & 1 ? -1 : 1) * av[i / 2] : 0, x = (s - (g->ell / 2 + i * g->ell)) / g->wt + 0.5;
        th += (v - prev) * quint(x);
        if (x > 0 && x < 1) sl += (v - prev) * 30 * x * x * (1 - x) * (1 - x) / g->wt;
        prev = v;
    }
    if (slope) *slope = sl;
    return th;
}

/* n rows: out[4 * k] = height, lateral offset, theta, slope. Returns the height of the top */
static double profile(const geo* g, const double* av, int n, float* out) {
    static const double gx[3] = { -0.7745966692414834, 0, 0.7745966692414834 }, gw[3] = { 5. / 18, 8. / 18, 5. / 18 };
    double h = g->h / n, y = 0, d = 0;
    for (int k = 0; k <= n; k++) {
        if (out) { double sl, th = theta(g, av, k * h, &sl); out[4 * k] = (float)y; out[4 * k + 1] = (float)d; out[4 * k + 2] = (float)th; out[4 * k + 3] = (float)sl; }
        if (k == n) break;
        for (int i = 0; i < 3; i++) { double th = theta(g, av, (k + 0.5 + gx[i] / 2) * h, NULL); y += gw[i] * h * cos(th); d += gw[i] * h * sin(th); }
    }
    return y;
}

/* are the layers of a chain of folds all at angle a apart by more than the wall? */
static bool clear_at(const geo* g, double a) {
    enum { N = 500 };
    double av[64], pt[N + 1][2], h = g->h / N;
    for (int i = 0; i < g->nf; i++) av[i] = a;
    float* tab = malloc((N + 1) * 4 * sizeof *tab);
    if (!tab) return false;
    profile(g, av, N, tab);
    for (int k = 0; k <= N; k++) { pt[k][0] = tab[4 * k + 1]; pt[k][1] = tab[4 * k]; }
    free(tab);
    int gap = (int)ceil(1.2 * g->wt / h);
    for (int i = 0; i <= N; i++) for (int j = i + gap; j <= N; j++)
        if (hypot(pt[i][0] - pt[j][0], pt[i][1] - pt[j][1]) < 1.15 * g->t) return false;
    return true;
}

/* the fold with fill f (0 .. 1) leans by the angle that closes it by that share of the most */
static double fold_angle(double amax, double f) { return acos(1 - f * (1 - cos(amax))); }
static double fill_of(const geo* g, double F, int top_index) { (void)g; return quint((F - top_index + OVER) / (1 + OVER)); }

typedef struct {
    geo g;
    double amax;
    int ni;
    float *tab, *phi, *plate, *fwave;       /* [ni][nw+1][4], [ni][nf], [ni] the top plate's way down, [ni] the fold count reached */
} user;

static void angles(const user* u, double F, double* av, float* phi) {
    for (int jb = 0; jb < u->g.nf; jb++) {
        double f = fill_of(&u->g, F, u->g.nf - 1 - jb);
        av[jb] = fold_angle(u->amax, f);
        if (phi) phi[jb] = (float)f;
    }
}

static bool tables(user* u, const double* p) {
    const geo* g = &u->g;
    double av[64], lo = 0.05, hi = 1.45;
    for (int it = 0; it < 24; it++) { double a = (lo + hi) / 2; if (clear_at(g, a)) lo = a; else hi = a; }
    u->amax = lo;
    if (!g->circ) u->amax = CV_MIN(u->amax, asin(CV_MIN(0.75 * g->m / g->ell, 1)));
    angles(u, g->nf, av, NULL);
    double room = 0.97 * (g->h - profile(g, av, 12 * (2 * g->nf + 1), NULL));
    double want = CV_MIN(p[P_STROKE] / 100 * g->h, room);
    for (int s = 0; s < u->ni; s++) {
        double target = g->h - want * (s + 1.0) / u->ni, flo = -OVER, fhi = g->nf;
        for (int it = 0; it < 36; it++) {
            double F = (flo + fhi) / 2;
            angles(u, F, av, NULL);
            if (profile(g, av, 14 * (2 * g->nf + 1), NULL) > target) flo = F; else fhi = F;
        }
        angles(u, (flo + fhi) / 2, av, u->phi + (size_t)s * (size_t)g->nf);
        u->fwave[s] = (float)((flo + fhi) / 2);
        u->plate[s] = (float)(profile(g, av, g->nw, u->tab + (size_t)s * (size_t)(g->nw + 1) * 4) - g->h);
    }
    return true;
}

/* ---- the mesh ---- */
typedef struct { const geo* g; double y0, y1; } mctx;

static void tube_map(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const geo* g = ctx;
    double s = u * g->per, tau = (v - 0.5) * g->t;
    cont c = contour(g, CV_MIN(s, g->per * (1 - 1e-12)));
    x[0] = c.px + tau * c.nx; x[1] = w * g->h; x[2] = c.pz + tau * c.nz;
    q[0] = (float)s; q[1] = (float)(w * g->nw); q[2] = (float)(2 * v - 1);
}
static void plate_map(void* ctx, double u, double v, double w, double x[3], float q[4]) {
    const mctx* c = ctx;
    double half = c->g->side / 2 + 14;
    x[0] = (2 * u - 1) * half; x[1] = c->y0 + (c->y1 - c->y0) * w; x[2] = (2 * v - 1) * half;
    (void)q;
}

static bool build(cv_sb* b) {
    const double* p = b->p;
    user* u = NULL;
    geo g; derive(p, &g);
    int ni = (int)p[P_INCS];
    size_t nfl = (size_t)ni * ((size_t)(g.nw + 1) * 4 + (size_t)g.nf + 2);
    u = calloc(1, sizeof *u + nfl * sizeof(float));
    if (!u) { b->oom = true; return false; }
    u->g = g; u->ni = ni;
    u->tab = (float*)(u + 1); u->phi = u->tab + (size_t)ni * (size_t)(g.nw + 1) * 4;
    u->plate = u->phi + (size_t)ni * (size_t)g.nf; u->fwave = u->plate + ni;
    b->user = u;
    tables(u, p);

    cv_sb_blk tube = cv_sb_block(b, g.nu, g.nt, g.nw, tube_map, &u->g, 1, 1, 1);
    mctx mb = { &u->g, -PLATE, 0 }, mt = { &u->g, g.h, g.h + PLATE };
    cv_sb_blk pb = cv_sb_block(b, 6, 6, 2, plate_map, &mb, 2, 2, 2), pt = cv_sb_block(b, 6, 6, 2, plate_map, &mt, 3, 2, 3);
    if (b->oom || !cv_sb_weld(b, 1e-3)) return false;
    cv_sb_elset(b, "TUBE", tube.e0, (uint32_t)(g.nu * g.nt * g.nw));
    cv_sb_elset(b, "PLATE_BOTTOM", pb.e0, 72);
    cv_sb_elset(b, "PLATE_TOP", pt.e0, 72);
    cv_sb_nset_face(b, "FIXED", &pb, CV_SB_WMIN);
    cv_sb_nset_face(b, "PRESSED", &pt, CV_SB_WMAX);
    cv_sb_surface(b, "TUBE_BOT", &tube, CV_SB_WMIN);
    cv_sb_surface(b, "TUBE_TOP", &tube, CV_SB_WMAX);
    cv_sb_surface(b, "FACE_BOT", &pb, CV_SB_WMAX);
    cv_sb_surface(b, "FACE_TOP", &pt, CV_SB_WMIN);
    for (int s = 1; s <= ni; s++) {
        cv_sb_step(b, 1, s, (double)s / ni, 0);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
        cv_sb_field(b, "PE", "PE");
    }
    cv_sb_deck(b, "*MATERIAL, NAME=TUBE_STEEL\n*ELASTIC\n210000., 0.3\n*DENSITY\n7.85E-9\n*PLASTIC\n"
                  "380., 0.\n430., 0.1\n480., 0.3\n520., 0.8\n"
                  "*MATERIAL, NAME=PLATE_STEEL\n*ELASTIC\n210000., 0.3\n"
                  "*SOLID SECTION, ELSET=TUBE, MATERIAL=TUBE_STEEL\n*SOLID SECTION, ELSET=PLATE_BOTTOM, MATERIAL=PLATE_STEEL\n"
                  "*SOLID SECTION, ELSET=PLATE_TOP, MATERIAL=PLATE_STEEL\n"
                  "*SURFACE INTERACTION, NAME=SI\n*SURFACE BEHAVIOR, PRESSURE-OVERCLOSURE=LINEAR\n1.E6\n*FRICTION\n0.2\n"
                  "*CONTACT PAIR, INTERACTION=SI, TYPE=SURFACE TO SURFACE\nTUBE_BOT, FACE_BOT\nTUBE_TOP, FACE_TOP\n"
                  "*STEP, NLGEOM, INC=2000\n*STATIC\n%.4f, 1.\n*BOUNDARY\nFIXED, 1, 3\nPRESSED, 1, 1\nPRESSED, 3, 3\nPRESSED, 2, 2, %.4f\n"
                  "*NODE FILE\nU\n*EL FILE\nS, PEEQ\n*END STEP\n", 1.0 / ni, (double)u->plate[ni - 1]);
    return true;
}

/* ---- the results ---- */
static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    const user* U = b->user;
    const geo* g = &U->g;
    double t = (step + 1.0) / U->ni, F = U->fwave[step], plate = U->plate[step];
    double wave = 0.74 + 0.26 * cos(2 * PI * F), ramp = cv_s_smooth(0, 0.03, t);
    double ax = PEAK * (1 - 0.03 * CV_MAX(F, 0)) * wave * ramp;                 /* the load as stress in the wall */
    for (uint32_t i = i0; i < i1; i++) {
        const float *x = b->xyz + 3 * (size_t)i, *q = b->q.a + 4 * (size_t)i;
        int tag = b->tag.a[i];
        if (tag != 1) {                                                      /* the plates */
            double dy = tag == 2 ? 0 : plate;
            if (field == 0) { out[3 * (size_t)i + 1] = (float)dy; out[3 * (size_t)i] = out[3 * (size_t)i + 2] = 0; continue; }
            if (field == 2) { out[i] = 0; continue; }
            double depth = tag == 2 ? -x[1] : x[1] - g->h, r = g->circ ? hypot(x[0], x[2]) : CV_MAX(fabs(x[0]), fabs(x[2]));
            double w = 3 + 0.8 * depth, pr = ax * g->t / (w * 1.7725) * exp(-pow((r - g->m) / w, 2)) * ramp;
            float* o = out + 6 * (size_t)i;
            for (int c = 0; c < 6; c++) o[c] = 0;
            o[1] = (float)-pr; o[0] = o[2] = (float)(-0.25 * pr);
            continue;
        }
        const float* r = U->tab + ((size_t)step * (size_t)(g->nw + 1) + (size_t)(q[1] + 0.5f)) * 4;
        double yk = r[0], dk = r[1], th = r[2], ka = r[3], tau = q[2] * g->t / 2;
        double c = lateral(g, q[0]), cp = (lateral(g, fmod(q[0] + 0.05, g->per)) - lateral(g, fmod(q[0] - 0.05 + g->per, g->per))) / 0.1;
        cont k = contour(g, CV_MIN((double)q[0], g->per * (1 - 1e-12)));
        double A = 1 + c * dk * k.kap, B = cp * dk, cs = c * sin(th), ct = cos(th);
        /* the wall's normal: (A cos N0 - A c sin Y - B cos T0), normalised */
        double n[3] = { A * ct * k.nx - B * ct * k.tx, -A * cs, A * ct * k.nz - B * ct * k.tz };
        double nl = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (field == 0) {
            float* o = out + 3 * (size_t)i;
            o[0] = (float)(k.px + c * dk * k.nx + tau * n[0] / nl - (k.px + tau * k.nx));
            o[1] = (float)(yk + tau * n[1] / nl - x[1]);
            o[2] = (float)(k.pz + c * dk * k.nz + tau * n[2] / nl - (k.pz + tau * k.nz));
            continue;
        }
        double eb = -ka * tau, eh = log(sqrt(A * A + B * B));
        double pe = 1.6 * CV_MAX(fabs(eb) - 0.0018, 0) + 0.9 * CV_MAX(fabs(eh) - 0.003, 0);
        pe = 0.85 * (1 - exp(-pe / 0.85));
        if (field == 2) { out[i] = (float)pe; continue; }
        double s = x[1], e = g->ell / 2;
        int jb = CV_MAX(CV_MIN((int)floor((s - e) / (2 * g->ell)), g->nf - 1), 0);
        double lim = 360 + 200 * CV_MIN(pe / 0.6, 1), mem = ax * (1 - 0.7 * U->phi[(size_t)step * (size_t)g->nf + (size_t)jb]);
        double sm = -mem + lim * tanh(eb * 210000 / lim), sh = lim * tanh(0.8 * eh * 210000 / lim) * CV_MIN(ramp * 2, 1);
        double vm = sqrt(sm * sm - sm * sh + sh * sh);
        double kk = 1 / pow(1 + pow(vm / lim, 6), 1. / 6);
        double tv[3] = { c * sin(th) * k.nx, ct, c * sin(th) * k.nz }, th3[3] = { A * k.tx + B * k.nx, 0, A * k.tz + B * k.nz };
        double tl = sqrt(tv[0] * tv[0] + tv[1] * tv[1] + tv[2] * tv[2]), hl = sqrt(th3[0] * th3[0] + th3[2] * th3[2]), dp = 0;
        for (int j = 0; j < 3; j++) { tv[j] /= tl; th3[j] /= hl; dp += tv[j] * th3[j]; }
        for (int j = 0; j < 3; j++) th3[j] -= dp * tv[j];       /* across the legs, so the two stresses are the principal ones */
        float* o = out + 6 * (size_t)i;
        for (int j = 0; j < 6; j++) o[j] = 0;
        cv_s_uniaxial(sm * kk, tv, o);
        cv_s_uniaxial(sh * kk, th3, o);
    }
}

const cv_sample cv_sample_crush = {
    .id = "crush", .name = "Crushed tube",
    .shows = "A thin tube crushed between plates: folds form one after another, with large deformation, plastic strain and a force wave.",
    .par = {
        { "side", "width (mm)", 60, 30, 120, 1, "Outer width of the tube (the diameter of a round one)" },
        { "height", "height (mm)", 200, 100, 400, 1, "Length of the tube" },
        { "wall", "wall (mm)", 2, 1, 5, 0.5, "Thickness of the wall" },
        { "corner", "corner radius (mm)", 6, 2, 60, 1, "Corner radius of the square; from about three quarters of the half width on it is a round tube" },
        { "stroke", "stroke (% of the height)", 65, 30, 85, 1, "How far the top plate goes down (limited by how closely the folds can close)" },
        { "folds", "folds", 6, 2, 12, 1, "Number of lobes the wall folds into (the square tube needs a few more when it is tall)" },
        { "elems", "elements (thousands)", 100, 20, 300, 1, "Size of the mesh" },
        { "incs", "increments", 100, 10, 300, 1, "Frames of the result" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "PE", .comp = "PE", .true_scale = true, .play = true,
};
