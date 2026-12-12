/* t_cambl.h -- the camera blend (cambl.c) */
#include "../src/cambl.h"

static cv_camera cb_cam(v3 dir, v3 up) {
    cv_camera c;
    memset(&c, 0, sizeof c);
    c.fdir = v3_norm(dir); c.fup = v3_norm(up);
    c.target = v3_make(1, 2, 3); c.dist = 10; c.fovy = 0.7f;
    return c;
}

static void test_cambl(void) {
    cv_camera a = cb_cam(v3_make(0, 0, 1), v3_make(0, 1, 0)), b = cb_cam(v3_make(1, 0, 0), v3_make(0, 1, 0)), o;
    b.target = v3_make(3, 2, 1); b.dist = 20;
    cv_cam_blend(&a, &b, 0, &o);
    CHECK(!memcmp(&o, &a, sizeof o));
    cv_cam_blend(&a, &b, 1, &o);
    CHECK(!memcmp(&o, &b, sizeof o));
    cv_cam_blend(&a, &b, 0.5f, &o);                          /* a quarter turn about up: halfway is 45 degrees */
    CHECK_NEAR(v3_dot(o.fdir, o.fdir), 1, 1e-5);
    CHECK_NEAR(v3_dot(o.fup, o.fup), 1, 1e-5);
    CHECK_NEAR(v3_dot(o.fdir, o.fup), 0, 1e-5);
    CHECK_NEAR(o.fdir.x, sqrtf(0.5f), 1e-5);
    CHECK_NEAR(o.fdir.z, sqrtf(0.5f), 1e-5);
    CHECK_NEAR(o.dist, 15, 1e-5);
    CHECK_NEAR(o.target.x, 2, 1e-5);
    /* the shorter way: 170 degrees about up, halfway is 85, not -95 */
    float r = 170.f * 3.14159265f / 180.f;
    cv_camera c = cb_cam(v3_make(sinf(r), 0, cosf(r)), v3_make(0, 1, 0));
    cv_cam_blend(&a, &c, 0.5f, &o);
    CHECK_NEAR(o.fdir.x, sinf(r / 2), 1e-4);
    CHECK_NEAR(o.fdir.z, cosf(r / 2), 1e-4);
    /* a flip over the top (a roll of 180 degrees with it): still square and unit all along */
    cv_camera d = cb_cam(v3_make(0, 0, -1), v3_make(0, -1, 0));
    for (int k = 1; k < 10; k++) {
        cv_cam_blend(&a, &d, k / 10.f, &o);
        CHECK_NEAR(v3_dot(o.fdir, o.fdir), 1, 1e-4);
        CHECK_NEAR(v3_dot(o.fup, o.fup), 1, 1e-4);
        CHECK_NEAR(v3_dot(o.fdir, o.fup), 0, 1e-4);
    }
}
