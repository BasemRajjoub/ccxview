/* app_remote.h -- a model whose field values stay with the native server (serve.h): the
   VS Code tab for large results. Its decoders read a field when it is asked for, as they
   would from the file, so everything works as with a model read whole. */
#ifndef CV_APP_REMOTE_H
#define CV_APP_REMOTE_H

#include "frd.h"

/* a blob into f, as model number `model` of the page (0 the open one, 1 the compared);
   false: err says why */
bool app_remote_load(cv_frd* f, int model, const char* data, size_t size, char* err, size_t errn);
bool app_remote(const cv_frd* f);             /* f is such a one */
void app_remote_miss_clear(void);
bool app_remote_missed(void);                 /* since miss_clear: a field could not be read */
void app_remote_step_changed(void);           /* a new choice: failed fields are tried again */
/* until called with n 0: only these nodes' values are wanted (a history), in a served model
   only those are fetched; the others stay blank */
void app_remote_rows(const uint32_t* nodes, uint32_t n);
void app_remote_poll(void);                   /* each frame */

#endif
