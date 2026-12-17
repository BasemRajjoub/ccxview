/* cgx.c -- run cgx on a script in a temporary copy of its folder. See cgx.h. */
#include "cgx.h"
#include "os.h"
#include <ctype.h>

#define WRAPPER "_ccxview_eval.fbd"
#define LOGFILE "_ccxview_eval.log"
#define TMP_TAG "ccxview-cgx-"
#define MAX_COPY (256ull << 20)          /* larger files are results, not inputs */

/* ---- small file helpers ----------------------------------------------------------- */

static char* read_all(const char* path, size_t* n) {
    cv_map m;
    *n = 0;
    if (!cv_map_open(&m, path)) return NULL;
    char* d = malloc(m.size + 1);
    if (d) { memcpy(d, m.data, m.size); d[m.size] = 0; *n = m.size; }
    cv_map_close(&m);
    return d;
}

/* A script's own quit/exit would end cgx before the export: drop those lines. */
static bool is_quit_line(const char* s, size_t n) {
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
    char w[8]; size_t k = 0;
    while (i < n && k < 7 && isalpha((unsigned char)s[i])) w[k++] = (char)tolower((unsigned char)s[i++]);
    w[k] = 0;
    if (i < n && isalnum((unsigned char)s[i])) return false;        /* a longer word */
    return !strcmp(w, "quit") || !strcmp(w, "exit");
}

static bool copy_file(const char* from, const char* to, bool strip_quit) {
    cv_map m;
    if (!cv_map_open(&m, from)) return false;
    FILE* f = cv_fopen(to, "wb");
    bool ok = f != NULL;
    if (ok && !strip_quit) ok = fwrite(m.data, 1, m.size, f) == m.size;
    else if (ok) {
        const char *c = m.data, *end = m.data + m.size;
        while (c < end && ok) {
            const char* nl = memchr(c, '\n', (size_t)(end - c));
            size_t n = (size_t)((nl ? nl + 1 : end) - c);
            if (!is_quit_line(c, n)) ok = fwrite(c, 1, n, f) == n;
            c += n;
        }
    }
    if (f && fclose(f) != 0) ok = false;
    cv_map_close(&m);
    return ok;
}

/* ---- finding cgx -------------------------------------------------------------------- */

bool cv_cgx_find(char* out, size_t n) {
    char env[2048], cand[2048], exe[1024];
    /* found or not, an absolute path: it runs from inside the temporary folder */
    const char* e = cv_getenv("CCXVIEW_CGX", env, sizeof env);
    if (e && *e && cv_is_exec(e)) return cv_abs_path(e, out, n);
    if (cv_find_program("cgx", cand, sizeof cand)) return cv_abs_path(cand, out, n);
    const char* home = cv_getenv("HOME", env, sizeof env);
    if (home && *home && snprintf(cand, sizeof cand, "%s/.local/bin/cgx%s", home, CV_EXE_SUFFIX) < (int)sizeof cand &&
        cv_is_exec(cand))
        return cv_abs_path(cand, out, n);
    if (cv_exe_dir(exe, sizeof exe) && snprintf(cand, sizeof cand, "%s%ccgx%s", exe, cv_path_sep(), CV_EXE_SUFFIX) < (int)sizeof cand &&
        cv_is_exec(cand))
        return cv_abs_path(cand, out, n);
    return false;
}

/* ---- evaluation ------------------------------------------------------------------- */

void cv_cgx_result_free(cv_cgx_result* r) {
    free(r->fbd); free(r->msh);
    memset(r, 0, sizeof *r);
}

bool cv_cgx_eval(const char* cgx, const char* script_path, cv_cgx_result* r) {
    memset(r, 0, sizeof *r);
    /* folder + file name of the script */
    char dir[1024], name[256];
    snprintf(dir, sizeof dir, "%s", script_path);
    char* sl = cv_last_sep(dir);
    if (sl) { snprintf(name, sizeof name, "%s", sl + 1); *sl = 0; if (!dir[0]) snprintf(dir, sizeof dir, "/"); }
    else { snprintf(name, sizeof name, "%s", dir); snprintf(dir, sizeof dir, "."); }

    char tmp[1024];
    if (!cv_temp_dir(TMP_TAG, tmp, sizeof tmp)) { snprintf(r->err, sizeof r->err, "cannot create a temporary folder"); return false; }

    /* copy the folder's files (not subfolders, not big result files) */
    cv_dirent* ents = NULL;
    int ne = cv_list_dir(dir, &ents);
    bool have_script = false;
    for (int i = 0; i < ne; i++) {
        if (ents[i].dir || ents[i].size > MAX_COPY) continue;
        char from[2048], to[2048];
        snprintf(from, sizeof from, "%s%c%s", dir, cv_path_sep(), ents[i].name);
        snprintf(to, sizeof to, "%s%c%s", tmp, cv_path_sep(), ents[i].name);
        if (copy_file(from, to, cv_ends_with_ci(ents[i].name, ".fbd")) && !strcmp(ents[i].name, name)) have_script = true;
    }
    free(ents);
    if (!have_script) {
        snprintf(r->err, sizeof r->err, "cannot copy %s to a temporary folder", name);
        cv_remove_tree(tmp, TMP_TAG);
        return false;
    }

    /* the wrapper: run the script, then export everything through a fresh set */
    char path[2048];
    snprintf(path, sizeof path, "%s%c%s", tmp, cv_path_sep(), WRAPPER);
    FILE* f = cv_fopen(path, "wb");
    if (!f) { snprintf(r->err, sizeof r->err, "cannot write to the temporary folder"); cv_remove_tree(tmp, TMP_TAG); return false; }
    fprintf(f, "read %s\nseta " CV_CGX_SET " se all\nsend " CV_CGX_SET " fbd\nsend " CV_CGX_SET " abq\nquit\n", name);
    fclose(f);

    /* no shell, nothing in a path read as a command; 5 minutes at most */
    snprintf(path, sizeof path, "%s%c" LOGFILE, tmp, cv_path_sep());
    const char* argv[] = { cgx, "-bg", WRAPPER, NULL };
    int rc = cv_run(argv, tmp, path, 300);

    /* collect */
    snprintf(path, sizeof path, "%s%c" CV_CGX_SET ".fbd", tmp, cv_path_sep());
    r->fbd = read_all(path, &r->fbd_n);
    snprintf(path, sizeof path, "%s%c" CV_CGX_SET ".msh", tmp, cv_path_sep());
    r->msh = read_all(path, &r->msh_n);
    size_t ln = 0;
    snprintf(path, sizeof path, "%s%c" LOGFILE, tmp, cv_path_sep());
    char* log = read_all(path, &ln);
    if (log) {
        size_t from = ln > sizeof r->log - 1 ? ln - (sizeof r->log - 1) : 0;
        snprintf(r->log, sizeof r->log, "%s", log + from);
        free(log);
    }
    cv_remove_tree(tmp, TMP_TAG);
    if (!r->fbd) {
        snprintf(r->err, sizeof r->err, rc < 0 ? "cgx did not run, or ran over 5 minutes"
                                                : "cgx wrote no geometry (see the cgx output in Messages)");
        return false;
    }
    return true;
}
