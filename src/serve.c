/* serve.c -- see serve.h. */
#include "serve.h"
#include "frdblob.h"
#include "os.h"

/* written beside and renamed, so a reader never sees half a file */
static bool finish(FILE* o, bool ok, const char* tmp, const char* path) {
    ok = fclose(o) == 0 && ok;
    if (ok) ok = cv_rename(tmp, path);
    if (!ok) cv_remove(tmp);
    return ok;
}

static void say_error(long long id, const char* what) {
    printf("{\"id\":%lld,\"error\":\"%s\"}\n", id, what);
    fflush(stdout);
}

int cv_serve(const char* frd, const char* dir) {
    cv_map m;
    cv_frd f;
    const uint64_t mtime = cv_file_mtime(frd);
    if (!cv_map_open(&m, frd)) { printf("{\"error\":\"cannot open the file\"}\n"); return 1; }
    if (!cv_frd_parse(&f, m.data, m.size)) { printf("{\"error\":\"out of memory reading the file\"}\n"); return 1; }

    char path[2048], tmp[2100];
    snprintf(path, sizeof path, "%s/index.bin", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE* o = cv_fopen(tmp, "wb");
    if (!o || !finish(o, cv_frdblob_write(&f, m.size, o), tmp, path)) {
        printf("{\"error\":\"cannot write the model index\"}\n");
        return 1;
    }
    printf("{\"ready\":1,\"file\":\"index.bin\",\"bytes\":%llu,\"nodes\":%u,\"elems\":%u,\"steps\":%d}\n",
           (unsigned long long)cv_file_size(path), f.n_nodes, f.n_elems, f.n_steps);
    fflush(stdout);

    char line[64];
    while (fgets(line, sizeof line, stdin)) {
        unsigned id;
        if (sscanf(line, "get %u", &id) != 1) continue;
        /* a solver writing on: the mapping no longer matches what was indexed */
        if (cv_file_mtime(frd) != mtime || cv_file_size(frd) != m.size) { say_error(id, "the file changed: reload"); continue; }
        if (!cv_frdblob_field(&f, id)) { say_error(id, "no such field"); continue; }
        snprintf(path, sizeof path, "%s/f%u.bin", dir, id);
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        o = cv_fopen(tmp, "wb");
        if (!o || !finish(o, cv_frdblob_write_field(&f, id, o, NULL), tmp, path)) { say_error(id, "cannot decode the field"); continue; }
        printf("{\"id\":%u,\"file\":\"f%u.bin\",\"bytes\":%llu}\n", id, id, (unsigned long long)cv_file_size(path));
        fflush(stdout);
    }
    cv_frd_free(&f);
    free(f.msgs.a);
    cv_map_close(&m);
    return 0;
}
