/* app_remote.h -- a model whose field values stay with the native server (serve.h): the
   VS Code tab for large results. A field that is not here reads as missing, is asked for,
   and the view is refreshed once everything asked for has arrived. */
#ifndef CV_APP_REMOTE_H
#define CV_APP_REMOTE_H

#include "frd.h"

bool app_remote(void);                        /* the loaded model is such a one */
/* worker_load: the blob at data into f (false: err says why) */
bool app_remote_load(cv_frd* f, const char* data, size_t size, char* err, size_t errn);
void app_remote_miss_clear(void);
bool app_remote_missed(void);                 /* since miss_clear: a field was not here */
/* true when the values of field id are here; otherwise they are asked for */
bool app_remote_want(uint32_t id);
/* the increment to show once its fields are here */
void app_remote_defer(int step, bool t_zero);
void app_remote_step_changed(void);           /* a new choice: failed fields may be asked again */
void app_remote_poll(void);                   /* each frame */
/* the server's answers; vals is malloc'd and taken over */
void app_remote_arrived(uint32_t id, float* vals, size_t nfloats);
void app_remote_failed(uint32_t id, const char* why);
/* what needs every increment: says so and returns true in a served model */
bool app_remote_refuse(const char* what);

#endif
