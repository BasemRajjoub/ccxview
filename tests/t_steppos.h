/* t_steppos.h -- step bar positions with t = 0 (steppos.c) */
#include "../src/steppos.h"

static void test_steppos(void) {
    int s; bool z;
    CHECK(cv_steppos_has_t0(true, false, false));
    CHECK(!cv_steppos_has_t0(false, false, false) && !cv_steppos_has_t0(true, true, false) && !cv_steppos_has_t0(true, false, true));
    CHECK(cv_steppos_count(true, 4) == 5 && cv_steppos_count(false, 4) == 4 && cv_steppos_count(true, 0) == 0);
    CHECK(cv_steppos_of(true, true, 0) == 0 && cv_steppos_of(true, false, 0) == 1 && cv_steppos_of(true, false, 3) == 4);
    CHECK(cv_steppos_of(false, false, 2) == 2);
    cv_steppos_decode(true, 4, 0, &s, &z);
    CHECK(z && s == 0);
    cv_steppos_decode(true, 4, 1, &s, &z);
    CHECK(!z && s == 0);
    cv_steppos_decode(true, 4, 99, &s, &z);
    CHECK(!z && s == 3);
    cv_steppos_decode(true, 4, -3, &s, &z);
    CHECK(z && s == 0);
    cv_steppos_decode(false, 4, 2, &s, &z);
    CHECK(!z && s == 2);
    cv_steppos_decode(false, 4, -1, &s, &z);
    CHECK(!z && s == 0);
}
