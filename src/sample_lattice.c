/* sample_lattice.c -- the stress test: a 3D printed gyroid lattice between two plates,
   crushed. Walls everywhere, so unlike a solid block of the same size most of its
   elements are on the surface and have to be drawn.

   Voxels of the sheet gyroid |g| < t; the nodes on the walls are then moved onto the
   true surface, so they look smooth. The height is along Y (the voxels' k: the axes turned
   cyclically, which leaves the gyroid as it is). q: g / t (-1 .. 1 through the wall), 1 in the
   plates (else 0), the relative density there. */
#include "sample.h"
#include <math.h>

enum { P_ELEMS, P_CELLS, P_DENS, P_GRADE, P_CRUSH, P_INCS };
#define SIDE  40.0                       /* mm */
#define PLATE 0.03                       /* each end plate, of the height */
#define TAU   6.283185307179586

static double solid(const double* p) { return 2 * PLATE + (1 - 2 * PLATE) * p[P_DENS] / 100; }
static int grid(const double* p) { return (int)CV_MAX(ceil(cbrt(p[P_ELEMS] * 1000 / solid(p))), 8); }
static uint64_t count(const double* p) { double n = grid(p); return (uint64_t)(n * n * n * solid(p)); }

/* the wall's half thickness in g at height w (0..1): the share of space with |g| < t is close to t / 1.53 */
static double wall(const double* p, double w) { return 1.53 * p[P_DENS] / 100 * (1 + p[P_GRADE] / 100 * (0.5 - w)); }

static double gyroid(double c, const double x[3], double g[3]) {       /* x in 0..1, g its gradient there */
    double s[3], k[3];
    for (int i = 0; i < 3; i++) { s[i] = sin(TAU * c * x[i]); k[i] = cos(TAU * c * x[i]); }
    if (g) {
        g[0] = TAU * c * (k[0] * k[1] - s[2] * s[0]);
        g[1] = TAU * c * (k[1] * k[2] - s[0] * s[1]);
        g[2] = TAU * c * (k[2] * k[0] - s[1] * s[2]);
    }
    return s[0] * k[1] + s[1] * k[2] + s[2] * k[0];
}

/* the smallest corner volume of a hex over h^3 */
static double corner_min(const float* x, const uint32_t* c, double h) {
    static const uint8_t nb[8][3] = { {1,3,4}, {2,0,5}, {3,1,6}, {0,2,7}, {7,5,0}, {4,6,1}, {5,7,2}, {6,4,3} };
    double m = 1e30;
    for (int i = 0; i < 8; i++) {
        double d[3][3];
        for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) d[r][k] = (double)x[3 * (size_t)c[nb[i][r]] + k] - x[3 * (size_t)c[i] + k];
        double v = d[0][0] * (d[1][1] * d[2][2] - d[1][2] * d[2][1]) - d[0][1] * (d[1][0] * d[2][2] - d[1][2] * d[2][0])
                 + d[0][2] * (d[1][0] * d[2][1] - d[1][1] * d[2][0]);
        m = CV_MIN(m, v);
    }
    return m / (h * h * h);
}

