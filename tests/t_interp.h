/* t_interp.h -- smooth steps (interp.c) */
#include "../src/interp.h"

static void test_interp(void) {
    int pos; float t;
    cv_interp_split(2.25, 5, &pos, &t);
    CHECK(pos == 2); CHECK_NEAR(t, 0.25, 1e-6);
    cv_interp_split(9, 5, &pos, &t);
    CHECK(pos == 4 && t == 0.f);                     /* the last position has nothing after it */
    cv_interp_split(-1, 5, &pos, &t);
    CHECK(pos == 0 && t == 0.f);
    CHECK(cv_interp_nearest(2.4, 5) == 2 && cv_interp_nearest(2.6, 5) == 3 && cv_interp_nearest(3.9, 4) == 3);
    CHECK_NEAR(cv_interp_quant(2.37, 8), 2.375, 1e-9);
    CHECK_NEAR(cv_interp_quant(2.37, 1), 2.0, 1e-9);
    CHECK_NEAR(cv_interp_tick(3, 2, 8), 3.25, 1e-9);
    /* Play: 0.5 s per increment; the last position is held one increment, then wraps */
    CHECK_NEAR(cv_interp_advance(1.0, 0.25, 0.5, 4), 1.5, 1e-9);
    CHECK_NEAR(cv_interp_advance(3.5, 0.5, 0.5, 4), 0.5, 1e-9);
    CHECK(cv_interp_advance(3.9, 0.0, 0.5, 4) < 4.0);
    /* play modes: swing bounces, once stops at the end and says so */
    int dir = 1, done;
    CHECK_NEAR(cv_interp_play(2.0, 0.5, 0.5, 4, CV_PLAY_SWING, &dir, &done), 3.0, 1e-9); CHECK(dir == 1 && !done);
    CHECK_NEAR(cv_interp_play(3.0, 0.25, 0.5, 4, CV_PLAY_SWING, &dir, &done), 2.5, 1e-9); CHECK(dir == -1);
    CHECK_NEAR(cv_interp_play(0.25, 0.5, 0.5, 4, CV_PLAY_SWING, &dir, &done), 0.75, 1e-9); CHECK(dir == 1);   /* turned at 0 */
    dir = 1; CHECK_NEAR(cv_interp_play(0.0, 7.0, 1.0, 4, CV_PLAY_SWING, &dir, &done), 1.0, 1e-9);   /* 3 up, 3 down, 1 up */
    CHECK_NEAR(cv_interp_play(2.5, 1.0, 1.0, 4, CV_PLAY_ONCE, &dir, &done), 3.0, 1e-9); CHECK(done);
    CHECK_NEAR(cv_interp_play(1.0, 0.25, 0.5, 4, CV_PLAY_ONCE, &dir, &done), 1.5, 1e-9); CHECK(!done);
    CHECK_NEAR(cv_interp_play(3.5, 0.5, 0.5, 4, CV_PLAY_LOOP, &dir, &done), 0.5, 1e-9); CHECK(dir == 1);
    dir = 1;
    CHECK(cv_play_next(2, 4, CV_PLAY_SWING, &dir, &done) == 3 && dir == 1);
    CHECK(cv_play_next(3, 4, CV_PLAY_SWING, &dir, &done) == 2 && dir == -1);
    CHECK(cv_play_next(1, 4, CV_PLAY_SWING, &dir, &done) == 0 && dir == -1);
    CHECK(cv_play_next(0, 4, CV_PLAY_SWING, &dir, &done) == 1 && dir == 1);
    CHECK(cv_play_next(3, 4, CV_PLAY_LOOP, &dir, &done) == 0 && !done);
    CHECK(cv_play_next(1, 4, CV_PLAY_ONCE, &dir, &done) == 2 && !done);
    CHECK(cv_play_next(2, 4, CV_PLAY_ONCE, &dir, &done) == 3 && done);
    /* the blend, with a node that has no value in one of the two */
    float a[3] = { 0.f, 10.f, NAN }, b[3] = { 10.f, 20.f, 1.f }, o[3];
    cv_interp_blend(a, b, 0.25f, o, 3);
    CHECK_NEAR(o[0], 2.5, 1e-6); CHECK_NEAR(o[1], 12.5, 1e-6); CHECK(o[2] != o[2]);
    cv_interp_blend(a, b, 0.f, o, 2);
    CHECK(o[0] == 0.f && o[1] == 10.f);
    float lo, hi;
    CHECK(cv_interp_range(a, b, NULL, 3, &lo, &hi) && lo == 0.f && hi == 20.f);
    uint32_t ids[1] = { 0 };
    CHECK(cv_interp_range(a, b, ids, 1, &lo, &hi) && lo == 0.f && hi == 10.f);
    float n1[1] = { NAN };
    CHECK(!cv_interp_range(n1, n1, NULL, 1, &lo, &hi));
}
