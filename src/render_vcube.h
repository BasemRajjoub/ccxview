/* render_vcube.h -- the view cube's own little GL pass: textured triangles in framebuffer
   pixels (origin top-left, y down), alpha blended, no depth. The cube is a convex solid
   with its back faces left out by the caller (viewcube.h), so a painter's order is
   enough and the faces' words are glyph quads mapped onto them: real 3D, which Nuklear's
   2D canvas cannot do. Drawn into the frame's swapchain pass just before the UI, so the
   gizmo's Nuklear parts (arrows, buttons) come over it and the 4x MSAA smooths its edges. */
#ifndef CV_RENDER_VCUBE_H
#define CV_RENDER_VCUBE_H

#include <stdint.h>

typedef struct { float x, y, u, v; uint32_t rgba; } cv_vcube_vtx;    /* rgba: r in the low byte */

/* the glyph atlas (8 bits, with a white pixel to fill with); NULL frees it */
void cv_vcube_atlas(const unsigned char* a8, int w, int h);
/* triangles for this frame (3 vertices each, n vertices); drawn by cv_vcube_draw */
void cv_vcube_add(const cv_vcube_vtx* v, int n);
/* draw and empty the batch; the framebuffer's size in pixels */
void cv_vcube_draw(int fb_w, int fb_h);
void cv_vcube_free(void);

#endif
