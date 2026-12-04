/* t_vtu.h -- export_vtu.c: a two-increment .frd written as .vtu files + a .pvd, read back. */
#ifndef CV_T_VTU_H
#define CV_T_VTU_H

#include "../src/export_vtu.h"
#include "t_export.h"

static void test_vtu(void) {
    const char* frd = "build/t_vtu.frd";
    FILE* o = fopen(frd, "wb");
    CHECK(o != NULL);
    if (!o) return;
    uint32_t id[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, h[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, e1 = 1;
    double xyz[24];
    for (int i = 0; i < 8; i++) { xyz[3 * i] = i & 1; xyz[3 * i + 1] = (i >> 1) & 1; xyz[3 * i + 2] = i >> 2; }
    fprintf(o, "    1CTEST\n");
    fw_nodes(o, 8, id, xyz, 0);
    fw_elems(o, 1, &e1, 1, 8, h, NULL, 0);
    static const char* const cd[3] = { "D1", "D2", "D3" };
    static const char* const cs[6] = { "SXX", "SYY", "SZZ", "SXY", "SYZ", "SZX" };
    for (int s = 1; s <= 2; s++) {
        float d[24], t[48];
        for (int i = 0; i < 24; i++) d[i] = (float)(s * (i + 1));
        for (int i = 0; i < 48; i++) t[i] = (float)(s * 100 + i);
        fw_step(o, s, 0.5 * s, 2, 0);
        fw_field(o, "DISP", 3, cd, 1, 8, id, d, 0);
        fw_field(o, "STRESS", 6, cs, 0, 8, id, t, 0);
    }
    fprintf(o, " 9999\n");
    fclose(o);
    char* buf = t_export_slurp(frd);
    CHECK(buf != NULL);
    if (!buf) return;
    cv_frd f;
    CHECK(cv_frd_parse(&f, buf, strlen(buf)));
    CHECK_EQ(f.n_steps, 2);

    uint64_t bytes = 0;
    CHECK_EQ(cv_export_pvd("build", "t_vtu", &f, NULL, &bytes), 2);
    CHECK(bytes > 0);
    char* p = t_export_slurp("build/t_vtu.pvd");
    CHECK(p != NULL);
    if (p) {
        CHECK(strstr(p, "type=\"Collection\"") != NULL);
        CHECK(strstr(p, "timestep=\"0.5\" part=\"0\" file=\"t_vtu/t_vtu_0001.vtu\"") != NULL);
        CHECK(strstr(p, "timestep=\"1\" part=\"0\" file=\"t_vtu/t_vtu_0002.vtu\"") != NULL);
        free(p);
    }
    /* begin + step x n + finish: the same files as the loop above */
    {
        char* whole = t_export_slurp("build/t_vtu.pvd");
        char* v2 = t_export_slurp("build/t_vtu/t_vtu_0002.vtu");
        cv_pvd st;
        CHECK(cv_pvd_begin(&st, "build", "t_vtu_s", &f));
        CHECK_EQ(st.total, 2);
        CHECK(cv_pvd_step(&st, &f, NULL));
        CHECK_EQ(st.done, 1);
        CHECK(cv_pvd_step(&st, &f, NULL));
        CHECK(!cv_pvd_step(&st, &f, NULL));              /* nothing left */
        CHECK_EQ(st.bytes, bytes);
        CHECK_EQ(cv_pvd_finish(&st), 2);
        char* sp = t_export_slurp("build/t_vtu_s.pvd");
        char* s2 = t_export_slurp("build/t_vtu_s/t_vtu_s_0002.vtu");
        CHECK(whole && sp && v2 && s2);
        if (whole && sp) {                                /* the names differ, so compare after the name */
            CHECK(strstr(sp, "timestep=\"0.5\" part=\"0\" file=\"t_vtu_s/t_vtu_s_0001.vtu\"") != NULL);
            CHECK(strstr(sp, "timestep=\"1\" part=\"0\" file=\"t_vtu_s/t_vtu_s_0002.vtu\"") != NULL);
        }
        CHECK(v2 && s2 && strcmp(v2, s2) == 0);
        /* abort: the increments written go */
        CHECK(cv_pvd_begin(&st, "build", "t_vtu_a", &f));
        CHECK(cv_pvd_step(&st, &f, NULL));
        cv_pvd_abort(&st);
        CHECK_EQ(cv_file_size("build/t_vtu_a/t_vtu_a_0001.vtu"), 0);
        CHECK_EQ(cv_file_size("build/t_vtu_a.pvd"), 0);
        free(whole); free(sp); free(v2); free(s2);
    }
    /* the appended block starts after "_", each array a UInt64 byte count then its data */
    char* b = t_export_slurp("build/t_vtu/t_vtu_0002.vtu");
    CHECK(b != NULL);
    if (b) {
        CHECK(strstr(b, "NumberOfPoints=\"8\" NumberOfCells=\"1\"") != NULL);
        CHECK(strstr(b, "Name=\"DISP\" NumberOfComponents=\"3\" format=\"appended\" offset=\"0\"") != NULL);
        CHECK(strstr(b, "Name=\"STRESS\" NumberOfComponents=\"6\" format=\"appended\" offset=\"104\"") != NULL);   /* 8 + 8*3*4 */
        CHECK(strstr(b, "Name=\"types\"") != NULL);
        const char* tag = "<AppendedData encoding=\"raw\">\n_";
        char* data = strstr(b, tag);
        CHECK(data != NULL);
        if (data) {
            data += strlen(tag);
            uint64_t cnt;
            float d0, s0;
            memcpy(&cnt, data, 8);
            memcpy(&d0, data + 8 + 4 * 3, 4);                /* node 2's first component: step 2 -> 2 * 4 */
            memcpy(&s0, data + 104 + 8, 4);
            CHECK_EQ((int)cnt, 96);
            CHECK_NEAR(d0, 8.f, 1e-6);
            CHECK_NEAR(s0, 200.f, 1e-6);
        }
        free(b);
    }
    cv_frd_free(&f);
    free(buf);
}

#endif