static bool build(cv_sb* b) {
    const double* p = b->p;
    int n = grid(p), plate = CV_MAX((int)floor(PLATE * n + 0.5), 1);
    double h = SIDE / n, cells = p[P_CELLS];
    size_t m = (size_t)n + 1;
    uint32_t* at = malloc(m * m * m * sizeof *at);             /* grid point -> node */
    double* tr = malloc(2 * (size_t)n * sizeof *tr);           /* sin, cos at the voxel centres */
    uint64_t want = count(p);
    if (!at || !tr || !cv_reserve(b->conn, (size_t)(want * 8)) || !cv_reserve(b->vxyz, (size_t)(want * 5))) { free(at); free(tr); b->oom = true; return false; }
    memset(at, 0xFF, m * m * m * sizeof *at);
    for (int i = 0; i < n; i++) { double a = TAU * cells * (i + 0.5) / n; tr[2 * i] = sin(a); tr[2 * i + 1] = cos(a); }

    uint32_t plates[2] = { 0, 0 };
    uint32_t top0 = 0;
    for (int k = 0; k < n; k++) {
        bool pl = k < plate || k >= n - plate;
        double t = wall(p, (k + 0.5) / n);
        if (k == n - plate) top0 = (uint32_t)b->etype.n;
        for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
            double g = tr[2 * i] * tr[2 * j + 1] + tr[2 * j] * tr[2 * k + 1] + tr[2 * k] * tr[2 * i + 1];
            if (!pl && !(fabs(g) < t)) continue;
            static const uint8_t o[8][3] = { {0,0,0}, {1,0,0}, {1,1,0}, {0,1,0}, {0,0,1}, {1,0,1}, {1,1,1}, {0,1,1} };
            uint32_t c[8];
            for (int a = 0; a < 8; a++) {
                int x = i + o[a][0], y = j + o[a][1], z = k + o[a][2];
                uint32_t* id = &at[((size_t)z * m + (size_t)y) * m + (size_t)x];
                if (*id == UINT32_MAX) *id = cv_sb_node(b, y * h, z * h, x * h, NULL, 1);
                c[a] = *id;
            }
            cv_sb_elem(b, 1, c, pl ? 2 : 1, pl ? 2 : 1);
            if (pl) plates[k >= plate]++;
        }
        if (b->oom) break;
    }
    if (!b->oom) {
        int every = CV_MAX(n / 8, 1);                          /* the symbols of every node would hide the plate */
        for (int j = 0; j <= n; j += every) for (int i = 0; i <= n; i += every) {
            cv_sb_nset(b, "BOTTOM", at[(size_t)j * m + (size_t)i]);
            cv_sb_nset(b, "TOP", at[((size_t)n * m + (size_t)j) * m + (size_t)i]);
        }
    }
    free(at); free(tr);
    if (b->oom) return false;

    /* the nodes on the walls onto the surface, half an element at most; where that spoils an element, back again */
    uint32_t nn = b->n_nodes, ne = (uint32_t)b->etype.n;
    float* to = malloc((size_t)nn * 3 * sizeof *to);
    uint8_t* touch = calloc(nn, 1);                            /* elements around it: 8 is inside */
    if (!to || !touch) { free(to); free(touch); b->oom = true; return false; }
    for (size_t i = 0; i < b->conn.n; i++) touch[b->conn.a[i]]++;
    float* x = b->vxyz.a;
    for (uint32_t i = 0; i < nn; i++) {
        float* r = x + 3 * (size_t)i;
        double u[3] = { r[0] / SIDE, r[1] / SIDE, r[2] / SIDE }, g[3], t = wall(p, u[1]), v = gyroid(cells, u, g);
        bool pl = u[1] <= (double)plate / n + 1e-6 || u[1] >= 1 - (double)plate / n - 1e-6, side[3];
        int ns = 0;
        for (int k = 0; k < 3; k++) { side[k] = u[k] < 1e-6 || u[k] > 1 - 1e-6; ns += side[k]; }
        memcpy(to + 3 * (size_t)i, r, 3 * sizeof(float));
        if (!pl && touch[i] < (ns == 0 ? 8 : ns == 1 ? 4 : 2)) {
            for (int it = 0; it < 3; it++) {
                for (int k = 0; k < 3; k++) if (side[k]) g[k] = 0;
                double g2 = g[0] * g[0] + g[1] * g[1] + g[2] * g[2], f = v > 0 ? v - t : v + t;
                if (g2 < 1e-6) break;
                for (int k = 0; k < 3; k++) u[k] -= f * g[k] / g2;
                v = gyroid(cells, u, g);
            }
            double d2 = 0, d[3];
            for (int k = 0; k < 3; k++) { d[k] = u[k] * SIDE - r[k]; d2 += d[k] * d[k]; }
            double cut = sqrt(d2) > 0.5 * h ? 0.5 * h / sqrt(d2) : 1;
            for (int k = 0; k < 3; k++) to[3 * (size_t)i + k] = (float)(r[k] + cut * d[k]);
        }
        float* q = b->q.a + 4 * (size_t)i;
        q[0] = (float)CV_MAX(-1, CV_MIN(1, gyroid(cells, (double[3]){ r[0] / SIDE, r[1] / SIDE, r[2] / SIDE }, NULL) / t));
        q[1] = pl; q[2] = (float)(t / 1.53);
    }
    /* swap: x the moved positions, to the grid's */
    for (size_t i = 0; i < 3 * (size_t)nn; i++) { float v = x[i]; x[i] = to[i]; to[i] = v; }
    for (int it = 0; it < 8; it++) {
        uint32_t bad = 0;
        for (uint32_t e = 0; e < ne; e++) {
            const uint32_t* c = b->conn.a + 8 * (size_t)e;
            if (corner_min(x, c, h) >= 0.12) continue;
            bad++;
            for (int a = 0; a < 8; a++) for (int k = 0; k < 3; k++) {
                size_t i = 3 * (size_t)c[a] + (size_t)k;
                x[i] = it == 7 ? to[i] : 0.5f * (x[i] + to[i]);
            }
        }
        if (!bad) break;
    }
    free(to); free(touch);

    cv_sb_elset(b, "PLATE_BOTTOM", 0, plates[0]);
    cv_sb_elset(b, "PLATE_TOP", top0, plates[1]);
    int ni = (int)p[P_INCS];
    for (int s = 1; s <= ni; s++) {
        cv_sb_step(b, 1, s, (double)s / ni, 0);
        cv_sb_field(b, "DISP", "D1 D2 D3");
        cv_sb_field(b, "STRESS", "SXX SYY SZZ SXY SYZ SZX");
        cv_sb_field(b, "PE", "PE");
    }
    cv_sb_deck(b, "*MATERIAL, NAME=TI6AL4V\n*ELASTIC\n114000., 0.34\n*PLASTIC\n880., 0.\n1010., 0.1\n"
                  "*MATERIAL, NAME=STEEL\n*ELASTIC\n210000., 0.3\n"
                  "*STEP, NLGEOM, INC=1000\n*STATIC\n%.4f, 1.\n*BOUNDARY\nBOTTOM, 1, 3\nTOP, 1, 1\nTOP, 3, 3\nTOP, 2, 2, %.4f\n"
                  "*NODE FILE\nU\n*EL FILE\nS, PEEQ\n*END STEP\n", 1.0 / ni, -p[P_CRUSH] / 100 * SIDE);
    return true;
}

