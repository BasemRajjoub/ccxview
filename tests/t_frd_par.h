/* t_frd_par.h -- a big ASCII field is decoded in pieces side by side: same values as the plain
   scan, and an irregular record (a node the file does not have) still gets its message.
   Included by test_main.c. */
#ifndef CV_T_FRD_PAR_H
#define CV_T_FRD_PAR_H

enum { PAR_N = 20000 };          /* ~85 bytes a record: well over the 1 MiB the pieces start at */

/* nodes 5, 8, 11 ...; step 1 holds STRESS then DISP; the STRESS record `bad` (if >= 0) names node 4 */
static buf_t par_frd(int bad) {
    uint32_t* id = malloc(PAR_N * sizeof *id);
    double* xyz = malloc(PAR_N * 3 * sizeof *xyz);
    float* s = malloc(PAR_N * 6 * sizeof *s);
    float* d = malloc(PAR_N * 3 * sizeof *d);
    for (int i = 0; i < PAR_N; i++) {
        id[i] = 5 + 3 * i;
        xyz[3 * i] = i; xyz[3 * i + 1] = 0; xyz[3 * i + 2] = 0;
        for (int c = 0; c < 6; c++) s[6 * i + c] = (float)(i * 7 + c);
        for (int c = 0; c < 3; c++) d[3 * i + c] = (float)(i * 3 + c) * 0.5f;
    }
    uint32_t* rid = malloc(PAR_N * sizeof *rid);
    memcpy(rid, id, PAR_N * sizeof *id);
    if (bad >= 0) rid[bad] = 4;
    FILE* o = tmp_open();
    fprintf(o, "    1CFEMAST\n");
    fw_nodes(o, PAR_N, id, xyz, 0);
    fw_step(o, 1, 1.0, PAR_N, 0);
    fw_field(o, "STRESS", 6, kStress, 0, PAR_N, rid, s, 0);
    fw_field(o, "DISP", 3, kDisp, 1, PAR_N, id, d, 0);
    fprintf(o, " 9999\n");
    buf_t b = slurp(o);
    free(id); free(xyz); free(s); free(d); free(rid);
    return b;
}

static void test_frd_par(void) {
    for (int bad = -1; bad <= PAR_N / 2; bad += PAR_N / 2 + 1) {        /* clean, then a record the file cannot place */
        buf_t b = par_frd(bad);
        cv_frd f;
        CHECK(cv_frd_parse(&f, b.p, b.n));
        CHECK(f.n_steps == 1 && f.steps[0].nfields == 2);
        if (f.n_steps == 1 && f.steps[0].nfields == 2) {
            float* v = malloc(PAR_N * 6 * sizeof *v);
            cv_msgs m = {0};
            cv_frd_read_field(&f, &f.steps[0].fields[0], v, &m);
            CHECK_EQ(m.n, bad < 0 ? 0 : 1);
            int wrong = 0, nan_at = 0;
            for (int i = 0; i < PAR_N; i++)
                for (int c = 0; c < 6; c++) {
                    float x = v[6 * i + c];
                    if (x != x) { nan_at += i == bad; continue; }
                    wrong += x != (float)(i * 7 + c);
                }
            CHECK_EQ(wrong, 0);
            CHECK_EQ(nan_at, bad < 0 ? 0 : 6);       /* its six values stay unset */
            cv_msgs m2 = {0};
            cv_frd_read_field(&f, &f.steps[0].fields[1], v, &m2);        /* the last field of the file */
            wrong = 0;
            for (int i = 0; i < PAR_N; i++)
                for (int c = 0; c < 3; c++) wrong += v[3 * i + c] != (float)(i * 3 + c) * 0.5f;
            CHECK_EQ(wrong, 0);
            CHECK_EQ(m2.n, 0);
            free(m.a); free(m2.a); free(v);
        }
        cv_frd_free(&f); free(f.msgs.a); free(b.p);
    }
}

#endif
