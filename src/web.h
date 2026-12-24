/* web.h -- the browser build (Emscripten). Files live in an in-memory file
   system: opening means the browser's file picker or a drop writes the chosen
   files there; exporting means handing the written file to the browser as a
   download; settings are not kept (every page load starts from the defaults).
   Native builds see only no-op macros. */
#ifndef CV_WEB_H
#define CV_WEB_H
#include "base.h"

#if CV_OS_WEB
void cv_web_init(void);                       /* before settings_load(): forget the INI an older build stored */
void cv_web_set_title(const char* title);     /* the browser tab title, as the native window title */
void cv_web_exported(const char* path);       /* offer a file from the memory FS as a download */
void cv_web_pick_start(int kind);             /* browser file picker for a CV_DLG_* kind; poll with cv_web_pick_poll */
int  cv_web_pick_poll(char* out, size_t n);   /* CV_DLG_* state, path on CV_DLG_DONE */
/* a served model: nbytes of `what` (fieldhttp.js) from byte `from` into out, waiting for
   them; false: err says why */
bool cv_web_read(const char* what, size_t from, float* out, size_t nbytes, char* err, size_t errn);
bool cv_web_ask_reload(void);                 /* true: the host reloads, then calls app_reload_now */
bool cv_web_beside(const char* path);         /* a file or a folder's files to the host, beside the model */
void cv_web_fetch_drops(void);                /* after SAPP_EVENTTYPE_FILES_DROPPED: pull the files in, open them */
#define CV_EXPORTED(path)       cv_web_exported(path)
#define CV_SETTINGS_SAVED(path) ((void)0)
#define CV_WINDOW_TITLE(t)      cv_web_set_title(t)
#define CV_EXPORT_PART(dir)     ((void)cv_web_beside(dir))
#define CV_EXPORTED_BESIDE(p)   do { if (!cv_web_beside(p)) cv_web_exported(p); } while (0)
#else
#define CV_EXPORTED(path)       ((void)0)
#define CV_SETTINGS_SAVED(path) ((void)0)
#define CV_WINDOW_TITLE(t)      ((void)(t))
#define CV_EXPORT_PART(dir)     ((void)(dir))
#define CV_EXPORTED_BESIDE(p)   ((void)0)
#endif

#endif
