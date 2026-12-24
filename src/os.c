/* os.c -- os.h for Win32 and POSIX (Linux, macOS, the browser): the one file that
   calls the system's own file, process and environment functions. */
#include "os.h"
#include <ctype.h>
#include <string.h>
#include <stdlib.h>

static int dirent_cmp(const void* a, const void* b) {
    const cv_dirent *x = a, *y = b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    for (const char *p = x->name, *q = y->name;; p++, q++) {
        int c = tolower((unsigned char)*p) - tolower((unsigned char)*q);
        if (c || !*p) return c;
    }
}

static bool url_ok(const char* u) {
    if (strncmp(u, "https://", 8) && strncmp(u, "http://", 7)) return false;
    for (; *u; u++) if ((unsigned char)*u <= ' ' || *u == '"' || *u == '\'' || *u == '\\') return false;
    return true;
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601            /* Windows 7: GetActiveProcessorCount */
#endif
#include <windows.h>
#include <shellapi.h>
#include <wchar.h>

bool cv_open_url(const char* url) {
    if (!url_ok(url)) return false;
    return (INT_PTR)ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL) > 32;
}

bool cv_open_file(const char* path) {
    wchar_t w[1024];
    if (!path[0] || !MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024)) return false;
    return (INT_PTR)ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL) > 32;
}

bool cv_map_open(cv_map* m, const char* path) {
    memset(m, 0, sizeof *m);
    wchar_t wpath[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 1024)) return false;
    HANDLE f = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(f, &sz)) { CloseHandle(f); return false; }
    if (sz.QuadPart == 0) { m->data = ""; m->handle_[0] = f; return true; }
    HANDLE mp = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!mp) { CloseHandle(f); return false; }
    void* p = MapViewOfFile(mp, FILE_MAP_READ, 0, 0, 0);
    if (!p) { CloseHandle(mp); CloseHandle(f); return false; }
    m->data = (const char*)p;
    m->size = (size_t)sz.QuadPart;
    m->handle_[0] = f;
    m->handle_[1] = mp;
    return true;
}

void cv_map_close(cv_map* m) {
    if (m->size) UnmapViewOfFile(m->data);
    if (m->handle_[1]) CloseHandle((HANDLE)m->handle_[1]);
    if (m->handle_[0]) CloseHandle((HANDLE)m->handle_[0]);
    memset(m, 0, sizeof *m);
}

typedef struct { void (*fn)(void*); void* arg; } thunk_t;
static DWORD WINAPI thread_main(LPVOID p) {
    thunk_t t = *(thunk_t*)p;
    free(p);
    t.fn(t.arg);
    return 0;
}
bool cv_thread_start(cv_thread* t, void (*fn)(void*), void* arg) {
    thunk_t* k = malloc(sizeof *k);
    if (!k) return false;
    k->fn = fn; k->arg = arg;
    t->h_ = CreateThread(NULL, 0, thread_main, k, 0, NULL);
    if (!t->h_) { free(k); return false; }
    return true;
}
void cv_thread_join(cv_thread* t) {
    if (!t->h_) return;
    WaitForSingleObject((HANDLE)t->h_, INFINITE);
    CloseHandle((HANDLE)t->h_);
    t->h_ = NULL;
}

void cv_mutex_init(cv_mutex* m) {
    m->h_ = malloc(sizeof(CRITICAL_SECTION));
    InitializeCriticalSection((CRITICAL_SECTION*)m->h_);
}
void cv_mutex_lock(cv_mutex* m)   { EnterCriticalSection((CRITICAL_SECTION*)m->h_); }
void cv_mutex_unlock(cv_mutex* m) { LeaveCriticalSection((CRITICAL_SECTION*)m->h_); }
void cv_mutex_free(cv_mutex* m) {
    if (!m->h_) return;
    DeleteCriticalSection((CRITICAL_SECTION*)m->h_);
    free(m->h_);
    m->h_ = NULL;
}

double cv_now(void) {
    static LARGE_INTEGER freq;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)freq.QuadPart;
}

char cv_path_sep(void) { return '\\'; }

bool cv_abs_path(const char* path, char* out, size_t n) {
    wchar_t w[1024], full[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024)) return false;
    DWORD k = GetFullPathNameW(w, 1024, full, NULL);
    if (!k || k >= 1024) return false;
    return WideCharToMultiByte(CP_UTF8, 0, full, -1, out, (int)n, NULL, NULL) != 0;
}

