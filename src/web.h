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
void cv_web_want(uint32_t id);               /* a served model: ask the page for field id */
void cv_web_fetch_drops(void);                /* after SAPP_EVENTTYPE_FILES_DROPPED: pull the files in, open them */
#define CV_EXPORTED(path)       cv_web_exported(path)
#define CV_SETTINGS_SAVED(path) ((void)0)
#define CV_WINDOW_TITLE(t)      cv_web_set_title(t)
#else
#define CV_EXPORTED(path)       ((void)0)
#define CV_SETTINGS_SAVED(path) ((void)0)
#define CV_WINDOW_TITLE(t)      ((void)(t))
#endif

#endif
