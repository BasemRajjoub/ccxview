/* export_vtu.c -- see export_vtu.h. Raw appended XML: the header names each array's byte
   offset in the appended block, which holds a UInt64 byte count then the data (little endian,
   as every platform ccxview runs on). */
#include "export_vtu.h"
#include "export.h"
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

static void make_dir(const char* p) {
#ifdef _WIN32
    _mkdir(p);
#else
    mkdir(p, 0777);
#endif
}

static bool wanted(const cv_frd* f, uint32_t e, const uint8_t* vis) {
    int t = f->etype[e];
    if (vis && !vis[e]) return false;
    return cv_frd_type_nodes(t) > 0 && cv_vtk_cell_type(t) != 0;
}

/* the name as an XML attribute value */
static void xml_name(const char* s, char* out, size_t n) {
    size_t k = 0;
    for (; *s && k + 1 < n; s++) out[k++] = (*s == '"' || *s == '<' || *s == '&' || *s == '>') ? '_' : *s;
    out[k] = 0;
}

static bool nodal(const cv_field_desc* d) { return !d->elnod && d->ncomp > 0; }

/* one array's declaration; *off advances past its count word and data */
static void decl(FILE* o, const char* type, const char* name, int ncomp, uint64_t bytes, uint64_t* off) {
    fprintf(o, "<DataArray type=\"%s\" Name=\"%s\" NumberOfComponents=\"%d\" format=\"appended\" offset=\"%llu\"/>\n",
            type, name, ncomp, (unsigned long long)*off);
    *off += 8 + bytes;
}

static bool put_array(FILE* o, const void* p, uint64_t bytes) {
    return fwrite(&bytes, 8, 1, o) == 1 && (bytes == 0 || fwrite(p, 1, (size_t)bytes, o) == bytes);
}

