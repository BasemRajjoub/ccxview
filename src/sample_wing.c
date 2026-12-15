/* sample_wing.c -- an aircraft wing box, swept and tapered, bent by a gust. Mixed elements:
   skins, spar webs and ribs are shell quads (FRD 9); stringers and spar caps are beams (11).
   Span along X, chord along Z (the leading edge forward, -Z), up is Y.

   Geometry: one chordwise grid of the cambered airfoil (nose and trailing edge closed, the spar
   lines are grid lines) times one spanwise grid (the rib stations are grid lines), so everything
   shares nodes. A rib is four mapped patches round an oval lightening hole. With `open` the
   upper skin is left out between the spars over the middle third of the bays: ribs, stringers
   and the lower skin show.
   Fields: the load factor follows a gust (up, overshoot, settle). The wing bends as an
   inextensible tapered cantilever under an elliptic lift (the span's projection shortens, the
   sections turn), with wash-out twist. Stress: bending (upper skin compression, lower tension,
   a plateau from the root to the kink at 30 % span), shear in the spar webs, rib stress with
   the hole's concentration. All in global axes. */
#include "sample.h"
#include <math.h>

enum { P_SPAN, P_CHORD, P_TAPER, P_SWEEP, P_RIBS, P_G, P_OPEN, P_FINE, P_INCS };
#define PI  3.141592653589793
#define XF  0.18                         /* front and rear spar, chord fractions */
#define XR  0.62
#define NT  1024                         /* table samples */
#define HOLE_P 0.25                      /* the rib hole's half size, of the rib's width and height */
#define HOLE_Q 0.27

typedef struct {
    double span, c0, taper, tn, g;       /* tn: tan(sweep) */
    int ribs, ns, nle, nbox, nte, nw, nr, M, NS, bays, cut0, cut1, ni;
    bool open;
    float tab[6][NT + 1];                /* phi, then the integrals of phi .. phi^5: the bending curve, see bend_tables */
} wgeo;

static void dims(const double* q, wgeo* w) {
    double f = q[P_FINE] / 100;
    w->span = q[P_SPAN]; w->c0 = q[P_CHORD]; w->taper = q[P_TAPER] / 100; w->tn = tan(q[P_SWEEP] * PI / 180); w->g = q[P_G];
    w->ribs = (int)q[P_RIBS]; w->open = q[P_OPEN] > 0.5; w->ni = (int)q[P_INCS];
    w->nle = CV_MAX((int)floor(20 * f + 0.5), 4); w->nbox = CV_MAX((int)floor(64 * f + 0.5), 8);
    w->nte = CV_MAX((int)floor(28 * f + 0.5), 4); w->ns = CV_MAX((int)floor(32 * f + 0.5), 3);
    w->nw = CV_MAX((int)floor(24 * f + 0.5), 6); w->nr = CV_MAX((int)floor(12 * f + 0.5), 4);
    w->M = w->nle + w->nbox + w->nte; w->bays = w->ribs - 1; w->NS = w->bays * w->ns;
    w->cut0 = w->bays / 3; w->cut1 = w->bays - w->bays / 3;                 /* the open bays */
}
#define NSTR 5                           /* stringers per skin */
static uint64_t count(const double* q) {
    wgeo g, *w = &g;
    dims(q, w);
    uint64_t skin = 2 * (uint64_t)w->M * (uint64_t)w->NS - (w->open ? (uint64_t)w->nbox * (uint64_t)(w->cut1 - w->cut0) * (uint64_t)w->ns : 0);
    return skin + 2 * (uint64_t)w->nw * (uint64_t)w->NS + (uint64_t)w->ribs * (uint64_t)(2 * (w->nbox + w->nw) * w->nr) + (uint64_t)(2 * NSTR + 4) * (uint64_t)w->NS;
}

