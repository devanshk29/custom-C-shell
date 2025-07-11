#ifndef __JOBS_H
#define __JOBS_H

#include <sys/types.h>

#define PROC_RUNNING 0
#define PROC_STOPPED 1
#define PROC_DONE 2

#define JOB_RUNNING 0
#define JOB_STOPPED 1
#define JOB_DONE 2

/* One job = one command line, possibly a pipeline of several processes
   that all share the same process group. */
typedef struct job
{
    int id;
    pid_t pgid;
    int nprocs;
    pid_t *pids;
    int *pstate;       /* PROC_* for each process in the pipeline */
    int last_status;   /* wait status of the last process in the pipeline */
    char *cmd;
    int notified_stop; /* already told the user this job is stopped */
    struct job *next;
} job_t;

job_t *job_add(pid_t pgid, const pid_t *pids, int nprocs, const char *cmd);
void job_remove(job_t *j);
int job_state(const job_t *j);

/* Wait for a job that owns the terminal. Returns 1 if it was stopped (Ctrl-Z),
   0 if it finished. If cont is 1, the job is sent SIGCONT first (used by fg). */
int wait_foreground(job_t *j, int cont);

/* Non-blocking: collect finished/stopped background jobs and print a message for each. */
void jobs_reap(void);

/* Kill every remaining job (used on exit / Ctrl-D). */
void jobs_kill_all(void);

/* activities, fg, bg, ping */
int is_job_builtin(const char *name);
/* Returns 1 if the line was handled, 0 if it should be run as a normal command
   (e.g. "ping google.com" falls through to the system ping). */
int run_job_builtin(const char *line);
void print_activities(void);

#endif
