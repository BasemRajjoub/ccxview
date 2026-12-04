/* export_vtu.h -- every increment of a result as ParaView files: one XML .vtu (unstructured
   grid, raw appended data) per increment with all its nodal fields as point data, and a
   .pvd collection that gives each its time. Headless. */
#ifndef CV_EXPORT_VTU_H
#define CV_EXPORT_VTU_H

#include "frd.h"

/* One .vtu for step s of f: the mesh (cells as cv_export_vtk writes them, vis may be NULL),
   and each nodal field of the step under its .frd name (scalar 1, vector 3, tensor 6
   components; DISP among them, for Warp By Vector). Decodes one field at a time. */
bool cv_export_vtu(const char* path, const cv_frd* f, int s, const uint8_t* vis);

/* <dir>/<name>/<name>_0001.vtu ... one per increment, and <dir>/<name>.pvd (file= relative).
   Returns the number of increments written, -1 when a file could not be written.
   bytes (may be NULL): total size written. */
int cv_export_pvd(const char* dir, const char* name, const cv_frd* f, const uint8_t* vis, uint64_t* bytes);

#endif