/* ---- the section ---- */
static double chord(const wgeo* w, double s) { return w->c0 * (1 - (1 - w->taper) * s); }
static double thick(double x) { return 5 * (0.2969 * sqrt(x) - 0.126 * x - 0.3516 * x * x + 0.2843 * x * x * x - 0.1036 * x * x * x * x); }
static double camber(double x) { return x < 0.4 ? 0.02 / 0.16 * (0.8 * x - x * x) : 0.02 / 0.36 * (0.2 + 0.8 * x - x * x); }
static double trat(double s) { return 0.15 - 0.045 * s; }                    /* thickness ratio, root to tip */
static void sect(const wgeo* w, double s, double xi, double* yu, double* yl) {
    double c = chord(w, s), t = thick(xi) * trat(s), m = camber(xi);
    *yu = (m + t) * c; *yl = (m - t) * c;
}
static double xi_at(const wgeo* w, int k) {
    if (k <= w->nle) { double a = sin(PI / 2 * k / w->nle); return XF * a * a; }
    if (k <= w->nle + w->nbox) return XF + (XR - XF) * (k - w->nle) / w->nbox;
    return XR + (1 - XR) * (k - w->nle - w->nbox) / w->nte;
}

/* ---- building ---- */
typedef struct { cv_sb* b; const wgeo* w; uint32_t* sk; uint32_t* wb; uint32_t* rn; } bctx;

static uint32_t mk(bctx* c, double x, double xi, double y) {
    return cv_sb_node(c->b, x, y, x * c->w->tn + xi * chord(c->w, x / c->w->span), NULL, 1);
}
static uint32_t skin(bctx* c, int surf, int k, int j) {                    /* a skin node, made when first asked for */
    const wgeo* w = c->w;
    if (k == 0 || k == w->M) surf = 0;                                      /* nose and tail are shared */
    uint32_t* id = &c->sk[((size_t)surf * (size_t)(w->M + 1) + (size_t)k) * (size_t)(w->NS + 1) + (size_t)j];
    if (*id == UINT32_MAX) {
        double x = w->span * j / w->NS, xi = xi_at(w, k), yu, yl;
        sect(w, x / w->span, xi, &yu, &yl);
        *id = mk(c, x, xi, surf ? yl : yu);
    }
    return *id;
}
static uint32_t web(bctx* c, int rear, int v, int j) {                       /* a spar web node, v 0 (lower skin) .. nw (upper) */
    const wgeo* w = c->w;
    int k = rear ? w->nle + w->nbox : w->nle;
    if (v == 0) return skin(c, 1, k, j);
    if (v == w->nw) return skin(c, 0, k, j);
    uint32_t* id = &c->wb[((size_t)rear * (size_t)(w->nw + 1) + (size_t)v) * (size_t)(w->NS + 1) + (size_t)j];
    if (*id == UINT32_MAX) {
        double x = w->span * j / w->NS, yu, yl;
        sect(w, x / w->span, rear ? XR : XF, &yu, &yl);
        *id = mk(c, x, rear ? XR : XF, yl + (yu - yl) * v / w->nw);
    }
    return *id;
}
static void quad(bctx* c, uint32_t a, uint32_t b, uint32_t d, uint32_t e, int mat, int grp) {
    uint32_t n[4] = { a, b, d, e };
    cv_sb_elem(c->b, 9, n, mat, grp);
}
static void beam(bctx* c, uint32_t a, uint32_t b, int grp) {
    uint32_t n[2] = { a, b };
    cv_sb_elem(c->b, 11, n, 1, grp);
}