bool cv_is_dir(const char* path) {
    wchar_t w[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024)) return false;
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

int cv_list_dir(const char* dir, cv_dirent** out) {
    *out = NULL;
    char pat[1100];
    snprintf(pat, sizeof pat, "%s\\*", dir);
    wchar_t w[1100];
    if (!MultiByteToWideChar(CP_UTF8, 0, pat, -1, w, 1100)) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(w, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    CV_VEC(cv_dirent) v = {0};
    do {
        cv_dirent e;
        if (!WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, e.name, sizeof e.name, NULL, NULL)) continue;
        if (!strcmp(e.name, ".") || !strcmp(e.name, "..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) continue;
        e.dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        e.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        if (!cv_push(v, e)) break;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (v.n) qsort(v.a, v.n, sizeof *v.a, dirent_cmp);
    *out = v.a;
    return (int)v.n;
}

bool cv_exe_dir(char* out, size_t n) {
    wchar_t w[1024];
    DWORD k = GetModuleFileNameW(NULL, w, 1024);
    if (!k || k >= 1024) return false;
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL)) return false;
    char* s = strrchr(out, '\\');
    if (s) *s = 0;
    return true;
}

float cv_cpu_percent(void) {
    static ULONGLONG prev_cpu, prev_wall;
    FILETIME c, e, k, u, now;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0;
    GetSystemTimeAsFileTime(&now);
    ULONGLONG cpu = (((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) +
                    (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime);
    ULONGLONG wall = ((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime;
    static DWORD cores;
    if (!cores) cores = GetActiveProcessorCount(0xFFFF);
    if (!cores) cores = 1;
    float pct = (prev_wall && wall > prev_wall) ? (float)(cpu - prev_cpu) / (float)(wall - prev_wall) * 100.f / (float)cores : 0.f;
    prev_cpu = cpu; prev_wall = wall;
    return CV_MIN(pct, 100.f);
}

/* K32GetProcessMemoryInfo lives in kernel32 (Win7+): no psapi.lib needed.
   PROCESS_MEMORY_COUNTERS_EX2 (Windows 10 1809+) adds the private working set,
   Task Manager's "Memory" column; older systems fall back to the working set. */
typedef struct {
    DWORD cb, PageFaultCount;
    SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage,
           QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage,
           PrivateUsage, PrivateWorkingSetSize;
    ULONG64 SharedCommitUsage;
} cv_pmc;
BOOL WINAPI K32GetProcessMemoryInfo(HANDLE, void*, DWORD);
uint64_t cv_rss_bytes(void) {
    cv_pmc m;
    memset(&m, 0, sizeof m);
    m.cb = sizeof m;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m) && m.PrivateWorkingSetSize)
        return (uint64_t)m.PrivateWorkingSetSize;
    memset(&m, 0, sizeof m);
    m.cb = (DWORD)offsetof(cv_pmc, PrivateUsage);
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &m, m.cb) ? (uint64_t)m.WorkingSetSize : 0;
}

uint64_t cv_file_size(const char* path) {
    wchar_t w[1024];
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024)) return 0;
    if (!GetFileAttributesExW(w, GetFileExInfoStandard, &a)) return 0;
    return ((uint64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

uint64_t cv_file_mtime(const char* path) {
    wchar_t w[1024];
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024)) return 0;
    if (!GetFileAttributesExW(w, GetFileExInfoStandard, &a)) return 0;
    uint64_t t = ((uint64_t)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
    return t / 10000000ull;                  /* 100 ns ticks -> seconds; the epoch offset does not matter for comparing */
}

void cv_attach_console(void) {
    /* A GUI-subsystem exe starts without stdout. Redirected output (> file, a pipe)
       is inherited and kept; otherwise write to the console of the shell that
       started us, if any. Double-clicked, there is none and nothing opens. */
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h && h != INVALID_HANDLE_VALUE) return;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return;
    freopen("CONOUT$", "w", stdout);
    freopen("CONOUT$", "w", stderr);
}

void cv_set_window_icon(const void* hwnd) {
    HINSTANCE mod = GetModuleHandleW(NULL);
    static const struct { int metric_x, metric_y; WPARAM which; } k[2] = {
        { SM_CXICON, SM_CYICON, ICON_BIG }, { SM_CXSMICON, SM_CYSMICON, ICON_SMALL } };
    for (int i = 0; i < 2 && hwnd; i++) {
        HANDLE ic = LoadImageW(mod, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(k[i].metric_x),
                               GetSystemMetrics(k[i].metric_y), LR_DEFAULTCOLOR);
        if (ic) SendMessageW((HWND)hwnd, WM_SETICON, k[i].which, (LPARAM)ic);
    }
}

/* ---- files and folders: UTF-8 in, the wide API out --------------------------------- */
enum { WPATH = 2048 };
static bool wide(const char* s, wchar_t* w, int n) { return s && MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) != 0; }
static bool narrow(const wchar_t* w, char* s, size_t n) { return WideCharToMultiByte(CP_UTF8, 0, w, -1, s, (int)n, NULL, NULL) != 0; }

