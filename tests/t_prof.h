/* t_prof.h -- the optional frame profiler (prof.c): its scenario names, and nothing paid when off */
#include "../src/prof.h"

static void test_prof(void) {
    CHECK(cv_prof_scenario_bits("anim,play,playd,nav") == (CV_PF_SC_ANIM | CV_PF_SC_PLAY | CV_PF_SC_PLAYD | CV_PF_SC_NAV));
    CHECK(cv_prof_scenario_bits("play, nav") == (CV_PF_SC_PLAY | CV_PF_SC_NAV));
    CHECK(cv_prof_scenario_bits("bogus") == 0 && cv_prof_scenario_bits("") == 0 && cv_prof_scenario_bits(NULL) == 0);
    CHECK(!cv_prof_on && cv_pnow() == 0.0);          /* off by default: no clock read, no timing */
    cv_padd(CV_PF_TOTAL, 1.0);                       /* a no-op while off */
}
