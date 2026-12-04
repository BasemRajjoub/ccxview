/* clipplane.c -- the clip plane through given points (clipplane.h). */
#include "clipplane.h"
#include "measure.h"

bool cv_clip_plane3(const double a[3], const double b[3], const double c[3], double n[3], double* d,
                    double centre[3], double* radius) {
    double cc[3], r, nn[3];
    if (!cv_measure_circle(a, b, c, cc, &r, nn)) return false;   /* the circle's own test for "in a line" */
    for (int k = 0; k < 3; k++) { n[k] = nn[k]; centre[k] = cc[k]; }
    *d = nn[0] * a[0] + nn[1] * a[1] + nn[2] * a[2];
    *radius = r;
    return true;
}

double cv_clip_share(const double p[3], int axis, const double lo[3], const double hi[3]) {
    double ext = hi[axis] - lo[axis];
    if (!(ext > 0)) return 0.5;
    double s = (p[axis] - lo[axis]) / ext;
    return s < 0 ? 0 : s > 1 ? 1 : s;
}
