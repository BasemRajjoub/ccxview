/* t_os.h -- unit tests for os.c, the platform layer: the same answers on every platform,
   and paths outside ASCII (UTF-8; Windows converts) that once failed there. Included by
   test_main.c. */
#include "../src/os.h"
#include "../src/cfg.h"

/* "u-umlaut, CJK, e-acute" as UTF-8 bytes: the source stays ASCII for every compiler */
#define T_OS_UNI "\xc3\xbc\xe6\x97\xa5\xc3\xa9"

static bool t_os_write(const char* path, const char* text) {
    FILE* f = cv_fopen(path, "wb");
    if (!f) return false;
    bool ok = fputs(text, f) >= 0;
    return fclose(f) == 0 && ok;
}

static bool t_os_holds(const char* path, const char* text) {
    char buf[256] = "";
    FILE* f = cv_fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return strstr(buf, text) != NULL;
}

static void test_os(void) {
    char root[1024], dir[1100], a[1200], b[1200];
    char sep = cv_path_sep();
    snprintf(root, sizeof root, "build%ct_os_%s", sep, T_OS_UNI);
    snprintf(dir, sizeof dir, "%s%cdeep%c%s", root, sep, sep, T_OS_UNI);

    /* ---- folders and files under a non-ASCII name ---- */
    CHECK(cv_mkdirs(dir));
    CHECK(cv_is_dir(dir));
    CHECK(cv_mkdirs(dir));                                  /* already there: still true */
    CHECK(cv_mkdir(dir));
    snprintf(a, sizeof a, "%s%c%s_a.txt", dir, sep, T_OS_UNI);
    snprintf(b, sizeof b, "%s%cb.txt", dir, sep);
    CHECK(t_os_write(a, "first"));
    CHECK(t_os_holds(a, "first"));
    CHECK_EQ(cv_file_size(a), 5);
    CHECK(cv_file_mtime(a) > 0);
    CHECK(!cv_is_dir(a));
    cv_map m;
    CHECK(cv_map_open(&m, a) && m.size == 5 && !memcmp(m.data, "first", 5));
    cv_map_close(&m);

    cv_dirent* ents = NULL;
    int ne = cv_list_dir(dir, &ents);
    CHECK_EQ(ne, 1);
    CHECK(ne == 1 && !strcmp(ents[0].name, T_OS_UNI "_a.txt") && !ents[0].dir && ents[0].size == 5);
    free(ents);

    char abs[2048];
    CHECK(cv_abs_path(a, abs, sizeof abs) && strstr(abs, T_OS_UNI "_a.txt") && cv_file_size(abs) == 5);

    /* rename replaces on every platform (rename() does not on Windows) */
    CHECK(t_os_write(b, "second"));
    CHECK(cv_rename(a, b));
    CHECK(t_os_holds(b, "first"));
    CHECK(cv_file_size(a) == 0 && !cv_remove(a));           /* gone */
    CHECK(cv_remove(b));
    CHECK(!cv_rmdir(root));                                 /* not empty: refused */

    /* settings save makes their folder, non-ASCII too */
    char ini[1300];
    snprintf(ini, sizeof ini, "%s%ccfg%cccxview.ini", root, sep, sep);
    cv_cfg c;
    CHECK(cv_cfg_load(&c, ini));
    cv_cfg_set(&c, "name", T_OS_UNI);
    CHECK(cv_cfg_save(&c));
    cv_cfg_free(&c);
    CHECK(cv_cfg_load(&c, ini));
    CHECK(!strcmp(cv_cfg_get(&c, "name", ""), T_OS_UNI));
    cv_cfg_free(&c);

    /* ---- path pieces ---- */
    CHECK(cv_last_sep("a/b/c") && !strcmp(cv_last_sep("a/b/c"), "/c"));
    CHECK(cv_last_sep("abc") == NULL);
    CHECK(CV_OS_WINDOWS ? cv_last_sep("a/b\\c")[1] == 'c' : cv_last_sep("a/b\\c")[1] == 'b');

    /* ---- a private temporary folder and its removal ---- */
    char tmp[1024], f[1200];
    CHECK(cv_temp_dir("ccxview-test-", tmp, sizeof tmp));
    CHECK(cv_is_dir(tmp) && strstr(tmp, "ccxview-test-"));
    snprintf(f, sizeof f, "%s%csub", tmp, sep);
    CHECK(cv_mkdir(f));
    snprintf(f, sizeof f, "%s%csub%c%s.txt", tmp, sep, sep, T_OS_UNI);
    CHECK(t_os_write(f, "x"));
    cv_remove_tree(tmp, "not-the-tag-");                    /* refused: not ours */
    CHECK(cv_is_dir(tmp));
    cv_remove_tree(tmp, "ccxview-test-");
    CHECK(!cv_is_dir(tmp));

    /* ---- environment ---- */
    char env[32768];
    CHECK(cv_getenv("PATH", env, sizeof env) != NULL && env[0]);
    CHECK(cv_has_env("PATH"));
    CHECK(cv_getenv("CCXVIEW_SURELY_NOT_SET_42", env, sizeof env) == NULL);
    CHECK(!cv_has_env("CCXVIEW_SURELY_NOT_SET_42"));
    char tiny[2];
    CHECK(cv_getenv("PATH", tiny, sizeof tiny) == NULL);   /* does not fit: NULL, never cut */
    char host[256];
    CHECK(cv_hostname(host, sizeof host) && host[0]);

    double t0 = cv_now();
    cv_sleep(0.02);
    CHECK(cv_now() - t0 >= 0.015);

    /* ---- running a program: exit code, output, folder, timeout ---- */
    char shell[2048], out[1200];
    snprintf(out, sizeof out, "%s%crun.log", root, sep);
    if (CV_OS_WINDOWS) CHECK(cv_find_program("cmd", shell, sizeof shell));
    else snprintf(shell, sizeof shell, "/bin/sh");
    CHECK(cv_is_exec(shell));
    CHECK(!cv_find_program("ccxview-surely-no-such-program", env, sizeof env));
    const char* say[] = { shell, CV_OS_WINDOWS ? "/c" : "-c",
                          CV_OS_WINDOWS ? "echo hello& echo here> here.txt& exit 3" : "echo hello; echo here > here.txt; exit 3", NULL };
    CHECK_EQ(cv_run(say, root, out, 30), 3);
    CHECK(t_os_holds(out, "hello"));
    snprintf(f, sizeof f, "%s%chere.txt", root, sep);         /* it ran in the folder asked (cmd prints a folder in */
    CHECK(t_os_holds(f, "here"));                            /* the console's code page, so ask for a file instead) */
    CHECK(cv_remove(f));
    const char* nap[] = { shell, CV_OS_WINDOWS ? "/c" : "-c", CV_OS_WINDOWS ? "ping -n 30 127.0.0.1" : "sleep 30", NULL };
    t0 = cv_now();
    CHECK_EQ(cv_run(nap, root, out, 0.5), -1);              /* killed */
    CHECK(cv_now() - t0 < 10);
    const char* none[] = { "ccxview-surely-no-such-program", NULL };
    CHECK(cv_run(none, root, out, 5) != 0);

    /* ---- clean up: everything removable through os.h ---- */
    CHECK(cv_remove(out));
    snprintf(f, sizeof f, "%s%ccfg", root, sep);
    CHECK(cv_remove(ini) && cv_rmdir(f));
    CHECK(cv_rmdir(dir));
    snprintf(f, sizeof f, "%s%cdeep", root, sep);
    CHECK(cv_rmdir(f) && cv_rmdir(root) && !cv_is_dir(root));
}

