/* t_acce.h -- CalculiX 2.24 nodal accelerations (.frd block ACCE, #59). Included by test_main.c. */
#ifndef CV_T_ACCE_H
#define CV_T_ACCE_H

static void test_acce(void) {
    static const char* const an[] = { "A1", "A2", "A3" };
    uint32_t id[2] = { 1, 2 };
    float a[6] = { 3.f, 0.f, 4.f, 0.f, -2.f, 0.f };
    FILE* o = tmp_open();
    double xyz[6] = { 0, 0, 0, 1, 0, 0 };
    fprintf(o, "    1C\n");
    fw_nodes(o, 2, id, xyz, 0);
    fw_step(o, 1, 1.0, 2, 0);
    fw_field(o, "ACCE", 3, an, 1, 2, id, a, 0);
    fprintf(o, "9999\n");
    buf_t b = slurp(o);
    cv_frd f;
    CHECK(cv_frd_parse(&f, b.p, b.n));
    if (f.n_steps == 1 && f.steps[0].nfields == 1) {
        const cv_field_desc* d = &f.steps[0].fields[0];
        CHECK(strcmp(d->name, "ACCE") == 0);
        CHECK_EQ(d->ncomp, 3);
        CHECK(strcmp(d->comp[2], "A3") == 0);
        CHECK_EQ(cv_field_quantity(d->name, 0), CV_Q_ACC);
        CHECK_EQ(cv_field_quantity("ACC", 0), CV_Q_ACC);
        CHECK_EQ(cv_field_quantity("accelerations", 0), CV_Q_ACC);
        float v[6] = { 0 };
        cv_frd_read_field(&f, d, v, NULL);
        CHECK_NEAR(v[2], 4.0, 1e-6);
        CHECK_NEAR(v[4], -2.0, 1e-6);
        CHECK_NEAR(sqrt((double)v[0] * v[0] + (double)v[2] * v[2]), 5.0, 1e-6);   /* magnitude of node 1 */
        CHECK_NEAR(u_conv(CV_SYS_MM_T_S, 0, CV_Q_ACC, "m/s²", 1000.0), 1.0, 1e-9);
    } else CHECK(false);
    cv_frd_free(&f);
    free(f.msgs.a);
    free(b.p);
}

#endif
