/* clipplane.h -- the clip plane through given points. Double, headless. */
#ifndef CV_CLIPPLANE_H
#define CV_CLIPPLANE_H

#include <stdbool.h>

/* the plane through a, b, c as n . p = d (n a unit normal, right-handed a -> b -> c),
   with the centre and radius of the circle through the three. false when they are
   collinear or two coincide: then nothing is written. */
bool cv_clip_plane3(const double a[3], const double b[3], const double c[3], double n[3], double* d,
                    double centre[3], double* radius);

/* where p lies along `axis` (0..2) in the box lo..hi, as a share 0..1 (0.5 for a flat box) */
double cv_clip_share(const double p[3], int axis, const double lo[3], const double hi[3]);

#endif
