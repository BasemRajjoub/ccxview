/* sample_lattice.c -- the stress test: a 3D printed gyroid lattice between two plates,
   crushed. Walls everywhere, so unlike a solid block of the same size most of its
   elements are on the surface and have to be drawn.

   The sheet gyroid |g| < t on a grid of cubes, each split into six tets; the tets the wall's
   surface passes through are cut along it into tets, wedges and pyramids, and grid nodes
   close to it are moved onto it first, so no piece gets too thin. Height along Y.
   q: g / t (-1 .. 1 through the wall), 1 in the plates (else 0), the relative density there. */
#include "sample.h"
#include <math.h>

enum { P_ELEMS, P_CELLS, P_DENS, P_GRADE, P_CRUSH, P_INCS };
#define SIDE  40.0                       /* mm */
#define PLATE 0.03                       /* each end plate, of the height */
#define SURF  11.5
#define TAU   6.283185307179586

/* elements of a grid of n^3 cubes: six a full cube, and the extra pieces along the surface (fitted) */
static double made(const double* p, double n) {
    double pl = 2 * CV_MAX(floor(PLATE * n + 0.5), 1) / n, v = pl + (1 - pl) * p[P_DENS] / 100;
    return 6 * v * n * n * n + SURF * p[P_CELLS] * n * n;
}
static int grid(const double* p) {
    int n = (int)(14 * p[P_CELLS]);                     /* a cell needs so many to be one */
    while (n < 400 && made(p, n + 1) <= p[P_ELEMS] * 1000) n++;
    return n;
}
static uint64_t count(const double* p) { return (uint64_t)made(p, grid(p)); }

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

typedef struct {
    cv_sb* b;
    int n, m, plate;
    double h;
    float* f;                   /* per grid point: > 0 in the wall, 0 on its surface, < 0 outside */
    float* x;                   /* its place */
    uint32_t* at;               /* its node */
    uint32_t* cut[8];           /* the node on the edge to the point d (bits: +x +y +z) further */
} mesh;

static uint32_t add_node(mesh* M, const double x[3]) {
    const double* p = M->b->p;
    double u[3] = { x[0] / SIDE, x[1] / SIDE, x[2] / SIDE }, t = wall(p, u[1]), lo = (double)M->plate / M->n;
    float q[4] = { (float)CV_MAX(-1, CV_MIN(1, gyroid(p[P_CELLS], u, NULL) / t)), u[1] < lo + 1e-5 || u[1] > 1 - lo - 1e-5, (float)(t / 1.53), 0 };
    return cv_sb_node(M->b, x[0], x[1], x[2], q, 1);
}
static uint32_t grid_node(mesh* M, uint32_t i) {
    if (M->at[i] == UINT32_MAX) M->at[i] = add_node(M, (double[3]){ M->x[3 * (size_t)i], M->x[3 * (size_t)i + 1], M->x[3 * (size_t)i + 2] });
    return M->at[i];
}
/* where the surface crosses the edge between grid points i and j, j further by d */
static uint32_t cut_node(mesh* M, uint32_t i, uint32_t j, int d) {
    uint32_t* c = &M->cut[d][i];
    if (*c == UINT32_MAX) {
        double s = M->f[i] / (double)(M->f[i] - M->f[j]), x[3];
        for (int k = 0; k < 3; k++) x[k] = M->x[3 * (size_t)i + k] + s * ((double)M->x[3 * (size_t)j + k] - M->x[3 * (size_t)i + k]);
        *c = add_node(M, x);
    }
    return *c;
}

static double vol(const cv_sb* b, uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3) {
    const float* x = b->vxyz.a, *p = x + 3 * (size_t)i0, *q[3] = { x + 3 * (size_t)i1, x + 3 * (size_t)i2, x + 3 * (size_t)i3 };
    double d[3][3];
    for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) d[r][k] = (double)q[r][k] - p[k];
    return d[0][0] * (d[1][1] * d[2][2] - d[1][2] * d[2][1]) - d[0][1] * (d[1][0] * d[2][2] - d[1][2] * d[2][0])
         + d[0][2] * (d[1][0] * d[2][1] - d[1][1] * d[2][0]);
}
static void add_tet(cv_sb* b, uint32_t i, uint32_t j, uint32_t k, uint32_t l, int g) {
    bool r = vol(b, i, j, k, l) > 0;
    cv_sb_elem(b, 3, (uint32_t[4]){ i, r ? j : k, r ? k : j, l }, g, g);
}