FILE* cv_fopen(const char* path, const char* mode) {
    wchar_t w[WPATH], m[16];
    if (!wide(path, w, WPATH) || !wide(mode, m, 16)) return NULL;
    return _wfopen(w, m);
}
bool cv_remove(const char* path) {
    wchar_t w[WPATH];
    return wide(path, w, WPATH) && DeleteFileW(w);
}
bool cv_rename(const char* from, const char* to) {
    wchar_t a[WPATH], b[WPATH];
    return wide(from, a, WPATH) && wide(to, b, WPATH) && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
}
bool cv_mkdir(const char* path) {
    wchar_t w[WPATH];
    if (!wide(path, w, WPATH)) return false;
    return CreateDirectoryW(w, NULL) || cv_is_dir(path);
}
bool cv_rmdir(const char* path) {
    wchar_t w[WPATH];
    return wide(path, w, WPATH) && RemoveDirectoryW(w);
}
bool cv_is_exec(const char* path) {
    wchar_t w[WPATH];
    if (!wide(path, w, WPATH)) return false;
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool cv_temp_dir(const char* tag, char* out, size_t n) {
    wchar_t wbase[MAX_PATH + 1], w[WPATH];
    char base[WPATH];
    DWORD k = GetTempPathW(MAX_PATH + 1, wbase);
    if (!k || k > MAX_PATH || !narrow(wbase, base, sizeof base)) return false;
    for (int t = 0; t < 100; t++) {
        int m = snprintf(out, n, "%s%s%lu-%lu-%d", base, tag, (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount(), t);
        if (m < 0 || (size_t)m >= n || !wide(out, w, WPATH)) return false;
        if (CreateDirectoryW(w, NULL)) return true;
        if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
    }
    return false;
}

static void remove_tree_w(const wchar_t* dir) {
    wchar_t pat[WPATH + 4], p[WPATH + 260];
    if (_snwprintf(pat, WPATH + 4, L"%ls\\*", dir) < 0) return;
    pat[WPATH + 3] = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
            if (_snwprintf(p, WPATH + 260, L"%ls\\%ls", dir, fd.cFileName) < 0) continue;
            p[WPATH + 259] = 0;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                remove_tree_w(p);
            else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                RemoveDirectoryW(p);                            /* a junction: the link, never what it points to */
            else {
                SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}
void cv_remove_tree(const char* dir, const char* tag) {
    wchar_t w[WPATH];
    if (!tag || !*tag || !strstr(dir, tag) || !wide(dir, w, WPATH)) return;    /* only ever our own */
    remove_tree_w(w);
}

/* ---- the process and its environment ------------------------------------------------ */
const char* cv_getenv(const char* name, char* buf, size_t n) {
    wchar_t wn[256];
    if (!n || !wide(name, wn, 256)) return NULL;
    SetLastError(0);
    DWORD k = GetEnvironmentVariableW(wn, NULL, 0);           /* the length with its terminator */
    if (!k) { buf[0] = 0; return GetLastError() == ERROR_ENVVAR_NOT_FOUND ? NULL : buf; }
    wchar_t* v = malloc((size_t)k * sizeof *v);
    bool ok = v && GetEnvironmentVariableW(wn, v, k) < k && narrow(v, buf, n);
    free(v);
    return ok ? buf : NULL;
}

bool cv_has_env(const char* name) {
    wchar_t wn[256];
    if (!wide(name, wn, 256)) return false;
    SetLastError(0);
    return GetEnvironmentVariableW(wn, NULL, 0) || GetLastError() != ERROR_ENVVAR_NOT_FOUND;
}

bool cv_hostname(char* out, size_t n) {
    wchar_t w[256];
    DWORD k = 256;
    return n && GetComputerNameW(w, &k) && narrow(w, out, n) && out[0];
}

/* Sleep alone is about 15 ms on Windows, which would halve a limit of 60 fps */
void cv_sleep(double s) {
    if (s <= 0) return;
    /* a timer of its own each time: any thread may sleep */
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, 0x2 /* high resolution, Windows 10 */, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)(s * 1e7);
    if (timer && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(timer, INFINITE);
    else Sleep((DWORD)(s * 1000 + 0.5));
    if (timer) CloseHandle(timer);
}

/* No shell: the command line goes straight to CreateProcess, an argument with a space
   quoted, and one holding a quote refused, so a folder named  x" & evil & "  cannot
   inject anything. The child runs in a job object: a timeout ends it with what it started. */
int cv_run(const char* const* argv, const char* cwd, const char* out_path, double timeout_s) {
    char cmdl[8192];
    size_t k = 0;
    for (int i = 0; argv[i]; i++) {
        size_t l = strlen(argv[i]), bs = 0;
        if (strchr(argv[i], '"')) return -1;
        bool q = !l || strpbrk(argv[i], " \t");                /* quoted only when it must be (cmd.exe reads "/c" as no switch) */
        while (q && bs < l && argv[i][l - 1 - bs] == '\\') bs++;   /* doubled before the closing quote, or they escape it */
        if (k + l + bs + 4 >= sizeof cmdl) return -1;
        if (i) cmdl[k++] = ' ';
        if (q) cmdl[k++] = '"';
        memcpy(cmdl + k, argv[i], l); k += l;
        memset(cmdl + k, '\\', bs); k += bs;
        if (q) cmdl[k++] = '"';
    }
    cmdl[k] = 0;
    wchar_t wcmd[8192], wdir[WPATH], wout[WPATH];     /* (CreateProcessW may write to wcmd) */
    if (!k || !wide(cmdl, wcmd, 8192) || !wide(cwd, wdir, WPATH) || !wide(out_path, wout, WPATH)) return -1;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE hout = CreateFileW(wout, GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE hnul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hnul; si.hStdOutput = hout; si.hStdError = hout;
    PROCESS_INFORMATION pi;
    int rc = -1;
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (CreateProcessW(NULL, wcmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, wdir, &si, &pi)) {
        bool in_job = job && AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);
        DWORD ms = timeout_s > 0 && timeout_s < 4e6 ? (DWORD)(timeout_s * 1000) : INFINITE;
        if (WaitForSingleObject(pi.hProcess, ms) == WAIT_TIMEOUT) {
            if (in_job) TerminateJobObject(job, 1); else TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
        } else {
            DWORD code;
            if (GetExitCodeProcess(pi.hProcess, &code)) rc = (int)code;
        }
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    if (job) CloseHandle(job);
    if (hout != INVALID_HANDLE_VALUE) CloseHandle(hout);
    if (hnul != INVALID_HANDLE_VALUE) CloseHandle(hnul);
    return rc;
}

#else  /* POSIX */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/resource.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <mach/mach.h>
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include <sys/wait.h>
#endif

/* open / xdg-open on what, not waited for */
static bool launch(const char* what) {
#ifdef __EMSCRIPTEN__
    (void)what;
    return false;
#else
    pid_t p = fork();                      /* twice, so no child is left to reap */
    if (p < 0) return false;
    if (p == 0) {
        if (fork() == 0) {
            unsetenv("LD_LIBRARY_PATH");    /* the launcher's bundled libraries are not the browser's */
#if defined(__APPLE__)
            execlp("open", "open", what, (char*)NULL);
#else
            execlp("xdg-open", "xdg-open", what, (char*)NULL);
#endif
            _exit(127);
        }
        _exit(0);
    }
    int st;
    waitpid(p, &st, 0);
    return true;
#endif
}

bool cv_open_url(const char* url) {
    if (!url_ok(url)) return false;
#ifdef __EMSCRIPTEN__
    EM_ASM({ window.open(UTF8ToString($0), "_blank", "noopener"); }, url);
    return true;
#else
    return launch(url);
#endif
}

bool cv_open_file(const char* path) { return path[0] && path[0] != '-' && launch(path); }   /* never read as an option */

/* Files the web page put straight into the heap: cv_map_open hands those bytes out, so a
   large .frd is in memory once, not in the page's file system and again in the mapping. */
static struct { char path[512]; const char* data; size_t size; bool once; int used; } held[16];

static void release(size_t i) {
    free((void*)held[i].data);
    held[i].data = NULL;
}

bool cv_map_hold(const char* path, char* data, size_t size, bool once) {
    for (size_t i = 0; i < CV_COUNT(held); i++)
        if (held[i].data && !strcmp(held[i].path, path)) {    /* replaced: gone when nobody reads it */
            held[i].path[0] = 0; held[i].once = true;
            if (!held[i].used) release(i);
        }
    for (size_t i = 0; i < CV_COUNT(held); i++)
        if (!held[i].data) {
            snprintf(held[i].path, sizeof held[i].path, "%s", path);
            held[i].data = data; held[i].size = size; held[i].once = once; held[i].used = 0;
            return true;
        }
    free(data);
    return false;
}

bool cv_map_open(cv_map* m, const char* path) {
    memset(m, 0, sizeof *m);
    for (size_t i = 0; i < CV_COUNT(held); i++)
        if (held[i].data && !strcmp(held[i].path, path)) {
            m->data = held[i].data; m->size = held[i].size;
            m->handle_[0] = (void*)&held[i];
            held[i].used++;
            return true;
        }
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) { close(fd); return false; }
    if (st.st_size == 0) { close(fd); m->data = ""; return true; }
    void* p = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return false;
    madvise(p, (size_t)st.st_size, MADV_SEQUENTIAL);
    m->data = (const char*)p;
    m->size = (size_t)st.st_size;
    return true;
}

void cv_map_close(cv_map* m) {
    if (m->handle_[0]) {                     /* held: kept, unless it was for one reading */
        for (size_t i = 0; i < CV_COUNT(held); i++)
            if (m->handle_[0] == (void*)&held[i] && --held[i].used <= 0 && held[i].once) release(i);
    } else if (m->size) munmap((void*)m->data, m->size);
    memset(m, 0, sizeof *m);
}

typedef struct { void (*fn)(void*); void* arg; } thunk_t;
static void* thread_main(void* p) {
    thunk_t t = *(thunk_t*)p;
    free(p);
    t.fn(t.arg);
    return NULL;
}
bool cv_thread_start(cv_thread* t, void (*fn)(void*), void* arg) {
#ifdef __EMSCRIPTEN__
    t->h_ = NULL;                            /* no threads on plain web hosting: run it now */
    fn(arg);
    return true;
#endif
    thunk_t* k = malloc(sizeof *k);
    pthread_t* h = malloc(sizeof *h);
    if (!k || !h) { free(k); free(h); return false; }
    k->fn = fn; k->arg = arg;
    if (pthread_create(h, NULL, thread_main, k) != 0) { free(k); free(h); return false; }
    t->h_ = h;
    return true;
}
void cv_thread_join(cv_thread* t) {
    if (!t->h_) return;
    pthread_join(*(pthread_t*)t->h_, NULL);
    free(t->h_);
    t->h_ = NULL;
}

void cv_mutex_init(cv_mutex* m) {
    m->h_ = malloc(sizeof(pthread_mutex_t));
    pthread_mutex_init((pthread_mutex_t*)m->h_, NULL);
}
void cv_mutex_lock(cv_mutex* m)   { pthread_mutex_lock((pthread_mutex_t*)m->h_); }
void cv_mutex_unlock(cv_mutex* m) { pthread_mutex_unlock((pthread_mutex_t*)m->h_); }
void cv_mutex_free(cv_mutex* m) {
    if (!m->h_) return;
    pthread_mutex_destroy((pthread_mutex_t*)m->h_);
    free(m->h_);
    m->h_ = NULL;
}

double cv_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

char cv_path_sep(void) { return '/'; }

bool cv_is_dir(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool cv_abs_path(const char* path, char* out, size_t n) {
    char buf[4096];
    if (!realpath(path, buf)) return false;
    return snprintf(out, n, "%s", buf) < (int)n;
}

int cv_list_dir(const char* dir, cv_dirent** out) {
    *out = NULL;
    DIR* d = opendir(dir);
    if (!d) return -1;
    CV_VEC(cv_dirent) v = {0};
    struct dirent* de;
    char full[4096];
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;                 /* ., .., hidden */
        cv_dirent e;
        snprintf(e.name, sizeof e.name, "%s", de->d_name);
        snprintf(full, sizeof full, "%s/%s", dir, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;                 /* dangling link */
        e.dir = S_ISDIR(st.st_mode);
        e.size = (uint64_t)st.st_size;
        if (!cv_push(v, e)) break;
    }
    closedir(d);
    if (v.n) qsort(v.a, v.n, sizeof *v.a, dirent_cmp);
    *out = v.a;
    return (int)v.n;
}

bool cv_exe_dir(char* out, size_t n) {
#if defined(__APPLE__)
    uint32_t sz = (uint32_t)n;
    if (_NSGetExecutablePath(out, &sz) != 0) return false;
#else
    ssize_t k = readlink("/proc/self/exe", out, n - 1);
    if (k <= 0) return false;
    out[k] = 0;
#endif
    char* s = strrchr(out, '/');
    if (s) *s = 0;
    return true;
}

float cv_cpu_percent(void) {
    static double prev_cpu = -1, prev_wall;
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);       /* all threads of the process */
    double cpu = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6 + ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6;
    double wall = cv_now();
    static long cores;
    if (!cores) cores = sysconf(_SC_NPROCESSORS_ONLN);
    if (cores < 1) cores = 1;
    float pct = (prev_cpu >= 0 && wall > prev_wall) ? (float)((cpu - prev_cpu) / (wall - prev_wall) * 100.0 / (double)cores) : 0.f;
    prev_cpu = cpu; prev_wall = wall;
    return CV_MIN(pct, 100.f);
}

uint64_t cv_rss_bytes(void) {
#if defined(__APPLE__)
    task_vm_info_data_t vm;                         /* what Activity Monitor calls Memory */
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm, &n) == KERN_SUCCESS && vm.phys_footprint)
        return (uint64_t)vm.phys_footprint;
    struct mach_task_basic_info info;
    n = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &n) != KERN_SUCCESS) return 0;
    return (uint64_t)info.resident_size;
