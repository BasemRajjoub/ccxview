/* viewcube.h -- the view cube: geometry, hit test and view directions, no GUI.
   A cube of half-size 1 about the origin, drawn turned with the camera. Its 26
   regions are the 6 faces (the middle of a face: a standard view), the 12 edges
   and the 8 corners. A region is the sum of the outward normals of the faces it
   touches, so the direction to look from is that sum, normalised.
   The cube is chamfered: a face is a square of +-K on the plane at 1, an edge a
   bevel between two faces (plane |x| + |y| = 1 + K), a corner a triangle
   (|x| + |y| + |z| = 1 + 2K). A convex solid: the faces turned to us never overlap
   on screen, so no depth buffer is needed to draw it, and the hit test is a ray
   clipped by the 26 planes.
   Regions are numbered 9 * (x + 1) + 3 * (y + 1) + (z + 1) for x, y, z in
   -1..1 (the 27th, 0 0 0, does not exist). Faces: 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z.
   Vectors are in world axes; right, up, eye are the camera's. */
#ifndef CV_VIEWCUBE_H
#define CV_VIEWCUBE_H

#include <stdbool.h>

#define CV_VC_REGIONS 27         /* the index range; the middle one is unused */

/* the corner gizmo's styles (G.gizmo_style) */
enum { CV_GIZMO_AXES, CV_GIZMO_CUBE, CV_GIZMO_BOTH, CV_GIZMO_BALLS, CV_GIZMO_OFF, CV_GIZMO_N };
#define CV_VC_K       0.6f       /* a face's middle square reaches to +-K */

int   cv_vc_region(int x, int y, int z);                   /* -1 for 0 0 0 */
void  cv_vc_region_dir(int region, float d[3]);            /* unit eye direction (from the target to the camera) */
int   cv_vc_region_kind(int region);                       /* 1 face, 2 edge, 3 corner; 0 none */

void  cv_vc_face_normal(int face, float n[3]);
bool  cv_vc_face_visible(int face, const float eye[3]);    /* turned towards the camera */
bool  cv_vc_region_visible(int region, const float eye[3]);  /* its plane faces the camera */
/* the region's polygon: 3 or 4 corners (returned), counter-clockwise seen from outside */
int   cv_vc_region_poly(int region, float v[4][3]);
/* the screen place (x right, y up, same units as the cube) of a cube point */
void  cv_vc_project(const float right[3], const float up[3], const float p[3], float* sx, float* sy);
/* which region is under the screen point (sx, sy) (cube units, y up); -1 outside the cube */
int   cv_vc_hit(const float right[3], const float up[3], const float eye[3], float sx, float sy);
/* the face's name for the up axis: "Front", "Back", "Top", "Bottom", "Left", "Right" */
const char* cv_vc_face_label(int face, bool up_z);

/* A face's label sits in its middle square: label coordinates a (reading direction)
   and b (up) in -1..1, the point on the face. right x up is the outward normal, so
   the word reads left to right from outside. Up follows the model's up axis; the Top
   and Bottom words are upright seen from the Front (Top: up is away from us). */
void  cv_vc_label_point(int face, bool up_z, float a, float b, float p[3]);
void  cv_vc_label_axes(int face, bool up_z, float right[3], float up[3]);

/* the arrows beside the cube: the camera (eye = target -> camera, up) after a click.
   Turn: 90 degrees about the screen's vertical, the model turning left (what was on
   the right comes to the front) or right. Roll: 90 degrees about the line of sight,
   the picture turning counter-clockwise or clockwise. */
enum { CV_VC_TURN_L, CV_VC_TURN_R, CV_VC_ROLL_CCW, CV_VC_ROLL_CW, CV_VC_ARROWS };
void  cv_vc_arrow(int kind, const float eye[3], const float up[3], float eye2[3], float up2[3]);

/* the balls (the Blender-like gizmo): the six axis ends projected */
typedef struct { float x, y, z; int axis; bool neg; } cv_vc_ball;   /* x right, y up, z towards the viewer */
void  cv_vc_balls(const float right[3], const float up[3], const float eye[3], cv_vc_ball out[6]);   /* far to near: the drawing order */
/* the nearest ball whose centre is within r of (x, y) (same units, y up): its index in out, or -1 */
int   cv_vc_ball_hit(const cv_vc_ball b[6], float x, float y, float r);
void  cv_vc_ball_dir(const cv_vc_ball* b, float d[3]);              /* the direction to look from */

/* the home view: the camera as one line of text, for the sidecar */
typedef struct {
    bool  set, ortho, free, up_z;
    float target[3], dist, yaw, pitch, fdir[3], fup[3];
} cv_vc_home;
void  cv_vc_home_format(const cv_vc_home* h, char* out, int n);     /* "" when not set */
bool  cv_vc_home_parse(const char* text, cv_vc_home* h);            /* false: unset, nothing usable */

#endif
