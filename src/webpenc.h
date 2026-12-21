/* webpenc.h -- WebP writer: a still picture, or an animation of frames, on the vendored
   libwebp (lossy VP8; an animation stores only what changes between frames). A sibling of
   the GIF writer (gif.h) and the MP4 writer (video.h). Frames come in as RGBA rows.
   Headless. */
#ifndef CV_WEBPENC_H
#define CV_WEBPENC_H

#include "base.h"

/* quality 1..100: 85 is clean on a render, 75 for an animation; below 60 the contour edges blur */
#define CV_WEBP_Q_STILL 85
#define CV_WEBP_Q_ANIM  75

/* a whole picture to path; bottom_up for a GL readback. Alpha is kept only when some pixel is
   not opaque. false on a bad size or a write error. */
bool cv_webp_write(const char* path, const uint8_t* rgba, int width, int height, bool bottom_up, int quality);

typedef struct cv_webp_anim cv_webp_anim;

/* fps: frames per second (the delay is in ms). NULL on failure. */
cv_webp_anim* cv_webp_anim_open(const char* path, int width, int height, int fps, int quality);
/* one frame of width x height RGBA pixels (as given to open). false on a size mismatch or an encoder error. */
bool          cv_webp_anim_frame(cv_webp_anim* a, const uint8_t* rgba, int width, int height, bool bottom_up);
/* assembles and writes the file; frees a. false if nothing was added or the write failed. */
bool          cv_webp_anim_close(cv_webp_anim* a);

/* how many frames a .webp animation holds (its ANMF chunks; 1 for a still), -1 if unreadable */
int           cv_webp_count_frames(const char* path);

#endif