#else
    /* RssAnon (Linux 4.5+): resident memory of our own, without the mapped
       libraries and files every process shares */
    FILE* f = fopen("/proc/self/status", "r");
    if (f) {
        char line[256];
        unsigned long long kb = 0;
        bool found = false;
        while (!found && fgets(line, sizeof line, f)) found = sscanf(line, "RssAnon: %llu", &kb) == 1;
        fclose(f);
        if (found) return kb * 1024;
    }
    f = fopen("/proc/self/statm", "r");             /* size resident shared ... in pages */
    if (!f) return 0;
    unsigned long long size = 0, res = 0, shared = 0;
    int k = fscanf(f, "%llu %llu %llu", &size, &res, &shared);
    fclose(f);
    return k == 3 && res > shared ? (res - shared) * (uint64_t)sysconf(_SC_PAGESIZE) : 0;
#endif
}

uint64_t cv_file_size(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 ? (uint64_t)st.st_size : 0;
}

uint64_t cv_file_mtime(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 ? (uint64_t)st.st_mtime : 0;
}

/* ---- files and folders --------------------------------------------------------------- */
FILE* cv_fopen(const char* path, const char* mode) { return fopen(path, mode); }
bool cv_remove(const char* path) { return remove(path) == 0; }
bool cv_rename(const char* from, const char* to) { return rename(from, to) == 0; }
bool cv_mkdir(const char* path) { return mkdir(path, 0777) == 0 || (errno == EEXIST && cv_is_dir(path)); }
bool cv_rmdir(const char* path) { return rmdir(path) == 0; }
bool cv_is_exec(const char* path) { return access(path, X_OK) == 0 && !cv_is_dir(path); }

