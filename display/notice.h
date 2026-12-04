#ifndef FPL_DISPLAY_NOTICE_H
#define FPL_DISPLAY_NOTICE_H

/* fp L 3.02, normal task context with the camera's UI already running.
 * A return of 1 means native drawing/submission calls returned, not that
 * physical visibility has been confirmed. No objects are constructed here. */
int fpl_display_notice(const char *text);

#endif
