/* prof.h -- the optional frame profiler: off unless CCXVIEW_PROF=1 or --prof.

   Every timed region calls cv_pnow() before and cv_padd() after. Both are inline and
   do nothing (one branch on cv_prof_on) unless profiling was asked for, so the normal
   program pays no measurable price. With it on, each drawn frame writes one line to
   stderr: "@PF <frame> <time> skips=.. stt=.. stp=.. st=.. " then milliseconds for
   every slot below. A scenario (--prof-scenario / CCXVIEW_PROF_SCENARIO) drives
   Animate, Play and view navigation with synthetic input for repeatable runs; see
   docs/build.md "Profiling". */
#ifndef CV_PROF_H
#define CV_PROF_H

#include <stdbool.h>
#include "os.h"

enum {
    CV_PF_TOTAL, CV_PF_ANIM, CV_PF_PLAY, CV_PF_UI, CV_PF_SETUP, CV_PF_LABELS, CV_PF_SHADOW,
    CV_PF_DEPTH, CV_PF_FLOOR, CV_PF_DRAW, CV_PF_SNK, CV_PF_COMMIT, CV_PF_IDLE, CV_PF_NAV,
    CV_PF_PSET, CV_PF_SETPOS, CV_PF_DISP, CV_PF_FIELD, CV_PF_DECODE, CV_PF_NORMALS,
    CV_PF_SHAPE_BLEND, CV_PF_SHAPE_FOLLOW, CV_PF_INTERP_FIELD, CV_PF_BLEND_FILL, CV_PF_TCHANGED,
    CV_PF_DECKHL, CV_PF_DBCONTACT, CV_PF_CDISP, CV_PF_CD_BUILD, CV_PF_CD_DRAW, CV_PF_CD_SEARCH,
    CV_PF_CD_PROJ,
    CV_PF_N
};

/* Scenario bits: what the profiler drives while it measures */
enum { CV_PF_SC_ANIM = 1, CV_PF_SC_PLAY = 2, CV_PF_SC_PLAYD = 4, CV_PF_SC_NAV = 8 };

extern int cv_prof_on;                      /* 0 off; set by cv_prof_enable() / cv_prof_init() */

double cv_now(void);
static inline double cv_pnow(void) { return cv_prof_on ? cv_now() : 0.0; }
void cv_prof_add(int slot, double dt);
static inline void cv_padd(int slot, double dt) { if (cv_prof_on && dt > 0.0) cv_prof_add(slot, dt); }

void cv_prof_init(void);                    /* startup: CCXVIEW_PROF, CCXVIEW_PROF_SCENARIO, CCXVIEW_PROF_FRAMES */
void cv_prof_enable(void);                  /* --prof */
int  cv_prof_scenario_bits(const char* list);   /* "anim,play,playd,nav" -> CV_PF_SC_* bits */
void cv_prof_scenario(const char* list);    /* OR those bits into the scenario */
void cv_prof_set_frames(int n);             /* stop after n profiled frames (--prof-frames) */
int  cv_prof_scenario_mask(void);
int  cv_prof_frame_limit(void);

void cv_prof_start(void);                   /* the model is loaded and the scenario set up */
void cv_prof_skip(void);                    /* a frame was not drawn (idle skip): forgotten */
bool cv_prof_frame(double step_t, int step, double pos);   /* print one drawn frame; true: frame limit reached */

#endif
