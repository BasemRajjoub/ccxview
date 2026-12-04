/* viewcube.h -- the view cube: geometry, hit test and view directions, no GUI.
   A cube of half-size 1 about the origin, drawn turned with the camera. Each
   face is cut 3 x 3: the middle cell is the face (a standard view), the cells
   along its sides are the 12 edges, those in its corners the 8 corners: 26
   regions, 26 views. A region is the sum of the outward normals of the faces it
   touches, so the direction to look from is that sum, normalised.
   Regions are numbered 9 * (x + 1) + 3 * (y + 1) + (z + 1) for x, y, z in
   -1..1 (the 27th, 0 0 0, does not exist). Faces: 0 +X, 1 -X, 2 +Y, 3 -Y, 4 +Z, 5 -Z.
   Vectors are in world axes; right, up, eye are the camera's. */
#ifndef CV_VIEWCUBE_H
#define CV_VIEWCUBE_H

#include <stdbool.h>

#define CV_VC_REGIONS 27         /* the index range; the middle one is unused */
#define CV_VC_K       0.6f       /* a face's middle cell reaches to +-K of its half-size */

int   cv_vc_region(int x, int y, int z);                   /* -1 for 0 0 0 */
void  cv_vc_region_dir(int region, float d[3]);            /* unit eye direction (from the target to the camera) */
int   cv_vc_region_kind(int region);                       /* 1 face, 2 edge, 3 corner; 0 none */

void  cv_vc_face_normal(int face, float n[3]);
bool  cv_vc_face_visible(int face, const float eye[3]);    /* turned towards the camera */
/* the point (u, v) in -1..1 of a face's plane, in the cube's coordinates */
void  cv_vc_face_point(int face, float u, float v, float p[3]);
/* the 3 x 3 cell (i along u, j along v, 0..2) of a face: its region and u, v range */
int   cv_vc_cell_region(int face, int i, int j);
void  cv_vc_cell_range(int i, float* lo, float* hi);
/* the screen place (x right, y up, same units as the cube) of a cube point */
void  cv_vc_project(const float right[3], const float up[3], const float p[3], float* sx, float* sy);
/* which region is under the screen point (sx, sy) (cube units, y up); -1 outside the cube */
int   cv_vc_hit(const float right[3], const float up[3], const float eye[3], float sx, float sy);
/* the face's name for the up axis: "Front", "Back", "Top", "Bottom", "Left", "Right" */
const char* cv_vc_face_label(int face, bool up_z);

#endif
