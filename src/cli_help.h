/* cli_help.h -- the command line's help text (--help / -h) and a lookup of the
   options it names, so an unknown option is reported instead of opened as a
   model and a known one that lost its value says so. A unit test keeps the text
   in step with every option sokol_main reads. Headless. */
#ifndef CV_CLI_HELP_H
#define CV_CLI_HELP_H

#include <stdbool.h>
#include <stdio.h>

/* the whole text: usage, the options by group, a few examples */
const char* cv_help_text(void);
/* print it, the version on the first line */
void cv_help_print(FILE* f, const char* version);
/* whether the text names this option ("--shot", "-h") as a whole word */
bool cv_help_knows(const char* opt);

#endif