/* the rib at span index j: four patches round the hole, s along the outer edge, r inwards */
static void hole_pt(int P, double s, double* p, double* q, double* o) {      /* the outer point, and the hole point, of patch P at s (0..1) */
    double ph = (-135 + 90 * P + 90 * s) * PI / 180;
    static const double bx[4][4] = { { 0, 0, 1, 0 }, { 1, 0, 0, 1 }, { 1, 1, -1, 0 }, { 0, 1, 0, -1 } };   /* start p, start q, dp, dq */
    o[0] = bx[P][0] + bx[P][2] * s; o[1] = bx[P][1] + bx[P][3] * s;
    *p = 0.5 + HOLE_P * cos(ph); *q = 0.5 + HOLE_Q * sin(ph);
}
static uint32_t rib_node(bctx* c, int j, int P, int i, int l) {
    const wgeo* w = c->w;
    int n = P & 1 ? w->nw : w->nbox;
    if (i == n) { P = (P + 1) & 3; i = 0; n = P & 1 ? w->nw : w->nbox; }
    if (l == 0) {
        int k0 = w->nle;
        switch (P) {
        case 0: return skin(c, 1, k0 + i, j);
        case 1: return web(c, 1, i, j);
        case 2: return skin(c, 0, k0 + w->nbox - i, j);
        default: return web(c, 0, w->nw - i, j);
        }
    }
    uint32_t* id = &c->rn[((size_t)P * (size_t)(w->nbox + 1) + (size_t)i) * (size_t)(w->nr + 1) + (size_t)l];
    if (*id == UINT32_MAX) {
        double p, q, o[2], s = (double)i / n, f = (double)l / w->nr, x = w->span * j / w->NS;
        hole_pt(P, s, &p, &q, o);
        double pp = o[0] + (p - o[0]) * f, qq = o[1] + (q - o[1]) * f, xi = XF + (XR - XF) * pp, yu, yl;
        sect(w, x / w->span, xi, &yu, &yl);
        *id = mk(c, x, xi, yl + (yu - yl) * qq);
    }
    return *id;
}

static void bend_tables(wgeo* w);

