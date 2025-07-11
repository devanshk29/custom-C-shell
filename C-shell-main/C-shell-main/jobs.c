#include "headers.h"

static job_t *job_list = NULL;
static int next_job_id = 1;

static char *trim_copy(const char *s)
{
    while (*s && isspace((unsigned char)*s))
        s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        len--;
    char *out = malloc(len + 1);
    memcpy(out, s, len);
    out[len] = '\0';
    return out;
}

job_t *job_add(pid_t pgid, const pid_t *pids, int nprocs, const char *cmd)
{
    job_t *j = calloc(1, sizeof(job_t));
    j->id = next_job_id++;
    j->pgid = pgid;
    j->nprocs = nprocs;
    j->pids = malloc(sizeof(pid_t) * nprocs);
    memcpy(j->pids, pids, sizeof(pid_t) * nprocs);
    j->pstate = calloc(nprocs, sizeof(int)); /* all PROC_RUNNING */
    j->cmd = trim_copy(cmd);

    /* append so the list stays in launch order */
    if (job_list == NULL)
        job_list = j;
    else
    {
        job_t *t = job_list;
        while (t->next)
            t = t->next;
        t->next = j;
    }
    return j;
}

void job_remove(job_t *j)
{
    job_t **pp = &job_list;
    while (*pp && *pp != j)
        pp = &(*pp)->next;
    if (*pp)
        *pp = j->next;
    free(j->pids);
    free(j->pstate);
    free(j->cmd);
    free(j);
}

int job_state(const job_t *j)
{
    int any_running = 0, any_stopped = 0;
    for (int i = 0; i < j->nprocs; i++)
    {
        if (j->pstate[i] == PROC_RUNNING)
            any_running = 1;
        else if (j->pstate[i] == PROC_STOPPED)
            any_stopped = 1;
    }
    if (any_stopped)
        return JOB_STOPPED;
    if (any_running)
        return JOB_RUNNING;
    return JOB_DONE;
}

/* Record what waitpid() told us about one process. */
static void job_update(pid_t pid, int status)
{
    for (job_t *j = job_list; j; j = j->next)
    {
        for (int i = 0; i < j->nprocs; i++)
        {
            if (j->pids[i] != pid)
                continue;
            if (WIFSTOPPED(status))
                j->pstate[i] = PROC_STOPPED;
            else if (WIFCONTINUED(status))
                j->pstate[i] = PROC_RUNNING;
            else if (WIFEXITED(status) || WIFSIGNALED(status))
            {
                j->pstate[i] = PROC_DONE;
                if (i == j->nprocs - 1)
                    j->last_status = status;
            }
            return;
        }
    }
}

/* Update every job's state without blocking. */
static void jobs_poll(void)
{
    int status;
    pid_t r;
    while ((r = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED)) > 0)
        job_update(r, status);
}

int wait_foreground(job_t *j, int cont)
{
    fg_pgid = j->pgid;
    if (shell_interactive)
        tcsetpgrp(STDIN_FILENO, j->pgid);
    if (cont)
        kill(-j->pgid, SIGCONT);

    int stopped = 0;
    while (1)
    {
        int st = job_state(j);
        if (st == JOB_DONE)
            break;
        if (st == JOB_STOPPED)
        {
            stopped = 1;
            break;
        }
        int status;
        pid_t r = waitpid(-j->pgid, &status, WUNTRACED);
        if (r < 0)
        {
            if (errno == EINTR)
                continue;
            /* ECHILD: nothing left to wait for */
            for (int i = 0; i < j->nprocs; i++)
                j->pstate[i] = PROC_DONE;
            break;
        }
        job_update(r, status);
    }

    reclaim_terminal();
    fg_pgid = 0;

    /* the terminal echoed ^C on the job's line; move the next prompt to a fresh line */
    if (!stopped && WIFSIGNALED(j->last_status) && WTERMSIG(j->last_status) == SIGINT)
    {
        printf("\n");
        fflush(stdout);
    }
    return stopped;
}

void jobs_reap(void)
{
    jobs_poll();
    job_t *j = job_list;
    while (j)
    {
        job_t *next = j->next;
        int st = job_state(j);
        if (st == JOB_DONE)
        {
            int s = j->last_status;
            if (WIFEXITED(s) && WEXITSTATUS(s) == 0)
                printf("%s with pid %d exited normally\n", j->cmd, j->pgid);
            else if (WIFSIGNALED(s))
                printf("%s with pid %d was terminated by signal %d (%s)\n",
                       j->cmd, j->pgid, WTERMSIG(s), strsignal(WTERMSIG(s)));
            else
                printf("%s with pid %d exited abnormally (exit code %d)\n",
                       j->cmd, j->pgid, WEXITSTATUS(s));
            job_remove(j);
        }
        else if (st == JOB_STOPPED && !j->notified_stop)
        {
            printf("[%d] Stopped %s\n", j->pgid, j->cmd);
            j->notified_stop = 1;
        }
        else if (st == JOB_RUNNING)
        {
            j->notified_stop = 0;
        }
        j = next;
    }
    fflush(stdout);
}

