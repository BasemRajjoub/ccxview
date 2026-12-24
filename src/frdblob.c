/* frdblob.c -- see frdblob.h. */
#include "frdblob.h"

static const char MAGIC[] = "CCXVIDX1";   /* 8 of them are written */
enum { MSG_KEEP = 200 };

typedef struct {
    char     magic[8];
    uint64_t total, src_bytes, n_conn;
    uint32_t n_nodes, n_elems, n_steps, n_msgs, n_vals, pad;
} blob_head;
typedef struct { int32_t step, inc; float time; int32_t modal, mode, ictype, nfields, pad; } blob_step;
typedef struct { char name[16]; char comp[CV_MAX_COMP][12]; int32_t ncomp, fmt, elnod, shear; } blob_field;
typedef struct { uint64_t where; uint32_t is_offset; char text[300]; } blob_msg;
typedef struct { uint32_t id, pad; uint64_t n; } blob_vals;
_Static_assert(sizeof(blob_head) == 56 && sizeof(blob_step) == 32 && sizeof(blob_field) == 416 &&
               sizeof(blob_msg) == 312 && sizeof(blob_vals) == 16, "blob layout");

static size_t pad8(size_t n) { return (8 - (n & 7)) & 7; }

static bool put(FILE* o, const void* p, size_t n, uint64_t* at) {
    static const char zero[8];
    *at += n + pad8(n);
    return (!n || fwrite(p, 1, n, o) == n) && fwrite(zero, 1, pad8(n), o) == pad8(n);
}

const cv_field_desc* cv_frdblob_field(const cv_frd* f, uint32_t id) {
    for (int s = 0; s < f->n_steps; s++) {
        if (id < (uint32_t)f->steps[s].nfields) return &f->steps[s].fields[id];
        id -= (uint32_t)f->steps[s].nfields;
    }
    return NULL;
}

size_t cv_frdblob_floats(const cv_frd* f, const cv_field_desc* d) {
    return (d->elnod ? cv_frd_slots(f) : (size_t)f->n_nodes) * (size_t)d->ncomp;
}

static float* decode(const cv_frd* f, const cv_field_desc* d, size_t* n, cv_msgs* msgs) {
    *n = cv_frdblob_floats(f, d);
    float* v = malloc(CV_MAX(*n, 1) * sizeof *v);
    if (!v) return NULL;
    if (d->elnod) cv_frd_read_elnod(f, d, v, msgs);
    else cv_frd_read_field(f, d, v, msgs);
    return v;
}

bool cv_frdblob_write_field(const cv_frd* f, uint32_t id, FILE* o, cv_msgs* msgs) {
    const cv_field_desc* d = cv_frdblob_field(f, id);
    if (!d) return false;
    size_t n;
    float* v = decode(f, d, &n, msgs);
    bool ok = v && fwrite(v, sizeof *v, n, o) == n;
    free(v);
    return ok;
}

static void add(uint32_t* ids, int* n, const cv_frd* f, int step, const char* name) {
    uint32_t id = 0;
    for (int s = 0; s < step; s++) id += (uint32_t)f->steps[s].nfields;
    for (int i = 0; i < f->steps[step].nfields; i++) {
        const cv_field_desc* d = &f->steps[step].fields[i];
        if (d->elnod || (name && strcmp(d->name, name))) continue;
        for (int k = 0; k < *n; k++) if (ids[k] == id + (uint32_t)i) return;
        ids[(*n)++] = id + (uint32_t)i;
        return;
    }
}

/* what the first view needs, so it shows without asking: the DISP the deformation scale
   comes from (the last that is no mode shape), the first increment's DISP and the field it
   opens on (app_load.c pick_default_field) */
static int first_view(const cv_frd* f, uint32_t ids[3]) {
    static const char* pref[] = { "DISP", "DISPREAL", "STRESS", "NDTEMP" };
    int n = 0;
    for (int s = f->n_steps - 1; s >= 0 && !n; s--)
        if (!f->steps[s].modal) add(ids, &n, f, s, "DISP");
    if (!f->n_steps) return n;
    add(ids, &n, f, 0, "DISP");
    int before = n;
    for (int p = 0; p < 4; p++) {
        for (int i = 0; i < f->steps[0].nfields; i++)
            if (!strcmp(f->steps[0].fields[i].name, pref[p])) { add(ids, &n, f, 0, pref[p]); return n; }
    }
    if (n == before) add(ids, &n, f, 0, NULL);
    return n;
}

