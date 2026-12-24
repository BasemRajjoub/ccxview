/* frdblob.h -- a parsed .frd as one block: mesh, steps and field list, no field values
   but a few. The VS Code extension's server (serve.c) writes it for models too large for
   the page, which loads it instead of the .frd and asks for the other fields one by one.
   Values are float32 as cv_frd_read_field / _elnod give them. Little-endian. */
#ifndef CV_FRDBLOB_H
#define CV_FRDBLOB_H

#include "frd.h"

/* a field's values in the blob: id, then nfloats floats at vals (copy them) */
typedef void (*cv_blob_vals_fn)(void* user, uint32_t id, const float* vals, size_t nfloats);

bool cv_frdblob_write(const cv_frd* f, uint64_t src_bytes, FILE* o);
bool cv_frdblob_is(const char* data, size_t size);
uint64_t cv_frdblob_src_bytes(const char* data, size_t size);   /* the .frd's size, 0: no blob */
/* f as cv_frd_parse leaves it, but with no data: each field's data_off is its id, and the
   caller sets f->gen. false: err says why, f is empty. */
bool cv_frdblob_load(cv_frd* f, const char* data, size_t size, cv_blob_vals_fn vals, void* user, char* err, size_t errn);

/* floats in field id of a parsed .frd (0: no such field), and the field decoded */
const cv_field_desc* cv_frdblob_field(const cv_frd* f, uint32_t id);
size_t cv_frdblob_floats(const cv_frd* f, const cv_field_desc* d);
bool cv_frdblob_write_field(const cv_frd* f, uint32_t id, FILE* o, cv_msgs* msgs);

#endif
