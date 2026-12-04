/* t_clipplane.h -- the clip plane through three points */
#include "../src/clipplane.h"

static void test_clipplane(void) {
    double n[3], d, c[3], r;
    /* three points on the unit circle about (1, 2, 3) in the plane z = 3 */
    const double a[3] = { 2, 2, 3 }, b[3] = { 1, 3, 3 }, e[3] = { 0, 2, 3 };
    CHECK(cv_clip_plane3(a, b, e, n, &d, c, &r));
    CHECK_NEAR(n[2], 1.0, 1e-12); CHECK_NEAR(n[0], 0.0, 1e-12);
    CHECK_NEAR(d, 3.0, 1e-12);
    CHECK_NEAR(c[0], 1.0, 1e-12); CHECK_NEAR(c[1], 2.0, 1e-12); CHECK_NEAR(c[2], 3.0, 1e-12);
    CHECK_NEAR(r, 1.0, 1e-12);
    /* an oblique plane: all three satisfy n . p = d */
    const double p0[3] = { 0, 0, 0 }, p1[3] = { 2, 0, 1 }, p2[3] = { 0, 3, 1 };
    CHECK(cv_clip_plane3(p0, p1, p2, n, &d, c, &r));
    CHECK_NEAR(n[0] * p1[0] + n[1] * p1[1] + n[2] * p1[2], d, 1e-12);
    CHECK_NEAR(n[0] * p2[0] + n[1] * p2[1] + n[2] * p2[2], d, 1e-12);
    CHECK_NEAR(n[0] * c[0] + n[1] * c[1] + n[2] * c[2], d, 1e-12);   /* the centre lies in the plane */
    /* collinear and coincident points have no plane */
    const double q1[3] = { 1, 1, 1 }, q2[3] = { 2, 2, 2 };
    CHECK(!cv_clip_plane3(p0, q1, q2, n, &d, c, &r));
    CHECK(!cv_clip_plane3(p0, p0, q1, n, &d, c, &r));
    /* the share along an axis, clamped; a flat box gives the middle */
    const double lo[3] = { 0, 0, 0 }, hi[3] = { 10, 4, 0 }, p[3] = { 2.5, 5, 1 };
    CHECK_NEAR(cv_clip_share(p, 0, lo, hi), 0.25, 1e-12);
    CHECK_NEAR(cv_clip_share(p, 1, lo, hi), 1.0, 1e-12);
    CHECK_NEAR(cv_clip_share(p, 2, lo, hi), 0.5, 1e-12);
}