/* the part of one tet inside the wall; v: its grid points, w[k]: corner k as bits */
static void add_part(mesh* M, const uint32_t v[4], const int w[4], int g) {
    int pos[4], zer[4], neg[4], np = 0, nz = 0, nn = 0;
    for (int k = 0; k < 4; k++) {
        float f = M->f[v[k]];
        if (f > 0) pos[np++] = k; else if (f < 0) neg[nn++] = k; else zer[nz++] = k;
    }
    if (!np) return;
    cv_sb* b = M->b;
    uint32_t P[4] = { 0, 0, 0, 0 }, Z[4] = { 0, 0, 0, 0 }, c[4][4];
    for (int i = 0; i < np; i++) P[i] = grid_node(M, v[pos[i]]);
    for (int i = 0; i < nz; i++) Z[i] = grid_node(M, v[zer[i]]);
    for (int i = 0; i < np; i++) for (int j = 0; j < nn; j++) {
        int a = pos[i], e = neg[j];                        /* the corners of a tet follow each other: a < e, e is further */
        c[i][j] = a < e ? cut_node(M, v[a], v[e], w[a] ^ w[e]) : cut_node(M, v[e], v[a], w[a] ^ w[e]);
    }
    if (b->oom) return;
    if (!nn) { uint32_t q[4]; int n = 0; for (int i = 0; i < np; i++) q[n++] = P[i]; for (int i = 0; i < nz; i++) q[n++] = Z[i]; add_tet(b, q[0], q[1], q[2], q[3], g); }
    else if (np == 1) { uint32_t q[3]; int n = 0; for (int i = 0; i < nn; i++) q[n++] = c[0][i]; for (int i = 0; i < nz; i++) q[n++] = Z[i]; add_tet(b, P[0], q[0], q[1], q[2], g); }
    else if (np == 2 && nz) {                              /* a pyramid, its apex Z: a Hex8 with four corners in one */
        bool r = vol(b, P[0], P[1], c[0][0], Z[0]) > 0;
        uint32_t q[8] = { P[0], r ? P[1] : c[0][0], c[1][0], r ? c[0][0] : P[1], Z[0], Z[0], Z[0], Z[0] };
        cv_sb_elem(b, 1, q, g, g);
    } else {                                               /* a wedge */
        uint32_t q[6];
        if (np == 2) { q[0] = P[0]; q[1] = c[0][0]; q[2] = c[0][1]; q[3] = P[1]; q[4] = c[1][0]; q[5] = c[1][1]; }
        else for (int i = 0; i < 3; i++) { q[i] = P[i]; q[3 + i] = c[i][0]; }
        if (vol(b, q[0], q[1], q[2], q[3]) < 0) { uint32_t t = q[1]; q[1] = q[2]; q[2] = t; t = q[4]; q[4] = q[5]; q[5] = t; }
        cv_sb_elem(b, 2, q, g, g);
    }
}

/* the wall's function at the grid points, those near its surface moved onto it */
static void field_of(mesh* M) {
    const double* p = M->b->p;
    double cells = p[P_CELLS], unit = TAU * cells * M->h / SIDE;        /* g changes by about this from point to point */
    int m = M->m;
    for (int k = 0; k < m; k++) for (int j = 0; j < m; j++) for (int i = 0; i < m; i++) {
        size_t a = ((size_t)k * (size_t)m + (size_t)j) * (size_t)m + (size_t)i;
        int ix[3] = { i, j, k };
        double u[3] = { (double)i / M->n, (double)j / M->n, (double)k / M->n }, g[3], v = gyroid(cells, u, g), t = wall(p, u[1]);
        double f = t - fabs(v), pl = CV_MAX(M->plate - j, j - (M->n - M->plate)) * unit;      /* 0 on the plate's face */
        if (pl >= f) f = pl;
        else {
            for (int c = 0; c < 3; c++) if (ix[c] == 0 || ix[c] == M->n) g[c] = 0;             /* stays on the cube's sides */
            if (pl == 0) g[1] = 0;
            double g2 = g[0] * g[0] + g[1] * g[1] + g[2] * g[2], s = v > 0 ? f / CV_MAX(g2, 1e-9) : -f / CV_MAX(g2, 1e-9);
            if (pl < 0 && fabs(f) * SIDE < 0.2 * M->h * sqrt(g2)) { for (int c = 0; c < 3; c++) u[c] += s * g[c]; f = 0; }
        }
        M->f[a] = (float)f;
        for (int c = 0; c < 3; c++) M->x[3 * a + (size_t)c] = (float)(u[c] * SIDE);
    }
}

