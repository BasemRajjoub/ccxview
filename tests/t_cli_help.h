/* t_cli_help.h -- the --help text names every option sokol_main reads, and the
   lookup that tells an unknown option from a known one that lost its value. */
#include "../src/cli_help.h"

static void test_cli_help(void) {
    CHECK(cv_help_knows("--help") && cv_help_knows("-h") && cv_help_knows("-v") && cv_help_knows("--version"));
    CHECK(cv_help_knows("--fly") && cv_help_knows("--fly-clip") && cv_help_knows("--shot"));
    CHECK(!cv_help_knows("--fl") && !cv_help_knows("--nonsense") && !cv_help_knows("-") && !cv_help_knows("model.frd"));
    FILE* fp = fopen("src/app.c", "rb");
    CHECK(fp != NULL);
    if (!fp) return;
    static char src[1 << 20];
    size_t n = fread(src, 1, sizeof src - 1, fp);
    fclose(fp);
    src[n] = 0;
    int seen = 0;
    const char* key = "argv[i], \"";
    for (const char* p = src; (p = strstr(p, key)); ) {
        p += strlen(key);
        char opt[64];
        size_t k = 0;
        while (p[k] && p[k] != '"' && k < sizeof opt - 1) { opt[k] = p[k]; k++; }
        opt[k] = 0;
        if (opt[0] != '-' || !strcmp(opt, "-psn_")) continue;   /* -psn_: macOS Finder, not an option */
        seen++;
        if (!cv_help_knows(opt)) { printf("  --help does not name %s\n", opt); CHECK(0); }
    }
    CHECK(seen > 100);
}