/* cgx.c on os.h: a stand-in cgx (a shell script; not on Windows, which runs only .exe)
   that checks how it is called and answers with geometry built from what it was given */
#include "../src/cgx.h"
static void test_cgx_run(void) {
    if (CV_OS_WINDOWS) return;
    char root[1024], fake[1100], script[1100], cgx[2048];
    snprintf(root, sizeof root, "build/t_cgx_%s", T_OS_UNI);
    CHECK(cv_mkdirs(root));
    snprintf(fake, sizeof fake, "%s/fake cgx", root);              /* a space in the name: no shell may split it */
    CHECK(t_os_write(fake,
        "#!/bin/sh\n"
        "[ \"$1\" = -bg ] && [ \"$2\" = _ccxview_eval.fbd ] || exit 9\n"
        "grep -q '^read model.fbd' _ccxview_eval.fbd || exit 8\n"
        "grep -qi '^ *quit' model.fbd && exit 7\n"              /* the script's own quit was dropped */
        "cat model.fbd > ccxvw0.fbd\n"
        "echo 'cgx says hi'\n"));
    const char* mk[] = { "/bin/chmod", "755", fake, NULL };
    CHECK_EQ(cv_run(mk, ".", "build/t_cgx_chmod.log", 10), 0);
    cv_remove("build/t_cgx_chmod.log");
    snprintf(script, sizeof script, "%s/model.fbd", root);
    CHECK(t_os_write(script, "PNT p1 1 2 3\nQUIT\n"));

    CHECK(cv_abs_path(fake, cgx, sizeof cgx));
    cv_cgx_result r;
    CHECK(cv_cgx_eval(cgx, script, &r));
    CHECK(r.fbd && strstr(r.fbd, "PNT p1 1 2 3") && !strstr(r.fbd, "QUIT"));
    CHECK(strstr(r.log, "cgx says hi") != NULL);
    cv_cgx_result_free(&r);

    /* a cgx that does not exist: an error, nothing left behind */
    CHECK(!cv_cgx_eval("/surely/not/cgx", script, &r));
    CHECK(r.err[0] && !r.fbd);
    cv_cgx_result_free(&r);

    CHECK(cv_remove(fake) && cv_remove(script) && cv_rmdir(root));
}