/* The cells fold layer by layer, the weakest (thinnest walls) first: how far the layer at
   height w (0..1 between the plates) has folded at time t, and the height lost up to w. */
static double fold(const double* p, int layer, double t) {
    int nl = (int)p[P_CELLS];
    double order = p[P_GRADE] >= 0 ? nl - 1 - layer : layer;        /* the top is the thin end */
    double el = 0.12, a = el + (1 - el) * order / nl * 0.9;
    return el * CV_MIN(t / el, 1) * 0.35 + (1 - el * 0.35) * cv_s_smooth(a, a + (1 - el) / nl * 1.6, t);
}
static double lost(const double* p, double w, double t) {
    int nl = (int)p[P_CELLS];
    double sum = 0, all = 0;
    for (int l = 0; l < nl; l++) {
        double z = CV_MAX(0, CV_MIN(1, w * nl - l));
        sum += fold(p, l, t) * (z - sin(TAU * z) / TAU);
        all += fold(p, l, 1);
    }
    return sum / all;
}

static void eval(const cv_sb* b, int step, int field, uint32_t i0, uint32_t i1, float* out) {
    const double* p = b->p;
    double t = (step + 1.0) / p[P_INCS], crush = p[P_CRUSH] / 100;
    int nl = (int)p[P_CELLS];
    for (uint32_t i = i0; i < i1; i++) {
        const float *x = b->xyz + 3 * (size_t)i, *q = b->q.a + 4 * (size_t)i;
        double u[3] = { x[0] / SIDE, x[1] / SIDE, x[2] / SIDE };
        double w = CV_MAX(0, CV_MIN(1, (u[1] - PLATE) / (1 - 2 * PLATE)));
        int l = CV_MIN((int)(w * nl), nl - 1);
        double f = fold(p, l, t), belly = sin(CV_MIN(w * nl - l, 1) * TAU / 2) * f;
        if (field == 0) {
            float* o = out + 3 * (size_t)i;
            double bow = crush * 0.5 * (1 - q[1]) * belly;
            o[0] = (float)(SIDE * bow * (u[0] - 0.5));
            o[1] = (float)(-SIDE * crush * lost(p, w, t));
            o[2] = (float)(SIDE * bow * (u[2] - 0.5));
            continue;
        }
        /* the load runs down the walls: along Y laid on the wall, larger where they are thin
           and where they turn away from it (bending: a sign change through the wall) */
        double g[3];
        gyroid(p[P_CELLS], u, g);
        double gn = sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
        if (gn < 1e-6) gn = 1;
        double ny = g[1] / gn, d[3] = { -ny * g[0] / gn, 1 - ny * ny, -ny * g[2] / gn };
        double steep = sqrt(CV_MAX(1 - ny * ny, 0)), lean = fabs(ny);
        double load = 70 * (CV_MIN(t / 0.12, 1) + 0.6 * t) / CV_MAX(q[2], 0.05);
        double mem = -load * (0.35 + 0.65 * steep), bend = load * (1.5 * lean * steep + 0.9 * belly) * q[0];
        double eq = fabs(mem) + fabs(bend), pe = CV_MAX(0, eq / 880 - 1) * 0.06 + 0.35 * crush * belly * (0.3 + 0.7 * fabs(q[0])) * f;
        if (field == 2) { out[i] = q[1] > 0 ? 0.f : (float)pe; continue; }
        double lim = 880 * (1 - exp(-eq / 880)) + 650 * CV_MIN(pe, 0.2), k = eq > 0 ? lim / eq : 0;
        float* o = out + 6 * (size_t)i;
        for (int c = 0; c < 6; c++) o[c] = 0;
        if (q[1] > 0) {                                   /* the plates: the mean pressure, some bending over the cells */
            double pr = 70 * t;
            o[0] = o[2] = (float)(pr * 1.2 * cv_s_noise(u[0] * 3, u[2] * 3, u[1]));
            o[1] = (float)-pr;
            continue;
        }
        if (steep > 1e-3) cv_s_uniaxial((mem + bend) * k, d, o);
        else { o[0] += (float)(bend * k); o[2] += (float)(bend * k); }
        double hoop[3] = { g[2] / gn, 0, -g[0] / gn };    /* across the load, in the wall */
        cv_s_uniaxial(-0.3 * mem * k, hoop, o);
    }
}

const cv_sample cv_sample_lattice = {
    .id = "lattice", .name = "Gyroid lattice",
    .shows = "The stress test: a 3D printed lattice, walls everywhere. Try 5 million elements, the clip plane, flying through it.",
    .par = {
        { "elems", "elements (thousands)", 1000, 20, 8000, 1, "Size of the mesh: 1000 is a million elements" },
        { "cells", "cells along a side", 4, 1, 10, 1, "Gyroid cells along each side of the cube" },
        { "dens", "material (% of the volume)", 25, 12, 50, 1, "How much of the cube is wall" },
        { "grade", "grading (%)", 60, -100, 100, 1, "Thicker walls at the bottom than at the top; negative: the other way round" },
        { "crush", "crushed by (% of the height)", 25, 1, 40, 1, "How far the top plate comes down" },
        { "incs", "increments", 20, 2, 200, 1, "Frames of the result" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "STRESS", .comp = "von Mises", .true_scale = true,
};
