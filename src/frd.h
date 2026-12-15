/* frd.h -- CalculiX .frd reader (ASCII + binary).

   Two stages, so a 1 GB file opens at the cost of its geometry:
     cv_frd_parse()      one pass: nodes, elements, and an INDEX of every field
                         (name, components, byte offset) -- no field values;
     cv_frd_read_field() decodes one field of one step on demand.

   Never fails on bad input: unreadable records are skipped and reported in
   `msgs`; the only false return is running out of memory. */
#ifndef CV_FRD_H
#define CV_FRD_H

#include "base.h"

enum { CV_MAX_COMP = 32 };

typedef struct {
    char     name[16];
    int      ncomp;                      /* stored components (pseudo "ALL" excluded) */
    char     comp[CV_MAX_COMP][12];
    int      fmt;                        /* 1 ASCII, 2 binary float, 3 binary double */
    uint64_t data_off;                   /* byte offset of the first data record */
    uint64_t line;                       /* 1-based line of data_off (ASCII) */
    uint32_t n_rec;                      /* binary: records per 6-component pass */
    bool     elnod;                      /* IRTYPE 3: a value at each node of each element (the values
                                            jump between elements); cv_frd_read_elnod decodes it */
    bool     shear_yzx;                  /* stored as XX YY ZZ YZ ZX XY (FEMaster); comp[] and
                                            the decoded values are in the usual XY YZ ZX order */
} cv_field_desc;

typedef struct {
    int            step, inc;
    float          time;           /* for a modal increment: the eigenfrequency */
    bool           modal;          /* *FREQUENCY / buckling mode: amplitude is arbitrary */
    int            mode;           /* its mode number (1PMODE), 0 none */
    int            ictype;         /* the 100CL analysis type: 0 static, 1 time step, 2 frequency,
                                      3 load step, 4 user named; -1 not given */
    int            nfields;
    cv_field_desc* fields;
} cv_step;

/* node id -> dense index. Flat table when ids are dense, else open addressing. */
typedef struct {
    uint32_t* flat;  uint32_t flat_n;
    uint32_t* keys;  uint32_t* vals; uint32_t hcap;
} cv_idmap;

/* The 1U records CalculiX writes at the top of the file: the deck's *HEADING
   line, then USER, DATE, TIME, HOST, PGM, VERSION ... Each "" when not there. */
typedef struct {
    char code[24];                 /* the 1C record: the solver code ("FEMaster" for FEMAST) */
    char heading[80], user[40], date[32], time[16], host[40], pgm[24], version[40];
} cv_frd_head;

typedef struct {
    const char* data;  size_t size;      /* not owned: the caller's mapping */
    cv_frd_head head;

    uint32_t  n_nodes;
    uint32_t* node_id;
    float*    xyz;                       /* 3 * n_nodes */
    cv_idmap  idmap;
    cv_idmap  emap;                      /* element id -> index */

    uint32_t  n_elems;                   /* CSR connectivity, dense node indices */
    uint32_t* elem_id;
    uint8_t*  etype;                     /* FRD type code 1..12 */
    uint32_t* emat;                      /* raw material number */
    uint32_t* egrp;                      /* raw group number */
    uint32_t* eoff;                      /* n_elems + 1 */
    uint32_t* conn;

    int       n_steps;
    cv_step*  steps;

    /* a generated model (sample.h) has no data: gen computes a field's values (out as
       cv_frd_read_field's, NaN before); cv_frd_free gives gen_user back to gen_free */
    void    (*gen)(void* user, const cv_field_desc* d, float* out);
    void    (*gen_free)(void* user);
    void*     gen_user;

    cv_msgs   msgs;
} cv_frd;

bool     cv_frd_parse(cv_frd* f, const char* data, size_t size);
void     cv_frd_free(cv_frd* f);
uint32_t cv_frd_node_index(const cv_frd* f, uint32_t id);   /* UINT32_MAX if absent */
uint32_t cv_frd_elem_index(const cv_frd* f, uint32_t id);   /* UINT32_MAX if absent */
/* How cv_frd_match_elems resolved the elements of `from`. */
typedef struct {
    uint32_t by_id, by_nodes, none;
    bool     shifted;                    /* every by_nodes match at one id offset: */
    int64_t  offset;                     /* to id - from id */
} cv_elem_match;
/* Per element of `from`, the index of the same element in `to` (UINT32_MAX none);
   malloc'd, NULL on OOM. Ids are not trusted blindly: some solvers renumber
   elements (FEMaster writes them from 0, its deck from 1). The same id counts when
   it has the same nodes (by node id, any order), else the element of `to` with
   those nodes; failing both, the same id while most ids agreed (CalculiX expands
   shells into solids with new nodes but keeps element numbers). info may be NULL. */
uint32_t* cv_frd_match_elems(const cv_frd* from, const cv_frd* to, cv_elem_match* info);
/* (Re)build the node and element id maps from node_id / elem_id; false on OOM. */
bool     cv_frd_build_maps(cv_frd* f, size_t* node_dups, size_t* elem_dups);

/* Decode one field into out[node * ncomp + c]. Nodes without a value get NaN; an element-nodal
   field (d->elnod) has none per node: all NaN. 
   Problems go to `msgs` (may be NULL). */
void     cv_frd_read_field(const cv_frd* f, const cv_field_desc* d, float* out, cv_msgs* msgs);

/* Element-nodal values (d->elnod): out[slot * ncomp + c], a slot being a position in conn[]
   (eoff[e] + the node's place in element e), so every element keeps its own value at a shared
   node. NaN where there is none. out holds cv_frd_slots(f) * ncomp floats. A record names its
   element and the node's NUMBER; the slot is found by looking the node up in that element's
   connectivity (a node not in the element: reported, ignored). */
size_t   cv_frd_slots(const cv_frd* f);
void     cv_frd_read_elnod(const cv_frd* f, const cv_field_desc* d, float* out, cv_msgs* msgs);

int         cv_frd_type_nodes(int frd_type);   /* nodes per element, 0 if unknown */
const char* cv_frd_type_name(int frd_type);   /* CV_PYR5 too: "Pyramid5" */

/* A pyramid is no .frd type: CalculiX writes a C3D5 as a Hex8 with its top four nodes
   the apex, and the .inp reader keeps one so. Any Hex8 one face of which has four
   distinct corners and the other four nodes one is taken as a pyramid; the element
   stays type 1, CV_PYR5 is what it is shown, grouped, filtered and measured as. */
enum { CV_PYR5 = 13 };
/* hex8 c: a pyramid? out (may be NULL): the base, its corners turning about the apex
   right-handed (as C3D5 numbers them), then the apex */
bool cv_hex_pyramid(const uint32_t c[8], uint32_t out[5]);
int  cv_elem_type(const cv_frd* f, uint32_t e);   /* etype[e], CV_PYR5 for a pyramid */

/* The 1UDATE text ("30.september.2026", as CalculiX writes it) as ISO 8601,
   "2026-09-30"; false (out empty) when it does not read as a date */
bool cv_frd_date_iso(const char* date, char* out, size_t n);

/* Parse a number the way FRD writes it: E12.5, Fortran 'D' exponents, blanks. */
bool cv_parse_num(const char* s, const char* e, double* out);

#endif
