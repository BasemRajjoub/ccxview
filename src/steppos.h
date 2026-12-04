/* steppos.h -- the position on the step bar. With "Start at t = 0" a static run has
   one more position before increment 1: the unloaded state. Positions run 0..count-1;
   with the extra one, 0 is t = 0 and k is increment k (index k-1). Headless. */
#ifndef CV_STEPPOS_H
#define CV_STEPPOS_H
#include <stdbool.h>

/* does the t = 0 position exist: the setting is on and the run is static (not modal, not steady-state) */
bool cv_steppos_has_t0(bool setting, bool modal, bool harmonic);
/* the number of positions for n increments */
int  cv_steppos_count(bool has_t0, int n);
/* the position of increment `step` (0-based), or of t = 0 when at_t0 */
int  cv_steppos_of(bool has_t0, bool at_t0, int step);
/* the other way, pos clamped to the range: increment index and whether it is t = 0 (increment index 0 then) */
void cv_steppos_decode(bool has_t0, int n, int pos, int* step, bool* at_t0);
#endif
