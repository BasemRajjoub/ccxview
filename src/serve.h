/* serve.h -- "--serve FILE --serve-dir DIR": the file side of the VS Code tab for models
   too large for it. The .frd stays here, mapped; DIR gets index.bin (frdblob.h) and then
   one f<id>.bin per "get <id>" line on stdin. Each answer is a JSON line on stdout. No
   window. Ends when stdin does. */
#ifndef CV_SERVE_H
#define CV_SERVE_H

int cv_serve(const char* frd, const char* dir);   /* the exit code */

#endif
