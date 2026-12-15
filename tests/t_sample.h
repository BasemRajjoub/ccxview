/* t_sample.h -- the built-in samples (sample.h): paths, and for every one its mesh, its
   element count, its fields and its deck. */
#include "../src/sample.h"

static double ts_vol(const cv_frd* f, const uint32_t* c, int a, int b, int d, int e) {
    const float *p = f->xyz + 3 * (size_t)c[a], *q[3] = { f->xyz + 3 * (size_t)c[b], f->xyz + 3 * (size_t)c[d], f->xyz + 3 * (size_t)c[e] };
    double m[3][3];
    for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) m[r][k] = (double)q[r][k] - p[k];
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}
/* every corner of a solid element the right way round */
static bool ts_elem_ok(const cv_frd* f, uint32_t e) {
    static const uint8_t hex[8][4] = { {0,1,3,4}, {1,2,0,5}, {2,3,1,6}, {3,0,2,7}, {4,7,5,0}, {5,4,6,1}, {6,5,7,2}, {7,6,4,3} };
    static const uint8_t wed[6][4] = { {0,1,2,3}, {1,2,0,4}, {2,0,1,5}, {3,5,4,0}, {4,3,5,1}, {5,4,3,2} };
    const uint32_t* c = f->conn + f->eoff[e];
    int t = f->etype[e];
    uint32_t y[5];
    if (t == 1 && cv_hex_pyramid(c, y)) return ts_vol(f, y, 0, 1, 3, 4) > 0 && ts_vol(f, y, 1, 2, 0, 4) > 0;
    if (t == 1 || t == 4) { for (int i = 0; i < 8; i++) if (!(ts_vol(f, c, hex[i][0], hex[i][1], hex[i][2], hex[i][3]) > 0)) return false; }
    else if (t == 2 || t == 5) { for (int i = 0; i < 6; i++) if (!(ts_vol(f, c, wed[i][0], wed[i][1], wed[i][2], wed[i][3]) > 0)) return false; }
    else if (t == 3 || t == 6) return ts_vol(f, c, 0, 1, 2, 3) > 0;
    return true;
}

static void ts_one(const cv_sample* s, const double* p, bool deep) {
    char path[CV_SAMPLE_SPEC], err[256] = "";
    cv_sample_path(s, p, path, sizeof path);
    cv_frd f; cv_inp d;
    int before = g_fail;
    bool ok = cv_sample_build(path, &f, &d, err, sizeof err);
    CHECK(ok);
    if (!ok) { fprintf(stderr, "  %s: %s\n", path, err); return; }
    double want = (double)s->count(p);
    CHECK(fabs(want - f.n_elems) <= 0.15 * f.n_elems);
    uint32_t bad = 0, lone = 0;
    uint8_t* used = calloc(f.n_nodes, 1);
    for (uint32_t i = 0; i < f.eoff[f.n_elems]; i++) { if (f.conn[i] >= f.n_nodes) { bad++; continue; } used[f.conn[i]] = 1; }
    CHECK_EQ(bad, 0);
    if (!bad) for (uint32_t e = 0; e < f.n_elems; e++) bad += !ts_elem_ok(&f, e);
    CHECK_EQ(bad, 0);
    for (uint32_t i = 0; i < f.n_nodes; i++) lone += !used[i];
    CHECK(lone <= 50);                                  /* reference nodes only */
    free(used);
    CHECK(f.n_steps >= 1);
    CHECK_EQ(d.msgs.n, 0);
    for (size_t i = 0; i < d.msgs.n && i < 5; i++) fprintf(stderr, "  deck: %s\n", d.msgs.a[i].text);
    CHECK(d.nmats >= 1);
    CHECK(d.nbcs >= 1);
    /* every field at the first, a middle and the last increment: numbers (a contact field may
       leave nodes out), and not the same everywhere */
    bool found = false;
    for (int k = 0; k < 3 && deep; k++) {
        const cv_step* st = &f.steps[k == 0 ? 0 : k == 1 ? f.n_steps / 2 : f.n_steps - 1];
        for (int j = 0; j < st->nfields; j++) {
            const cv_field_desc* fd = &st->fields[j];
            if (s->field && !strcmp(fd->name, s->field)) found = true;
            size_t n = (size_t)f.n_nodes * (size_t)fd->ncomp, nan = 0, inf = 0;
            float* v = malloc(n * sizeof *v);
            cv_frd_read_field(&f, fd, v, NULL);
            float lo = 1e30f, hi = -1e30f;
            for (size_t i = 0; i < n; i++) {
                if (v[i] != v[i]) { nan++; continue; }
                if (fabsf(v[i]) > 1e15f) inf++;
                lo = CV_MIN(lo, v[i]); hi = CV_MAX(hi, v[i]);
            }
            CHECK_EQ(inf, 0);
            CHECK(nan < n);
            if (strcmp(fd->name, "CONTACT") && nan > (size_t)lone * (size_t)fd->ncomp) { CHECK_EQ(nan, lone * (size_t)fd->ncomp); fprintf(stderr, "  %s has no value at some nodes\n", fd->name); }
            if (k == 2) CHECK(hi > lo);
            free(v);
        }
    }
    if (deep && s->field) CHECK(found);
    if (g_fail != before) fprintf(stderr, "  ^ %s\n", path);
    cv_inp_free(&d); free(d.msgs.a);
    cv_frd_free(&f); free(f.msgs.a);
}