static bool build(cv_sb* b) {
    wgeo* w = calloc(1, sizeof *w);
    if (!w) { b->oom = true; return false; }
    dims(b->p, w);
    b->user = w;
    bend_tables(w);
    size_t nsk = 2 * (size_t)(w->M + 1) * (size_t)(w->NS + 1), nwb = 2 * (size_t)(w->nw + 1) * (size_t)(w->NS + 1), nrn = 4 * (size_t)(w->nbox + 1) * (size_t)(w->nr + 1);
    bctx c = { b, w, malloc(nsk * 4), malloc(nwb * 4), malloc(nrn * 4) };
    if (!c.sk || !c.wb || !c.rn) { free(c.sk); free(c.wb); free(c.rn); b->oom = true; return false; }
    memset(c.sk, 0xFF, nsk * 4); memset(c.wb, 0xFF, nwb * 4);
    int kf = w->nle, kr = w->nle + w->nbox;
    uint32_t e0 = 0;
    for (int surf = 0; surf < 2; surf++) {                                   /* upper, then lower skin */
        e0 = (uint32_t)b->etype.n;
        for (int k = 0; k < w->M; k++) for (int j = 0; j < w->NS; j++) {
            if (surf == 0 && w->open && k >= kf && k < kr && j / w->ns >= w->cut0 && j / w->ns < w->cut1) continue;
            uint32_t a = skin(&c, surf, k, j), d = skin(&c, surf, k + 1, j), e = skin(&c, surf, k + 1, j + 1), f = skin(&c, surf, k, j + 1);
            if (surf == 0) quad(&c, a, d, e, f, 1, 1); else quad(&c, a, f, e, d, 1, 2);
        }
        cv_sb_elset(b, surf ? "SKIN_LOWER" : "SKIN_UPPER", e0, (uint32_t)b->etype.n - e0);
    }
    e0 = (uint32_t)b->etype.n;
    for (int rear = 0; rear < 2; rear++) for (int v = 0; v < w->nw; v++) for (int j = 0; j < w->NS; j++)
        quad(&c, web(&c, rear, v, j), web(&c, rear, v + 1, j), web(&c, rear, v + 1, j + 1), web(&c, rear, v, j + 1), 1, 3);
    cv_sb_elset(b, "SPARS", e0, (uint32_t)b->etype.n - e0);
    e0 = (uint32_t)b->etype.n;
    for (int r = 0; r < w->ribs; r++) {
        memset(c.rn, 0xFF, nrn * 4);
        for (int P = 0; P < 4; P++) for (int i = 0; i < (P & 1 ? w->nw : w->nbox); i++) for (int l = 0; l < w->nr; l++)
            quad(&c, rib_node(&c, r * w->ns, P, i, l), rib_node(&c, r * w->ns, P, i + 1, l), rib_node(&c, r * w->ns, P, i + 1, l + 1), rib_node(&c, r * w->ns, P, i, l + 1), 2, 4);
    }
    cv_sb_elset(b, "RIBS", e0, (uint32_t)b->etype.n - e0);
    e0 = (uint32_t)b->etype.n;
    for (int surf = 0; surf < 2; surf++) for (int m = 1; m <= NSTR; m++) for (int j = 0; j < w->NS; j++)
        beam(&c, skin(&c, surf, kf + w->nbox * m / (NSTR + 1), j), skin(&c, surf, kf + w->nbox * m / (NSTR + 1), j + 1), 5);
    cv_sb_elset(b, "STRINGERS", e0, (uint32_t)b->etype.n - e0);
    e0 = (uint32_t)b->etype.n;
    for (int k = 0; k < 2; k++) for (int surf = 0; surf < 2; surf++) for (int j = 0; j < w->NS; j++)
        beam(&c, skin(&c, surf, k ? kr : kf, j), skin(&c, surf, k ? kr : kf, j + 1), 6);
    cv_sb_elset(b, "SPAR_CAPS", e0, (uint32_t)b->etype.n - e0);

    /* the root is held at a thinned set of nodes; the lift acts at three points of each rib's lower skin */
    char nm[24];
    for (int k = 0; k <= w->M; k += CV_MAX(w->M / 24, 1)) { cv_sb_nset(b, "ROOT", skin(&c, 0, k, 0)); cv_sb_nset(b, "ROOT", skin(&c, 1, k, 0)); }
    for (int v = 0; v <= w->nw; v += CV_MAX(w->nw / 4, 1)) { cv_sb_nset(b, "ROOT", web(&c, 0, v, 0)); cv_sb_nset(b, "ROOT", web(&c, 1, v, 0)); }
    double wt[64], wsum = 0, lift = 2.4e5 * w->g;
    for (int r = 0; r < w->ribs; r++) {
        double s = (double)r / (w->ribs - 1), edge = (r == 0 || r == w->ribs - 1) ? 0.5 : 1;
        wt[r] = sqrt(CV_MAX(1 - s * s, 0)) * edge; wsum += wt[r];
        snprintf(nm, sizeof nm, "LIFT%02d", r);
        for (int m = 1; m <= 3; m++) cv_sb_nset(b, nm, skin(&c, 1, kf + w->nbox * m / 4, r * w->ns));
    }
    free(c.sk); free(c.wb); free(c.rn);
    if (b->oom) return false;
    for (int i = 1; i <= w->ni; i++) {
        cv_sb_step(b, 1, i, (double)i / w->ni, 0);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
    }
    cv_sb_deck(b, "*MATERIAL, NAME=AL7075\n*ELASTIC\n71700., 0.33\n*DENSITY\n2.81E-9\n"
                  "*MATERIAL, NAME=AL2024\n*ELASTIC\n73100., 0.33\n*DENSITY\n2.78E-9\n"
                  "*SHELL SECTION, ELSET=SKIN_UPPER, MATERIAL=AL7075\n4.5\n*SHELL SECTION, ELSET=SKIN_LOWER, MATERIAL=AL7075\n4.\n"
                  "*SHELL SECTION, ELSET=SPARS, MATERIAL=AL7075\n6.\n*SHELL SECTION, ELSET=RIBS, MATERIAL=AL2024\n3.\n"
                  "*BEAM SECTION, ELSET=STRINGERS, MATERIAL=AL7075, SECTION=RECT\n30., 20.\n0., 1., 0.\n"
                  "*BEAM SECTION, ELSET=SPAR_CAPS, MATERIAL=AL7075, SECTION=RECT\n60., 40.\n0., 0., 1.\n"
                  "*BOUNDARY\nROOT, 1, 6\n*STEP, NLGEOM, INC=1000\n*STATIC\n%.4f, 1.\n*CLOAD\n", 1.0 / w->ni);
    for (int r = 0; r < w->ribs; r++) {
        snprintf(nm, sizeof nm, "LIFT%02d", r);
        cv_sb_deck(b, "%s, 2, %.1f\n", nm, lift * wt[r] / wsum / 3);
    }
    cv_sb_deck(b, "*NODE FILE\nU\n*EL FILE\nS\n*END STEP\n");
    return !b->oom;
}

