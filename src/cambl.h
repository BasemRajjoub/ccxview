/* cambl.h -- the camera record, and a blend of two cameras (the view change's animation). No GUI. */
#ifndef CV_CAMBL_H
#define CV_CAMBL_H

#include <stdbool.h>
#include "vmath.h"

typedef struct {
    v3    target;
    float dist, yaw, pitch, fovy;    /* turntable: yaw / pitch about the up axis */
    v3    fdir, fup;                 /* free orbit: unit target -> eye, and the screen's up */
    bool  ortho;
} cv_camera;

/* Blend a (t = 0) into b (t = 1) on the free orientation (fdir, fup, both unit and
   square, as free_from_turntable leaves them): spherical interpolation along the
   shorter turn; target, dist and fovy linear. out's yaw, pitch and ortho are b's. */
void cv_cam_blend(const cv_camera* a, const cv_camera* b, float t, cv_camera* out);

#endif
