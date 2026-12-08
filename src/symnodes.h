/* symnodes.h -- the nodes that only symbols stand on: a *MASS node, a DCOUP3D node, the
   reference (and rotation) node of a rigid body or coupling. They sit in no element, so the
   legend's automatic range (taken over the shown surface) leaves them out, and a maximum that
   is there goes missing. Headless. */
#ifndef CV_SYMNODES_H
#define CV_SYMNODES_H
#include "inp.h"
#include "frd.h"
#include <stddef.h>
#include <stdint.h>

/* The .frd node indices of those the deck draws as symbols: masses and DCOUP3D elements when
   `discrete`, the reference nodes of rigid bodies, kinematic and distributing couplings when
   `links` (and link_on, when not NULL, has the link ticked). A node the .frd lacks is left out.
   At most cap are written, in deck order (a node may repeat: a DCOUP3D's is its
   coupling's reference too); the count is returned. */
size_t cv_sym_nodes(const cv_inp* d, const cv_frd* f, bool discrete, bool links, const bool* link_on,
                    uint32_t* out, size_t cap);

/* lo/hi widened by the finite values v[idx[i]] (idx[i] < n_values), and their nodes when the
   extreme moved (lo_at / hi_at may be NULL). Sets them when *lo > *hi (nothing yet). */
void cv_sym_fold(const float* v, size_t n_values, const uint32_t* idx, size_t n, float* lo, float* hi,
                 uint32_t* lo_at, uint32_t* hi_at);
#endif