/* the plate's hole under a pull along X: a circle of radius a becomes the ellipse with the half axes
   a + 3k and a - k (the part of Kirsch's displacement along x over cos is the same all round) */
static void ts_plate(void) {
    cv_frd f; cv_inp d; char err[256] = "";
    if (!cv_sample_find("plate")->build) return;
    bool ok = cv_sample_build("sample:plate", &f, &d, err, sizeof err);
    CHECK(ok);
    if (!ok) return;
    float* v = malloc((size_t)f.n_nodes * 3 * sizeof *v);
    cv_frd_read_field(&f, &f.steps[f.n_steps / 2 - 1].fields[0], v, NULL);
    double lo[2] = { 1e30, 1e30 }, hi[2] = { -1e30, -1e30 };
    int n = 0;
    for (uint32_t i = 0; i < f.n_nodes; i++) {
        const float* x = f.xyz + 3 * (size_t)i;
        if (fabs(hypot(x[0], x[1]) - 10) > 1e-3) continue;
        n++;
        for (int k = 0; k < 2; k++) if (fabsf(x[k]) > 2) { double r = v[3 * (size_t)i + k] / x[k]; lo[k] = CV_MIN(lo[k], r); hi[k] = CV_MAX(hi[k], r); }
    }
    CHECK(n > 50);
    CHECK_NEAR(lo[0], hi[0], 0.01 * fabs(hi[0]));
    CHECK_NEAR(lo[1], hi[1], 0.01 * fabs(hi[0]));
    CHECK_NEAR(hi[0] / lo[1], -3, 0.25);
    free(v);
    cv_inp_free(&d); free(d.msgs.a);
    cv_frd_free(&f); free(f.msgs.a);
}

static void test_sample(void) {
    ts_plate();
    char err[256], t[CV_SAMPLE_SPEC];
    double p[CV_SAMPLE_PARAMS];
    const cv_sample* s = cv_sample_parse("sample:lattice:cells=5,elems=1e9", p, err, sizeof err);
    CHECK(s != NULL);
    if (s) {
        CHECK_NEAR(p[1], 5, 0);
        CHECK_NEAR(p[0], s->par[0].hi, 0);              /* clamped */
        cv_sample_path(s, p, t, sizeof t);
        CHECK(!strcmp(t, "sample:lattice:elems=8000,cells=5"));
    }
    CHECK(!cv_sample_parse("sample:nothing", p, err, sizeof err) && strstr(err, "lattice"));
    CHECK(!cv_sample_parse("sample:lattice:foo=3", p, err, sizeof err) && strstr(err, "foo"));
    CHECK(!cv_sample_parse("sample:lattice:cells=x", p, err, sizeof err));
    CHECK(!cv_sample_parse("model.frd", p, err, sizeof err));

    const char* only = getenv("SAMPLE");                /* SAMPLE=gears build/test_main */
    for (int i = 0; i < cv_sample_count(); i++) {
        s = cv_sample_at(i);
        if (!s->build || (only && strcmp(only, s->id))) continue;
        int np = cv_sample_npar(s);
        CHECK(s->name[0] && s->shows[0] && s->count && s->eval);
        snprintf(t, sizeof t, "sample:%s", s->id);
        CHECK(cv_sample_parse(t, p, err, sizeof err) == s);
        double q[CV_SAMPLE_PARAMS];
        if (!strcmp(s->id, "lattice")) { p[0] = 60; p[1] = 1; }       /* small: the sanitizers are slow */
        ts_one(s, p, true);
        for (int k = 0; k < np; k++) {                  /* each parameter at both its ends */
            CHECK(s->par[k].lo <= s->par[k].def && s->par[k].def <= s->par[k].hi && s->par[k].lo < s->par[k].hi);
            for (int e = 0; e < 2; e++) {
                memcpy(q, p, sizeof q);
                q[k] = e ? s->par[k].hi : s->par[k].lo;
                if (s->count(q) < 250000) ts_one(s, q, false);
            }
        }
    }
}
