#ifndef __SIGNALS_H
#define __SIGNALS_H

#include <signal.h>
#include <sys/types.h>

/* 1 when stdin is a terminal and the shell does full job control */
extern int shell_interactive;
/* the shell's own process group */
extern pid_t shell_pgid;
/* process group currently running in the foreground (0 = none) */
extern volatile sig_atomic_t fg_pgid;

/* Call once at startup: puts the shell in its own process group,
   takes the terminal, and installs the Ctrl-C / Ctrl-Z handlers. */
void init_shell_signals(void);

/* Call in a forked child before exec so it gets default signal behaviour. */
void reset_child_signals(void);

/* Hand the terminal back to the shell and restore its terminal settings. */
void reclaim_terminal(void);

#endif