static bool build(cv_sb* b) {
    const double* p = b->p;
    int n = grid(p);
    mesh M = { b, n, n + 1, CV_MAX((int)floor(PLATE * n + 0.5), 1), SIDE / n, NULL, NULL, NULL, { NULL } };
    size_t m = (size_t)M.m, all = m * m * m;
    M.f = malloc(all * sizeof *M.f);
    M.x = malloc(all * 3 * sizeof *M.x);
    M.at = malloc(all * sizeof *M.at);
    bool ok = M.f && M.x && M.at;
    if (ok) memset(M.at, 0xFF, all * sizeof *M.at);
    for (int d = 1; d < 8 && ok; d++) {
        M.cut[d] = malloc(all * sizeof(uint32_t));
        ok = M.cut[d] != NULL;
        if (ok) memset(M.cut[d], 0xFF, all * sizeof(uint32_t));
    }
    uint32_t part[4] = { 0, 0, 0, 0 };                     /* where each of: bottom plate, lattice, top plate begins */
    if (ok) {
        static const int path[6][2] = { {1,2}, {1,4}, {2,1}, {2,4}, {4,1}, {4,2} };      /* corner 0, +a, +b, 7 */
        field_of(&M);
        for (int j = 0; j < n && !b->oom; j++) {           /* by height: the plates are element ranges */
            int g = j < M.plate || j >= n - M.plate ? 2 : 1;
            if (j == M.plate) part[1] = (uint32_t)b->etype.n;
            if (j == n - M.plate) part[2] = (uint32_t)b->etype.n;
            for (int k = 0; k < n; k++) for (int i = 0; i < n; i++) {
                size_t a = ((size_t)k * m + (size_t)j) * m + (size_t)i, step[8];
                bool in = false;
                for (int c = 0; c < 8; c++) { step[c] = a + (size_t)(c & 1) + (c & 2 ? m : 0) + (c & 4 ? m * m : 0); in |= M.f[step[c]] > 0; }
                for (int t = 0; t < 6 && in; t++) {
                    int w[4] = { 0, path[t][0], path[t][0] | path[t][1], 7 };
                    uint32_t v[4];
                    for (int c = 0; c < 4; c++) v[c] = (uint32_t)step[w[c]];
                    add_part(&M, v, w, g);
                }
            }
        }
        part[3] = (uint32_t)b->etype.n;
        int every = CV_MAX(n / 8, 1);                      /* the symbols of every node would hide the plate */
        for (int k = 0; k <= n && !b->oom; k += every) for (int i = 0; i <= n; i += every) {
            cv_sb_nset(b, "BOTTOM", M.at[(size_t)k * m * m + (size_t)i]);
            cv_sb_nset(b, "TOP", M.at[((size_t)k * m + (size_t)n) * m + (size_t)i]);
        }
    }
    free(M.f); free(M.x); free(M.at);
    for (int d = 1; d < 8; d++) free(M.cut[d]);
    if (!ok || b->oom) { b->oom = true; return false; }

    cv_sb_elset(b, "PLATE_BOTTOM", 0, part[1]);
    cv_sb_elset(b, "LATTICE", part[1], part[2] - part[1]);
    cv_sb_elset(b, "PLATE_TOP", part[2], part[3] - part[2]);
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
        { "elems", "elements (thousands)", 1000, 20, 8000, 1, "Size of the mesh: 1000 is a million elements. Many cells need a mesh of some size, whatever is set here" },
        { "cells", "cells along a side", 3, 1, 8, 1, "Gyroid cells along each side of the cube" },
        { "dens", "material (% of the volume)", 25, 12, 50, 1, "How much of the cube is wall" },
        { "grade", "grading (%)", 60, -100, 100, 1, "Thicker walls at the bottom than at the top; negative: the other way round" },
        { "crush", "crushed by (% of the height)", 25, 1, 40, 1, "How far the top plate comes down" },
        { "incs", "increments", 20, 2, 200, 1, "Frames of the result" },
    },
    .count = count, .build = build, .eval = eval,
    .field = "STRESS", .comp = "von Mises", .true_scale = true,
};