bool cv_temp_dir(const char* tag, char* out, size_t n) {
    const char* base = getenv("TMPDIR");
    if (!base || !*base) base = "/tmp";
    size_t l = strlen(base);
    while (l > 1 && base[l - 1] == '/') l--;
    int m = snprintf(out, n, "%.*s/%sXXXXXX", (int)l, base, tag);
    return m > 0 && (size_t)m < n && mkdtemp(out) != NULL;
}

static void remove_tree_p(const char* dir) {
    DIR* d = opendir(dir);
    if (d) {
        struct dirent* de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char p[4096];
            if (snprintf(p, sizeof p, "%s/%s", dir, de->d_name) >= (int)sizeof p) continue;
            struct stat st;
            if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode)) remove_tree_p(p);   /* lstat: a link is removed, not followed */
            else unlink(p);
        }
        closedir(d);
    }
    rmdir(dir);
}
void cv_remove_tree(const char* dir, const char* tag) {
    if (tag && *tag && strstr(dir, tag)) remove_tree_p(dir);                  /* only ever our own */
}

/* ---- the process and its environment ------------------------------------------------ */
const char* cv_getenv(const char* name, char* buf, size_t n) {
    const char* v = getenv(name);
    if (!v || !n) return NULL;
    return snprintf(buf, n, "%s", v) < (int)n ? buf : NULL;
}

