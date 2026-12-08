/* t_symnodes.h -- the nodes only symbols stand on, and the range folded over them (symnodes.c) */
#include "../src/symnodes.h"

static void test_symnodes(void) {
    const char* deck =
        "*NODE\n1, 0,0,0\n2, 1,0,0\n3, 2,0,0\n21, 5,5,5\n40, 0,5,0\n41, 0,5,1\n"
        "*ELEMENT, TYPE=MASS, ELSET=EM\n22, 21\n"
        "*ELEMENT, TYPE=DCOUP3D, ELSET=EDC\n30, 3\n"
        "*NSET, NSET=NA\n1, 2\n"
        "*RIGID BODY, NSET=NA, REF NODE=40, ROT NODE=41\n"
        "*DISTRIBUTINGCOUPLING, ELSET=EDC\n1, 1.\n2, 1.\n";
    cv_inp d;
    CHECK(cv_inp_parse(&d, deck, strlen(deck), NULL, NULL));
    uint32_t out[16];
    const uint32_t i3 = cv_frd_node_index(&d.mesh, 3), i21 = cv_frd_node_index(&d.mesh, 21);
    size_t n = cv_sym_nodes(&d, &d.mesh, true, false, NULL, out, 16);
    CHECK_EQ(n, 2);                                           /* the mass node and the DCOUP3D node */
    if (n == 2) CHECK(out[0] == i21 && out[1] == i3);
    n = cv_sym_nodes(&d, &d.mesh, false, true, NULL, out, 16);
    CHECK_EQ(n, 3);                                           /* rigid ref and rot node, the distributing ref */
    n = cv_sym_nodes(&d, &d.mesh, true, true, NULL, out, 16);
    CHECK_EQ(n, 5);                                           /* the DCOUP3D node is the coupling's ref too: twice */
    bool on[8] = { false, false, false, false, false, false, false, false };
    n = cv_sym_nodes(&d, &d.mesh, false, true, on, out, 16);
    CHECK_EQ(n, 0);                                           /* links unticked */
    CHECK_EQ(cv_sym_nodes(&d, &d.mesh, true, true, NULL, out, 2), 2);    /* the capacity holds */
    CHECK_EQ(cv_sym_nodes(&d, &d.mesh, false, false, NULL, out, 16), 0);
    /* the range grows over a mass node that carries the peak, and says where */
    float v[4] = { 1.f, 2.f, NAN, 9.f }, lo = 1.f, hi = 2.f;
    uint32_t idx[3] = { 2, 3, 7 }, lo_at = 0, hi_at = 1;      /* NaN, a value, out of range */
    cv_sym_fold(v, 4, idx, 3, &lo, &hi, &lo_at, &hi_at);
    CHECK(lo == 1.f && hi == 9.f && hi_at == 3 && lo_at == 0);
    float l2 = 1.f, h2 = 0.f;                                 /* nothing yet: the first value sets both */
    cv_sym_fold(v, 4, idx + 1, 1, &l2, &h2, NULL, NULL);
    CHECK(l2 == 9.f && h2 == 9.f);
    cv_inp_free(&d);
}
