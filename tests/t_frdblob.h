/* t_frdblob.h -- the served model's index: parse, write, load back. */
#include "../src/frdblob.h"

typedef struct { int n; uint32_t id[8]; size_t floats[8]; } t_blob_vals;
static void t_blob_got(void* user, uint32_t id, const float* v, size_t n) {
    t_blob_vals* g = user;
    (void)v;
    if (g->n < 8) { g->id[g->n] = id; g->floats[g->n] = n; }
    g->n++;
}

static void t_frdblob_file(const char* path) {
    cv_map m;
    if (!cv_map_open(&m, path)) return;
    cv_frd f, g;
    CHECK(cv_frd_parse(&f, m.data, m.size));
    FILE* o = fopen("build/t_blob.bin", "w+b");
    CHECK(o && cv_frdblob_write(&f, m.size, o));
    long len = 0;
    fseek(o, 0, SEEK_END); len = ftell(o); rewind(o);
    char* b = malloc((size_t)len);
    CHECK(b && fread(b, 1, (size_t)len, o) == (size_t)len);
    fclose(o);
    char err[128];
    t_blob_vals got = {0};
    CHECK(cv_frdblob_is(b, (size_t)len));
    CHECK(cv_frdblob_load(&g, b, (size_t)len, t_blob_got, &got, err, sizeof err));
    CHECK_EQ(g.n_nodes, f.n_nodes);
    CHECK_EQ(g.n_elems, f.n_elems);
    CHECK_EQ(g.n_steps, f.n_steps);
    CHECK(!memcmp(g.xyz, f.xyz, (size_t)f.n_nodes * 12));
    CHECK(!memcmp(g.conn, f.conn, (size_t)f.eoff[f.n_elems] * 4));
    CHECK(!memcmp(g.node_id, f.node_id, (size_t)f.n_nodes * 4));
    if (f.n_steps) CHECK(got.n >= 1);
    for (int k = 0; k < got.n && k < 8; k++)
        CHECK_EQ(got.floats[k], cv_frdblob_floats(&f, cv_frdblob_field(&f, got.id[k])));
    uint32_t id = 0;
    for (int s = 0; s < g.n_steps; s++)
        for (int i = 0; i < g.steps[s].nfields; i++, id++) {
            CHECK_EQ(g.steps[s].fields[i].data_off, id);
            CHECK(!strcmp(g.steps[s].fields[i].name, f.steps[s].fields[i].name));
        }
    cv_frd_free(&g);
    free(g.msgs.a);
    /* every cut and some damage is refused, none crashes */
    for (long n = 0; n < len; n += len / 97 + 1) {
        CHECK(!cv_frdblob_load(&g, b, (size_t)n, NULL, NULL, err, sizeof err));
    }
    for (long i = 8; i < len && i < 4000; i += 13) {
        const char was = b[i];
        b[i] = (char)0xff;
        if (cv_frdblob_load(&g, b, (size_t)len, NULL, NULL, err, sizeof err)) { cv_frd_free(&g); free(g.msgs.a); }
        b[i] = was;
    }
    free(b);
    cv_frd_free(&f);
    free(f.msgs.a);
    cv_map_close(&m);
}
