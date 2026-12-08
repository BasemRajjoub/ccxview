/* symnodes.c -- the nodes only symbols stand on (symnodes.h) */
#include "symnodes.h"
#include <math.h>

static bool add(const cv_frd* f, uint32_t id, uint32_t* out, size_t cap, size_t* n) {
    if (!id || *n >= cap) return false;
    uint32_t i = cv_frd_node_index(f, id);
    if (i == UINT32_MAX) return false;
    out[(*n)++] = i;
    return true;
}

size_t cv_sym_nodes(const cv_inp* d, const cv_frd* f, bool discrete, bool links, const bool* link_on,
                    uint32_t* out, size_t cap) {
    size_t n = 0;
    if (!d || !f) return 0;
    for (uint32_t i = 0; discrete && i < d->ndisc; i++)
        if (d->disc[i].kind == CV_DISC_MASS || d->disc[i].kind == CV_DISC_DCOUP) add(f, d->disc[i].n[0], out, cap, &n);
    for (int i = 0; links && i < d->nlinks; i++) {
        const cv_link* l = &d->links[i];
        if (link_on && !link_on[i]) continue;
        if (l->kind != CV_LINK_RIGID && l->kind != CV_LINK_KINEMATIC && l->kind != CV_LINK_DISTRIBUTING) continue;
        add(f, l->ref, out, cap, &n);
        add(f, l->rot, out, cap, &n);
    }
    return n;
}

void cv_sym_fold(const float* v, size_t n_values, const uint32_t* idx, size_t n, float* lo, float* hi,
                 uint32_t* lo_at, uint32_t* hi_at) {
    for (size_t k = 0; k < n; k++) {
        if (idx[k] >= n_values) continue;
        float x = v[idx[k]];
        if (!isfinite(x)) continue;
        if (*lo > *hi) { *lo = *hi = x; if (lo_at) *lo_at = idx[k]; if (hi_at) *hi_at = idx[k]; continue; }
        if (x < *lo) { *lo = x; if (lo_at) *lo_at = idx[k]; }
        if (x > *hi) { *hi = x; if (hi_at) *hi_at = idx[k]; }
    }
}
