#include "headers.h"

int shell_interactive = 0;
pid_t shell_pgid = 0;
volatile sig_atomic_t fg_pgid = 0;

static struct termios shell_tmodes;

/*
 * In interactive mode the foreground job owns the terminal (tcsetpgrp), so the
 * kernel delivers Ctrl-C / Ctrl-Z straight to the job and these handlers only
 * run while the shell itself is at the prompt.  When stdin is not a terminal
 * (e.g. input piped in) there is no terminal to hand over, so the handlers
 * forward the signal to the foreground job instead.
 */
static void handle_sigint(int sig)
{
    (void)sig;
    if (fg_pgid > 0)
        kill(-fg_pgid, SIGINT);
    else
        write(STDOUT_FILENO, "\n", 1);
}

static void handle_sigtstp(int sig)
{
    (void)sig;
    if (fg_pgid > 0)
        kill(-fg_pgid, SIGTSTP);
    else
        write(STDOUT_FILENO, "\n", 1);
}

void init_shell_signals(void)
{
    shell_interactive = isatty(STDIN_FILENO);

    if (shell_interactive)
    {
        /* If we were started in the background, wait until we are in the foreground. */
        while (tcgetpgrp(STDIN_FILENO) != (shell_pgid = getpgrp()))
            kill(-shell_pgid, SIGTTIN);

        /* The shell must not be stopped when it writes to / takes back the terminal. */
        signal(SIGTTOU, SIG_IGN);
        signal(SIGTTIN, SIG_IGN);

        /* Put the shell in its own process group (fails harmlessly if it is a session leader). */
        setpgid(0, 0);
        shell_pgid = getpgrp();
        tcsetpgrp(STDIN_FILENO, shell_pgid);
        tcgetattr(STDIN_FILENO, &shell_tmodes);
    }
    else
    {
        shell_pgid = getpgrp();
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    /* No SA_RESTART: a Ctrl-C at the prompt interrupts fgets so a fresh prompt is printed. */
    sa.sa_flags = 0;

    sa.sa_handler = handle_sigint;
    sigaction(SIGINT, &sa, NULL);

    sa.sa_handler = handle_sigtstp;
    sigaction(SIGTSTP, &sa, NULL);

    signal(SIGQUIT, SIG_IGN);
}

void reset_child_signals(void)
{
    signal(SIGINT, SIG_DFL);
    signal(SIGTSTP, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    signal(SIGTTOU, SIG_DFL);
    signal(SIGTTIN, SIG_DFL);
    signal(SIGCHLD, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);
}

void reclaim_terminal(void)
{
    if (!shell_interactive)
        return;
    tcsetpgrp(STDIN_FILENO, shell_pgid);
    tcsetattr(STDIN_FILENO, TCSADRAIN, &shell_tmodes);
}