/* ---- the bending curve ----
   Lift is elliptic, so the bending moment is M(s) = w0 b^2 m(s); the curvature goes with M / I, I falling with the
   chord cubed, the thickness squared and a thinner skin outboard. The unit curve phi1(s) (slope, mean 1) and its
   integrals are tabulated: the deflected shape of an inextensible beam then follows by series in the amplitude. */
static double mom(double s) { double r = sqrt(CV_MAX(1 - s * s, 0)); return (r * r * r / 3 - s * (PI / 4 - (s * r + asin(s)) / 2)) * 3; }   /* 1 at the root */
static double tsk(double s) { return 0.75 + 0.25 * (1 - cv_s_smooth(0.12, 0.5, s)); }
static double inertia(const wgeo* w, double s) {
    double c = chord(w, s) / w->c0, t = trat(s) / trat(0);
    return c * c * c * t * t * tsk(s);
}
static double kappa(const wgeo* w, double s) { return mom(s) / inertia(w, s) * (1 + 0.12 * exp(-(s - 0.3) * (s - 0.3) / 0.0064)); }

static void bend_tables(wgeo* w) {
    double ph[NT + 1], I[5] = { 0 }, ds = 1.0 / NT;
    ph[0] = 0;
    for (int i = 1; i <= NT; i++) ph[i] = ph[i - 1] + 0.5 * ds * (kappa(w, (i - 1) * ds) + kappa(w, i * ds));
    double norm = 0;
    for (int i = 1; i <= NT; i++) norm += 0.5 * ds * (ph[i - 1] + ph[i]);
    for (int i = 0; i <= NT; i++) ph[i] /= norm;
    w->tab[0][0] = 0;
    for (int t = 1; t < 6; t++) w->tab[t][0] = 0;
    for (int i = 1; i <= NT; i++) {
        double a = ph[i - 1], b = ph[i];
        w->tab[0][i] = (float)b;
        double pw[5] = { 0.5 * (a + b), 0.5 * (a * a + b * b), 0.5 * (a * a * a + b * b * b), 0.5 * (a * a * a * a + b * b * b * b), 0.5 * (a * a * a * a * a + b * b * b * b * b) };
        for (int t = 0; t < 5; t++) { I[t] += pw[t] * ds; w->tab[t + 1][i] = (float)I[t]; }
    }
}
static double lookup(const wgeo* w, int t, double s) {
    double u = CV_MAX(0, CV_MIN(s, 1)) * NT;
    int i = CV_MIN((int)u, NT - 1);
    return w->tab[t][i] + (w->tab[t][i + 1] - w->tab[t][i]) * (u - i);
}

/* ---- results ---- */
static double gust(double tau) {                  /* the response to a sharp gust: up, overshoot, settle (0 .. ~1) */
    double z = 0.5, wn = 6.5, wd = wn * sqrt(1 - z * z);
    return 1 - exp(-z * wn * tau) * (cos(wd * tau) + z / sqrt(1 - z * z) * sin(wd * tau));
}

