/* steppos.c -- step bar positions with an optional t = 0 (steppos.h) */
#include "steppos.h"

bool cv_steppos_has_t0(bool setting, bool modal, bool harmonic) { return setting && !modal && !harmonic; }

int cv_steppos_count(bool has_t0, int n) { return n + (has_t0 && n > 0 ? 1 : 0); }

int cv_steppos_of(bool has_t0, bool at_t0, int step) {
    if (!has_t0) return step;
    return at_t0 ? 0 : step + 1;
}

void cv_steppos_decode(bool has_t0, int n, int pos, int* step, bool* at_t0) {
    int cnt = cv_steppos_count(has_t0, n);
    if (pos < 0) pos = 0;
    if (pos >= cnt) pos = cnt - 1;
    if (pos < 0) pos = 0;
    *at_t0 = has_t0 && n > 0 && pos == 0;
    *step = has_t0 && n > 0 ? (pos > 0 ? pos - 1 : 0) : pos;
}
