/* os.h -- what the system does, the same on every platform: files, folders, processes,
   threads, time. Every path in and out is UTF-8 (Windows converts to its wide API), so
   use these and never fopen/remove/rename/mkdir/getenv directly: check-sources.sh
   refuses those outside the platform files. Which platform: CV_OS_* in base.h. */
#ifndef CV_OS_H
#define CV_OS_H

#include "base.h"

typedef struct {
    const char* data;
    size_t      size;
    void*       handle_[2];   /* platform handles */
} cv_map;

bool cv_map_open(cv_map* m, const char* path);  /* false: cannot open/map */
void cv_map_close(cv_map* m);

typedef struct { void* h_; } cv_thread;
bool cv_thread_start(cv_thread* t, void (*fn)(void*), void* arg);
void cv_thread_join(cv_thread* t);

typedef struct { void* h_; } cv_mutex;
void cv_mutex_init(cv_mutex* m);
void cv_mutex_lock(cv_mutex* m);
void cv_mutex_unlock(cv_mutex* m);
void cv_mutex_free(cv_mutex* m);

double cv_now(void);   /* seconds, monotonic */

/* Directory listing for the built-in file browser. `*out` is malloc'd; returns
   the entry count, or -1 when the directory cannot be read. Sorted: folders
   first, then by name (case-insensitive). */
typedef struct { char name[256]; bool dir; uint64_t size; } cv_dirent;
int  cv_list_dir(const char* dir, cv_dirent** out);
bool cv_exe_dir(char* out, size_t n);        /* folder holding the executable */
/* The Microsoft Store (MSIX) install of ccxview, packaging/msix/: the same exe, told
   apart at run time. Its folder is read-only. Always false elsewhere. */
bool cv_is_store(void);
/* The Store app started from the Start menu or by a double-click stands in System32,
   where nothing can be written: move to the user's folder. No-op otherwise. */
void cv_store_leave_system_dir(int argc, char** argv);
bool cv_open_url(const char* url);            /* in the default browser; http(s) only; false: could not start it */
bool cv_open_file(const char* path);          /* with the system's app for it (a picture viewer ...); false: none here (the web) or could not start it */
bool cv_is_dir(const char* path);
bool cv_abs_path(const char* path, char* out, size_t n);   /* absolute, normalised; false if it cannot be resolved */
char cv_path_sep(void);

/* Process stats for the title bar, as the system's own monitor shows them.
   CPU: percent of the whole machine (all cores) since the previous call, 0-100,
   as Task Manager shows it (top and Activity Monitor show it times the cores).
   RAM: the memory the process itself holds, not what it shares with others:
   private working set on Windows (Task Manager), RssAnon on Linux, the
   physical footprint on macOS (Activity Monitor); 0 if unknown. */
float    cv_cpu_percent(void);
uint64_t cv_rss_bytes(void);
uint64_t cv_file_size(const char* path);
uint64_t cv_file_mtime(const char* path);    /* seconds since the epoch, 0 if unknown */

/* ---- files and folders (UTF-8 paths) --------------------------------------------- */
FILE* cv_fopen(const char* path, const char* mode);
bool  cv_remove(const char* path);                     /* a file */
bool  cv_rename(const char* from, const char* to);     /* replaces `to` where it exists, on every platform */
bool  cv_mkdir(const char* path);                      /* one level; true when the folder is there afterwards */
bool  cv_mkdirs(const char* path);                     /* every missing level (mkdir -p) */
bool  cv_rmdir(const char* path);                      /* an empty folder */
bool  cv_is_exec(const char* path);                    /* a file that can be run */
/* A fresh private folder under the system's temporary one, named <tag>...; and its
   removal, which refuses any folder whose name lacks the tag and never follows a link
   out of it. */
bool  cv_temp_dir(const char* tag, char* out, size_t n);
void  cv_remove_tree(const char* dir, const char* tag);

/* ---- the process and its environment ---------------------------------------------- */
/* The variable as UTF-8 in buf: buf, or NULL when it is not set (or does not fit). */
const char* cv_getenv(const char* name, char* buf, size_t n);
bool  cv_has_env(const char* name);                              /* set at all, even empty */
bool  cv_find_program(const char* name, char* out, size_t n);   /* in PATH; name without .exe */
bool  cv_hostname(char* out, size_t n);
void  cv_sleep(double s);                                       /* about 1 ms precise; nothing on the web */
/* Run argv[0] (a path) with argv (NULL-terminated) in folder cwd, stdin empty,
   stdout and stderr to the file out_path, no shell in between, killed (with what it
   started) after timeout_s. Returns its exit code, or -1 when it could not run or was
   killed. Not on the web. */
int   cv_run(const char* const* argv, const char* cwd, const char* out_path, double timeout_s);

/* Windows GUI build: send stdout/stderr to the parent's console when there is one.
   Elsewhere nothing. */
void cv_attach_console(void);
/* the window's title bar and taskbar icon from the exe's icon resource (res/ccxview.rc);
   elsewhere nothing */
void cv_set_window_icon(const void* hwnd);

#endif