bool cv_frdblob_write(const cv_frd* f, uint64_t src_bytes, FILE* o) {
    uint32_t ids[3];
    int nv = first_view(f, ids);
    blob_head h = { .src_bytes = src_bytes, .n_conn = f->n_elems ? f->eoff[f->n_elems] : 0, .n_nodes = f->n_nodes,
                    .n_elems = f->n_elems, .n_steps = (uint32_t)f->n_steps,
                    .n_msgs = (uint32_t)CV_MIN(f->msgs.n, MSG_KEEP), .n_vals = (uint32_t)nv };
    memcpy(h.magic, MAGIC, 8);
    uint64_t at = 0;
    bool ok = put(o, &h, sizeof h, &at) && put(o, &f->head, sizeof f->head, &at)
           && put(o, f->node_id, (size_t)h.n_nodes * 4, &at) && put(o, f->xyz, (size_t)h.n_nodes * 12, &at)
           && put(o, f->elem_id, (size_t)h.n_elems * 4, &at) && put(o, f->etype, h.n_elems, &at)
           && put(o, f->emat, (size_t)h.n_elems * 4, &at) && put(o, f->egrp, (size_t)h.n_elems * 4, &at)
           && put(o, f->eoff, ((size_t)h.n_elems + 1) * 4, &at) && put(o, f->conn, (size_t)h.n_conn * 4, &at);
    for (int s = 0; ok && s < f->n_steps; s++) {
        const cv_step* st = &f->steps[s];
        blob_step b = { st->step, st->inc, st->time, st->modal, st->mode, st->ictype, st->nfields, 0 };
        ok = put(o, &b, sizeof b, &at);
        for (int i = 0; ok && i < st->nfields; i++) {
            const cv_field_desc* d = &st->fields[i];
            blob_field bf = { .ncomp = d->ncomp, .fmt = d->fmt, .elnod = d->elnod, .shear = d->shear_yzx };
            memcpy(bf.name, d->name, sizeof bf.name);
            memcpy(bf.comp, d->comp, sizeof bf.comp);
            ok = put(o, &bf, sizeof bf, &at);
        }
    }
    for (uint32_t i = 0; ok && i < h.n_msgs; i++) {
        blob_msg m = { .where = f->msgs.a[i].where, .is_offset = f->msgs.a[i].is_offset };
        memcpy(m.text, f->msgs.a[i].text, sizeof m.text);
        ok = put(o, &m, sizeof m, &at);
    }
    for (int k = 0; ok && k < nv; k++) {
        size_t n;
        float* v = decode(f, cv_frdblob_field(f, ids[k]), &n, NULL);
        blob_vals bv = { ids[k], 0, n };
        ok = v && put(o, &bv, sizeof bv, &at) && put(o, v, n * sizeof *v, &at);
        free(v);
    }
    h.total = at;                                   /* a cut file is told by this */
    return ok && fseek(o, 0, SEEK_SET) == 0 && fwrite(&h, sizeof h, 1, o) == 1;
}

bool cv_frdblob_is(const char* data, size_t size);
uint64_t cv_frdblob_src_bytes(const char* data, size_t size) {
    return size >= sizeof(blob_head) && cv_frdblob_is(data, size) ? ((const blob_head*)data)->src_bytes : 0;
}

bool cv_frdblob_is(const char* data, size_t size) { return size >= 8 && !memcmp(data, MAGIC, 8); }

typedef struct { const char* p; size_t left; } reader;

/* the next n bytes (and their padding), or NULL past the end */
static const void* take(reader* r, uint64_t count, size_t each) {
    if (count > r->left / each) return NULL;
    size_t n = (size_t)count * each, step = n + pad8(n);
    if (step > r->left) return NULL;
    const void* p = r->p;
    r->p += step; r->left -= step;
    return p;
}

static void* copy(reader* r, uint64_t count, size_t each) {
    const void* p = take(r, count, each);
    if (!p) return NULL;
    void* c = malloc(count ? (size_t)count * each : 1);
    if (c) memcpy(c, p, (size_t)count * each);
    return c;
}