bool cv_export_vtu(const char* path, const cv_frd* f, int s, const uint8_t* vis) {
    if (s < 0 || s >= f->n_steps) return false;
    const cv_step* st = &f->steps[s];
    uint32_t nc = 0, nconn = 0;
    for (uint32_t e = 0; e < f->n_elems; e++)
        if (wanted(f, e, vis)) { nc++; nconn += (uint32_t)cv_frd_type_nodes(f->etype[e]); }
    int32_t* conn = malloc(sizeof(int32_t) * CV_MAX(nconn, 1));
    int32_t* offs = malloc(sizeof(int32_t) * CV_MAX(nc, 1));
    uint8_t* types = malloc(CV_MAX(nc, 1));
    int32_t* cd = malloc(sizeof(int32_t) * 3 * CV_MAX(nc, 1));      /* material, group, element id */
    size_t fmax = 1;
    for (int i = 0; i < st->nfields; i++) if (nodal(&st->fields[i])) fmax = CV_MAX(fmax, (size_t)st->fields[i].ncomp);
    float* buf = malloc(sizeof(float) * fmax * CV_MAX(f->n_nodes, 1));
    FILE* o = fopen(path, "wb");
    bool ok = conn && offs && types && cd && buf && o;
    if (!ok) goto done;

    uint32_t k = 0, c = 0;
    for (uint32_t e = 0; e < f->n_elems; e++) {
        if (!wanted(f, e, vis)) continue;
        int t = f->etype[e], nn = cv_frd_type_nodes(t);
        for (int i = 0; i < nn; i++) conn[k++] = (int32_t)f->conn[f->eoff[e] + (uint32_t)cv_vtk_src_pos(t, nn, i)];
        offs[c] = (int32_t)k;
        types[c] = (uint8_t)cv_vtk_cell_type(t);
        cd[c] = (int32_t)f->emat[e];
        cd[nc + c] = (int32_t)f->egrp[e];
        cd[2 * nc + c] = (int32_t)f->elem_id[e];
        c++;
    }

    uint64_t off = 0, nn64 = f->n_nodes;
    fprintf(o, "<?xml version=\"1.0\"?>\n<VTKFile type=\"UnstructuredGrid\" version=\"1.0\" byte_order=\"LittleEndian\" header_type=\"UInt64\">\n"
               "<UnstructuredGrid>\n<Piece NumberOfPoints=\"%u\" NumberOfCells=\"%u\">\n<PointData>\n", f->n_nodes, nc);
    for (int i = 0; i < st->nfields; i++) {
        char nm[32];
        if (!nodal(&st->fields[i])) continue;
        xml_name(st->fields[i].name, nm, sizeof nm);
        decl(o, "Float32", nm, st->fields[i].ncomp, nn64 * 4 * (uint64_t)st->fields[i].ncomp, &off);
    }
    fprintf(o, "</PointData>\n<CellData>\n");
    decl(o, "Int32", "material", 1, 4ull * nc, &off);
    decl(o, "Int32", "group", 1, 4ull * nc, &off);
    decl(o, "Int32", "elem_id", 1, 4ull * nc, &off);
    fprintf(o, "</CellData>\n<Points>\n");
    decl(o, "Float32", "Points", 3, nn64 * 12, &off);
    fprintf(o, "</Points>\n<Cells>\n");
    decl(o, "Int32", "connectivity", 1, 4ull * nconn, &off);
    decl(o, "Int32", "offsets", 1, 4ull * nc, &off);
    decl(o, "UInt8", "types", 1, nc, &off);
    fprintf(o, "</Cells>\n</Piece>\n</UnstructuredGrid>\n<AppendedData encoding=\"raw\">\n_");

    for (int i = 0; i < st->nfields && ok; i++) {
        const cv_field_desc* d = &st->fields[i];
        if (!nodal(d)) continue;
        cv_frd_read_field(f, d, buf, NULL);                  /* NaN where a node has no value */
        ok = put_array(o, buf, nn64 * 4 * (uint64_t)d->ncomp);
    }
    ok = ok && put_array(o, cd, 4ull * nc) && put_array(o, cd + nc, 4ull * nc) && put_array(o, cd + 2 * nc, 4ull * nc)
            && put_array(o, f->xyz, nn64 * 12) && put_array(o, conn, 4ull * nconn)
            && put_array(o, offs, 4ull * nc) && put_array(o, types, nc);
    fprintf(o, "\n</AppendedData>\n</VTKFile>\n");
done:
    if (o && fclose(o) != 0) ok = false;
    free(conn); free(offs); free(types); free(cd); free(buf);
    return ok;
}

static uint64_t file_size(const char* path) {
    FILE* o = fopen(path, "rb");
    if (!o) return 0;
    fseek(o, 0, SEEK_END);
    long n = ftell(o);
    fclose(o);
    return n > 0 ? (uint64_t)n : 0;
}

int cv_export_pvd(const char* dir, const char* name, const cv_frd* f, const uint8_t* vis, uint64_t* bytes) {
    char sub[1200], path[1300], pvd[1300];
    snprintf(sub, sizeof sub, "%s/%s", dir, name);
    snprintf(pvd, sizeof pvd, "%s/%s.pvd", dir, name);
    make_dir(sub);
    if (bytes) *bytes = 0;
    FILE* o = fopen(pvd, "wb");
    if (!o) return -1;
    fprintf(o, "<?xml version=\"1.0\"?>\n<VTKFile type=\"Collection\" version=\"0.1\" byte_order=\"LittleEndian\">\n<Collection>\n");
    int n = 0;
    for (int s = 0; s < f->n_steps; s++) {
        snprintf(path, sizeof path, "%s/%s_%04d.vtu", sub, name, s + 1);
        if (!cv_export_vtu(path, f, s, vis)) { n = -1; break; }
        if (bytes) *bytes += file_size(path);
        fprintf(o, "<DataSet timestep=\"%.9g\" part=\"0\" file=\"%s/%s_%04d.vtu\"/>\n", (double)f->steps[s].time, name, name, s + 1);
        n++;
    }
    fprintf(o, "</Collection>\n</VTKFile>\n");
    if (fclose(o) != 0) n = -1;
    return n;
}