void jobs_kill_all(void)
{
    jobs_poll();
    for (job_t *j = job_list; j; j = j->next)
        if (job_state(j) != JOB_DONE)
            kill(-j->pgid, SIGKILL);
}

static int cmp_jobs_by_cmd(const void *a, const void *b)
{
    const job_t *ja = *(const job_t *const *)a;
    const job_t *jb = *(const job_t *const *)b;
    return strcmp(ja->cmd, jb->cmd);
}

void print_activities(void)
{
    jobs_poll();
    int n = 0;
    for (job_t *j = job_list; j; j = j->next)
        if (job_state(j) != JOB_DONE)
            n++;
    if (n == 0)
        return;

    job_t **arr = malloc(sizeof(job_t *) * n);
    int k = 0;
    for (job_t *j = job_list; j; j = j->next)
        if (job_state(j) != JOB_DONE)
            arr[k++] = j;
    qsort(arr, n, sizeof(job_t *), cmp_jobs_by_cmd);

    for (int i = 0; i < n; i++)
        printf("%d : %s - %s\n", arr[i]->pgid, arr[i]->cmd,
               job_state(arr[i]) == JOB_STOPPED ? "Stopped" : "Running");
    free(arr);
}

/* NULL -> most recent live job, "%N" -> job number N, otherwise a pid */
static job_t *find_job(const char *arg)
{
    if (arg == NULL)
    {
        job_t *last = NULL;
        for (job_t *j = job_list; j; j = j->next)
            if (job_state(j) != JOB_DONE)
                last = j;
        return last;
    }
    if (arg[0] == '%')
    {
        int id = atoi(arg + 1);
        for (job_t *j = job_list; j; j = j->next)
            if (j->id == id && job_state(j) != JOB_DONE)
                return j;
        return NULL;
    }
    pid_t pid = (pid_t)atoi(arg);
    for (job_t *j = job_list; j; j = j->next)
    {
        if (job_state(j) == JOB_DONE)
            continue;
        if (j->pgid == pid)
            return j;
        for (int i = 0; i < j->nprocs; i++)
            if (j->pids[i] == pid)
                return j;
    }
    return NULL;
}

static int is_number(const char *s)
{
    if (s == NULL || *s == '\0')
        return 0;
    if (*s == '-' || *s == '+')
        s++;
    if (*s == '\0')
        return 0;
    for (; *s; s++)
        if (!isdigit((unsigned char)*s))
            return 0;
    return 1;
}

int is_job_builtin(const char *name)
{
    return strcmp(name, "activities") == 0 || strcmp(name, "fg") == 0 ||
           strcmp(name, "bg") == 0 || strcmp(name, "ping") == 0;
}

int run_job_builtin(const char *line)
{
    char *copy = strdup(line);
    char *argv[8] = {0};
    int argc = 0;
    for (char *t = strtok(copy, " \t\n"); t && argc < 7; t = strtok(NULL, " \t\n"))
        argv[argc++] = t;

    int handled = 1;

    if (argc == 0)
    {
        handled = 0;
    }
    else if (strcmp(argv[0], "activities") == 0)
    {
        print_activities();
    }
    else if (strcmp(argv[0], "ping") == 0)
    {
        /* Only "ping <pid> <signal_number>" is ours; anything else is the real ping. */
        if (argc != 3 || !is_number(argv[1]) || !is_number(argv[2]))
        {
            handled = 0;
        }
        else
        {
            pid_t pid = (pid_t)atoi(argv[1]);
            int sig = atoi(argv[2]) % 32;
            if (sig < 0)
                sig += 32;
            if (pid <= 0 || kill(pid, 0) < 0)
                printf("No such process found\n");
            else if (kill(pid, sig) < 0)
                perror("ping");
            else
                printf("Sent signal %d to process with pid %d\n", sig, pid);
        }
    }
    else if (strcmp(argv[0], "fg") == 0 || strcmp(argv[0], "bg") == 0)
    {
        jobs_poll();
        job_t *j = find_job(argc > 1 ? argv[1] : NULL);
        if (j == NULL)
        {
            printf("No such process found\n");
        }
        else if (strcmp(argv[0], "bg") == 0)
        {
            if (job_state(j) == JOB_RUNNING)
            {
                printf("[%d] %s is already running\n", j->pgid, j->cmd);
            }
            else
            {
                for (int i = 0; i < j->nprocs; i++)
                    if (j->pstate[i] == PROC_STOPPED)
                        j->pstate[i] = PROC_RUNNING;
                j->notified_stop = 0;
                kill(-j->pgid, SIGCONT);
                printf("[%d] %s &\n", j->pgid, j->cmd);
            }
        }
        else /* fg */
        {
            printf("%s\n", j->cmd);
            fflush(stdout);
            for (int i = 0; i < j->nprocs; i++)
                if (j->pstate[i] == PROC_STOPPED)
                    j->pstate[i] = PROC_RUNNING;
            j->notified_stop = 0;
            if (wait_foreground(j, 1))
            {
                printf("\n[%d] Stopped %s\n", j->pgid, j->cmd);
                j->notified_stop = 1;
            }
            else
            {
                job_remove(j);
            }
        }
    }
    else
    {
        handled = 0;
    }

    free(copy);
    return handled;
}