static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    const wgeo* w = b->user;
    double tau = (step + 1.0) / w->ni, n = 1 + (w->g - 1) * gust(tau), amp = 0.04 * n;       /* 0.04 n of the span at the tip: 10 % at 2.5 g */
    double tip = n / 2.5, wash = -3.5 * PI / 180 * tip, bay = w->span / w->bays;
    for (uint32_t i = i0; i < i1; i++) {
        const float* X = b->xyz + 3 * (size_t)i;
        double x = X[0], y = X[1], z = X[2], s = CV_MAX(CV_MIN(x / w->span, 1), 0), c = chord(w, s);
        double zea = x * w->tn + 0.4 * c, yna = camber(0.4) * c, dz = z - zea, dy = y - yna;
        if (field == 0) {
            double al = wash * pow(s, 1.4), ty = dy * cos(al) - dz * sin(al), tz = dy * sin(al) + dz * cos(al);   /* the section twists about the elastic axis */
            double ph = amp * lookup(w, 0, s), A2 = amp * amp, A4 = A2 * A2;
            double xs = s - A2 / 2 * lookup(w, 2, s) + A4 / 24 * lookup(w, 4, s);        /* inextensible: the span's projection shortens */
            double ys = amp * lookup(w, 1, s) - A2 * amp / 6 * lookup(w, 3, s) + A4 * amp / 120 * lookup(w, 5, s);
            float* o = out + 3 * (size_t)i;
            o[0] = (float)(w->span * xs - ty * sin(ph) - x);
            o[1] = (float)(w->span * ys + ty * cos(ph) - dy);
            o[2] = (float)(tz - dz);
            continue;
        }
        double xi = CV_MAX(CV_MIN((z - x * w->tn) / c, 1), 0), yu, yl, r = sqrt(CV_MAX(1 - s * s, 0));
        sect(w, s, xi, &yu, &yl);
        double hb = 0.4855 * trat(s) * c;                                            /* half the box height: the skin's distance from the axis */
        double sx = -260 * tip * kappa(w, s) * (dy / hb) * (1 + 0.35 * exp(-x / (0.04 * w->span)));
        float* o = out + 6 * (size_t)i;
        for (int k = 0; k < 6; k++) o[k] = 0;
        o[0] = (float)sx; o[2] = (float)(0.08 * sx);
        o[5] = (float)(30 * tip * (1 - s) * (1 - s));                                /* skin shear from the torque */
        if (fabs(xi - XF) < 1e-3 || fabs(xi - XR) < 1e-3) {                          /* the webs carry the shear: parabolic, zero at the skins */
            double yr = (y - (yu + yl) / 2) / CV_MAX((yu - yl) / 2, 1e-6), vr = (PI / 4 - (s * r + asin(s)) / 2) / (PI / 4);
            o[3] = (float)((fabs(xi - XF) < 1e-3 ? 0.6 : 0.4) * 190 * tip * vr * CV_MAX(1 - yr * yr, 0));
        }
        double j = floor(x / bay + 0.5);
        if (fabs(x - j * bay) < 0.05 && xi > XF && xi < XR) {                        /* a rib: stress round the hole, larger at its ends */
            double p = (xi - XF) / (XR - XF), q = (y - yl) / CV_MAX(yu - yl, 1e-6), dp = (p - 0.5) / HOLE_P, dq = (q - 0.5) / HOLE_Q, d = sqrt(dp * dp + dq * dq);
            double win = sqrt(CV_MAX(4 * p * (1 - p), 0) * CV_MAX(4 * q * (1 - q), 0));
            if (d > 1e-6 && win > 0) {
                double gz = dp / HOLE_P / ((XR - XF) * c), gy = dq / HOLE_Q / (yu - yl), dir[3] = { 0, gz, -gy };
                cv_s_uniaxial(70 * tip * win * (1 + 2.2 * exp(-3.5 * CV_MAX(d - 1, 0))), dir, o);
            }
        }
    }
}

const cv_sample cv_sample_wing = {
    .id = "wing", .name = "Wing box",
    .shows = "A swept wing box of shells and beams, bent by a gust: hide the skin to see ribs, spars and stringers.",
    .par = {
        { "span", "span (mm)", 15000, 8000, 30000, 100, "Half span, root to tip" },
        { "chord", "root chord (mm)", 3000, 1500, 6000, 50, "Chord at the root" },
        { "taper", "tip chord (% of root)", 40, 25, 100, 1, "Taper ratio" },
        { "sweep", "sweep (deg)", 25, 0, 45, 1, "Leading edge sweep back" },
        { "ribs", "ribs", 16, 6, 30, 1, "Ribs, root and tip included" },
        { "g", "load factor (g)", 2.5, 1.5, 4, 0.1, "Load factor the gust ends at" },
        { "open", "open upper skin (0 or 1)", 1, 0, 1, 1, "Leave the upper skin out over the middle third of the span between the spars" },
        { "fine", "mesh fineness (%)", 100, 50, 150, 1, "Scales the element size: 100 is about 170 thousand elements" },
        { "incs", "increments", 15, 5, 60, 1, "Frames of the gust" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "STRESS", .comp = "von Mises", .true_scale = true, .play = true,
};
