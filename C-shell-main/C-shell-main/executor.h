#ifndef __EXECUTOR_H
#define __EXECUTOR_H

/* 1 if the command contains |, < or > (outside quotes) */
int needs_executor(const char *line);

/* Runs one command (no ; or &) that may contain pipes and I/O redirection.
   External programs are found through PATH (execvp); the built-ins warp, peek,
   seek, proclore, pastevents and activities also work inside pipelines and
   with redirection.
   Returns how many whole seconds a foreground command took (0 for background). */
int execute_line(const char *line, int background);

#endif
