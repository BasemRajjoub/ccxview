/* interp.h -- smooth steps: a position between two increments of the step bar (steppos.h),
   the sub-steps Play and the exports visit, the blend of two fields and the legend range
   over both. Headless. A position p runs 0..count-1; its integer part is a real position, its
   fraction t the way on to the next one. */
#ifndef CV_INTERP_H
#define CV_INTERP_H
#include <stddef.h>
#include <stdint.h>

/* p clamped to 0..count-1 and split: pos = floor(p), t in [0,1); the last position has t = 0 */
void   cv_interp_split(double p, int count, int* pos, float* t);
/* the nearest real position */
int    cv_interp_nearest(double p, int count);
/* p moved to the nearest of the n sub-steps per increment (n >= 1); n = 1: whole positions */
double cv_interp_quant(double p, int n);
/* the position of sub-step j (0..n-1) after position pos: the ticks between two increments */
double cv_interp_tick(int pos, int j, int n);
/* Play: p moved on by dt seconds at sec_per positions per second-of-increment; the last position
   is held for one increment time, then it wraps to 0 (so the result is in [0, count)) */
double cv_interp_advance(double p, double dt, double sec_per, int count);
/* Play modes */
enum { CV_PLAY_LOOP, CV_PLAY_SWING, CV_PLAY_ONCE, CV_PLAY_N };
/* advance by mode: loop as cv_interp_advance; swing bounces between 0 and count-1 (*dir is +1/-1, kept
   between calls); once stops at count-1 and sets *done (the result is then count-1) */
double cv_interp_play(double p, double dt, double sec_per, int count, int mode, int* dir, int* done);
/* the next whole position by mode (same *dir and *done); loop and swing never set *done */
int    cv_play_next(int pos, int count, int mode, int* dir, int* done);
/* out = (1-t) a + t b; a node without a value (NaN) in either stays without one */
void   cv_interp_blend(const float* a, const float* b, float t, float* out, size_t n);
/* the finite min and max over a and b (over ids[0..n) when ids is not NULL, else 0..n); false when none */
int    cv_interp_range(const float* a, const float* b, const uint32_t* ids, size_t n, float* lo, float* hi);
#endif
