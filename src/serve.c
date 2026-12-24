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

/* the rows of `nodes` in every nodal field called name, field by field: a history in one go */
static bool series(const cv_frd* f, const char* name, const uint32_t* nodes, int nn, FILE* o) {
    float* v = NULL;
    size_t cap = 0;
    bool ok = true;
    for (int s = 0; ok && s < f->n_steps; s++)
        for (int i = 0; ok && i < f->steps[s].nfields; i++) {
            const cv_field_desc* d = &f->steps[s].fields[i];
            if (d->elnod || strcmp(d->name, name)) continue;
            const size_t need = (size_t)f->n_nodes * (size_t)d->ncomp;
            if (need > cap) { float* nv = realloc(v, need * sizeof *v); if (!nv) { ok = false; break; } v = nv; cap = need; }
            cv_frd_read_field(f, d, v, NULL);
            for (int k = 0; ok && k < nn; k++)
                ok = fwrite(v + (size_t)nodes[k] * d->ncomp, sizeof *v, (size_t)d->ncomp, o) == (size_t)d->ncomp;
        }
    free(v);
    return ok;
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
    /* not kept mapped while waiting: Windows would not let the solver write the file again */
    const size_t size = m.size;
    cv_map_close(&m);

    char line[2048];
    while (fgets(line, sizeof line, stdin)) {
        unsigned id;
        char name[16];
        uint32_t nodes[64];
        int nn = 0, at = 0;
        if (sscanf(line, "series %u %15s%n", &id, name, &at) == 2) {   /* series TAG NAME NODE... */
            unsigned node;
            int used;
            for (const char* p = line + at; nn < 64 && sscanf(p, "%u%n", &node, &used) == 1 && node < f.n_nodes; p += used)
                nodes[nn++] = node;
            if (!nn) { say_error(id, "no such node"); continue; }
        } else if (sscanf(line, "get %u", &id) != 1) continue;
        /* a solver writing on: the mapping no longer matches what was indexed */
        if (cv_file_mtime(frd) != mtime || cv_file_size(frd) != size) { say_error(id, "the file changed: reload"); continue; }
        if (!nn && !cv_frdblob_field(&f, id)) { say_error(id, "no such field"); continue; }
        snprintf(path, sizeof path, "%s/f%u.bin", dir, id);
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        if (!cv_map_open(&m, frd) || m.size != size) { cv_map_close(&m); say_error(id, "the file changed: reload"); continue; }
        f.data = m.data;
        o = cv_fopen(tmp, "wb");
        const bool ok = o && finish(o, nn ? series(&f, name, nodes, nn, o) : cv_frdblob_write_field(&f, id, o, NULL), tmp, path);
        f.data = NULL;
        cv_map_close(&m);
        if (!ok) { say_error(id, "cannot decode the field"); continue; }
        printf("{\"id\":%u,\"file\":\"f%u.bin\",\"bytes\":%llu}\n", id, id, (unsigned long long)cv_file_size(path));
        fflush(stdout);
    }
    cv_frd_free(&f);
    free(f.msgs.a);
    return 0;
}