bool cv_frdblob_load(cv_frd* f, const char* data, size_t size, cv_blob_vals_fn vals, void* user, char* err, size_t errn) {
    memset(f, 0, sizeof *f);
    reader r = { data, size };
    const blob_head* h = take(&r, 1, sizeof *h);
    if (!h || memcmp(h->magic, MAGIC, 8) || h->total != size) goto bad;
    const cv_frd_head* head = take(&r, 1, sizeof *head);
    if (!head || h->n_nodes >= UINT32_MAX / 3 || h->n_elems >= UINT32_MAX - 1) goto bad;
    f->head = *head;
    f->n_nodes = h->n_nodes;
    f->n_elems = h->n_elems;
    if (!(f->node_id = copy(&r, f->n_nodes, 4)) || !(f->xyz = copy(&r, f->n_nodes, 12)) ||
        !(f->elem_id = copy(&r, f->n_elems, 4)) || !(f->etype = copy(&r, f->n_elems, 1)) ||
        !(f->emat = copy(&r, f->n_elems, 4)) || !(f->egrp = copy(&r, f->n_elems, 4)) ||
        !(f->eoff = copy(&r, (uint64_t)f->n_elems + 1, 4)) || !(f->conn = copy(&r, h->n_conn, 4))) goto bad;
    if (f->eoff[0] || f->eoff[f->n_elems] != h->n_conn) goto bad;
    for (uint32_t e = 0; e < f->n_elems; e++) if (f->eoff[e + 1] < f->eoff[e]) goto bad;
    for (uint64_t i = 0; i < h->n_conn; i++) if (f->conn[i] >= f->n_nodes) goto bad;
    if (h->n_steps > r.left / sizeof(blob_step)) goto bad;
    if (!(f->steps = calloc(h->n_steps ? h->n_steps : 1, sizeof *f->steps))) goto bad;
    uint32_t id = 0;
    for (uint32_t s = 0; s < h->n_steps; s++) {
        const blob_step* b = take(&r, 1, sizeof *b);
        if (!b || b->nfields < 0 || (size_t)b->nfields > r.left / sizeof(blob_field)) goto bad;
        cv_step* st = &f->steps[f->n_steps++];
        *st = (cv_step){ .step = b->step, .inc = b->inc, .time = b->time, .modal = b->modal != 0, .mode = b->mode,
                         .ictype = b->ictype, .nfields = 0 };
        if (!(st->fields = calloc(b->nfields ? (size_t)b->nfields : 1, sizeof *st->fields))) goto bad;
        for (int i = 0; i < b->nfields; i++) {
            const blob_field* bf = take(&r, 1, sizeof *bf);
            if (!bf || bf->ncomp < 1 || bf->ncomp > CV_MAX_COMP) goto bad;
            cv_field_desc* d = &st->fields[st->nfields++];
            memcpy(d->name, bf->name, sizeof d->name - 1);
            memcpy(d->comp, bf->comp, sizeof d->comp);
            for (int c = 0; c < CV_MAX_COMP; c++) d->comp[c][sizeof d->comp[c] - 1] = 0;
            d->ncomp = bf->ncomp; d->fmt = bf->fmt; d->elnod = bf->elnod != 0; d->shear_yzx = bf->shear != 0;
            d->data_off = id++;
        }
    }
    for (uint32_t i = 0; i < h->n_msgs; i++) {
        const blob_msg* m = take(&r, 1, sizeof *m);
        if (!m) goto bad;
        char text[sizeof m->text];
        memcpy(text, m->text, sizeof text);
        text[sizeof text - 1] = 0;
        cv_msg_add(&f->msgs, m->where, m->is_offset != 0, text);
    }
    for (uint32_t k = 0; k < h->n_vals; k++) {
        const blob_vals* bv = take(&r, 1, sizeof *bv);
        const cv_field_desc* d = bv ? cv_frdblob_field(f, bv->id) : NULL;
        if (!d || bv->n != cv_frdblob_floats(f, d)) goto bad;
        const float* v = take(&r, bv->n, sizeof *v);
        if (!v) goto bad;
        if (vals) vals(user, bv->id, v, (size_t)bv->n);
    }
    if (!cv_frd_build_maps(f, NULL, NULL)) goto bad;
    return true;
bad:
    snprintf(err, errn, "the model index is damaged or too large for this view");
    cv_frd_free(f);
    free(f->msgs.a);
    memset(&f->msgs, 0, sizeof f->msgs);
    return false;
}