bool cv_has_env(const char* name) { return getenv(name) != NULL; }

bool cv_hostname(char* out, size_t n) {
    if (!n || gethostname(out, n) != 0) return false;
    out[n - 1] = 0;
    return out[0] != 0;
}

void cv_sleep(double s) {
#if CV_OS_WEB
    (void)s;                                       /* the browser's frame loop paces itself */
#else
    if (s <= 0) return;
    struct timespec ts = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
#endif
}

/* fork + exec, no shell: nothing in a path is ever read as a command. The child leads
   its own process group, so a timeout ends it with whatever it started. */
int cv_run(const char* const* argv, const char* cwd, const char* out_path, double timeout_s) {
#if CV_OS_WEB
    (void)argv; (void)cwd; (void)out_path; (void)timeout_s;
    return -1;
#else
    if (!argv[0]) return -1;
    int out = open(out_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    int nul = open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (out < 0 || nul < 0) { if (out >= 0) close(out); if (nul >= 0) close(nul); return -1; }
    pid_t p = fork();
    if (p == 0) {                                  /* only async-signal-safe calls from here */
        setpgid(0, 0);
        if (chdir(cwd) != 0) _exit(127);
        dup2(nul, 0); dup2(out, 1); dup2(out, 2);
        execv(argv[0], (char* const*)argv);
        _exit(127);
    }
    close(out); close(nul);
    if (p < 0) return -1;
    setpgid(p, p);                                 /* (also here: whichever runs first) */
    double end = timeout_s > 0 ? cv_now() + timeout_s : 0;
    int st = 0;
    for (;;) {
        pid_t r = waitpid(p, &st, end ? WNOHANG : 0);
        if (r == p) return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        if (r < 0 && errno != EINTR) return -1;
        if (end && cv_now() > end) {
            kill(-p, SIGKILL);
            while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
            return -1;
        }
        if (r == 0) cv_sleep(0.01);
    }
#endif
}

void cv_attach_console(void) {}
void cv_set_window_icon(const void* hwnd) { (void)hwnd; }
#endif

/* ---- the same everywhere, on top of the above ----------------------------------------- */
bool cv_mkdirs(const char* path) {
    char tmp[2048];
    if (!path[0] || snprintf(tmp, sizeof tmp, "%s", path) >= (int)sizeof tmp) return false;
    for (char* p = tmp + 1; *p; p++) {
        if (*p != '/' && !(CV_OS_WINDOWS && *p == '\\')) continue;
        if ((CV_OS_WINDOWS && p[-1] == ':') || p[-1] == '/' || p[-1] == '\\') continue;   /* C:\ and doubled separators */
        char c = *p;
        *p = 0;
        cv_mkdir(tmp);
        *p = c;
    }
    return cv_mkdir(tmp);
}

bool cv_find_program(const char* name, char* out, size_t n) {
    char path[32768], cand[4096];
    const char* s = cv_getenv("PATH", path, sizeof path);
    const char sep = CV_OS_WINDOWS ? ';' : ':';
    while (s && *s) {
        const char* e = strchr(s, sep);
        size_t l = e ? (size_t)(e - s) : strlen(s);
        if (l && snprintf(cand, sizeof cand, "%.*s%c%s%s", (int)l, s, cv_path_sep(), name, CV_EXE_SUFFIX) < (int)sizeof cand &&
            cv_is_exec(cand))
            return snprintf(out, n, "%s", cand) < (int)n;
        s = e ? e + 1 : NULL;
    }
    return false;
}
