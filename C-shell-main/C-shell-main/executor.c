#include "headers.h"

extern char my_home_dir[];
extern char current_add_1011[];

/* ---------------------------------------------------------------- tokens */

enum
{
    T_WORD,
    T_PIPE,   /* |  */
    T_IN,     /* <  */
    T_OUT,    /* >  */
    T_APPEND  /* >> */
};

typedef struct
{
    int kind;
    char *text; /* only for T_WORD */
} token_t;

static void free_tokens(token_t *toks, int n)
{
    for (int i = 0; i < n; i++)
        free(toks[i].text);
    free(toks);
}

/* Splits a line into words and operators. Operators do not need spaces around
   them ("ls|wc>out" works). Single and double quotes group words and stop
   |, <, > from being treated as operators. Returns the token count, or -1. */
static int tokenize(const char *line, token_t **out)
{
    int cap = 16, n = 0;
    token_t *toks = malloc(sizeof(token_t) * cap);
    const char *p = line;

    while (*p)
    {
        if (isspace((unsigned char)*p))
        {
            p++;
            continue;
        }
        if (n == cap)
        {
            cap *= 2;
            toks = realloc(toks, sizeof(token_t) * cap);
        }
        if (*p == '|')
        {
            toks[n++] = (token_t){T_PIPE, NULL};
            p++;
            continue;
        }
        if (*p == '<')
        {
            toks[n++] = (token_t){T_IN, NULL};
            p++;
            continue;
        }
        if (*p == '>')
        {
            if (p[1] == '>')
            {
                toks[n++] = (token_t){T_APPEND, NULL};
                p += 2;
            }
            else
            {
                toks[n++] = (token_t){T_OUT, NULL};
                p++;
            }
            continue;
        }

        char *buf = malloc(strlen(p) + 1);
        size_t b = 0;
        char quote = 0;
        while (*p)
        {
            if (quote)
            {
                if (*p == quote)
                    quote = 0;
                else
                    buf[b++] = *p;
                p++;
                continue;
            }
            if (*p == '\'' || *p == '"')
            {
                quote = *p++;
                continue;
            }
            if (isspace((unsigned char)*p) || *p == '|' || *p == '<' || *p == '>')
                break;
            buf[b++] = *p++;
        }
        if (quote)
        {
            fprintf(stderr, "Error: unmatched quote\n");
            free(buf);
            free_tokens(toks, n);
            return -1;
        }
        buf[b] = '\0';
        toks[n++] = (token_t){T_WORD, buf};
    }

    *out = toks;
    return n;
}

int needs_executor(const char *line)
{
    char quote = 0;
    for (const char *p = line; *p; p++)
    {
        if (quote)
        {
            if (*p == quote)
                quote = 0;
        }
        else if (*p == '\'' || *p == '"')
            quote = *p;
        else if (*p == '|' || *p == '<' || *p == '>')
            return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- stages */

typedef struct
{
    char **argv;
    int argc;
    int cap;
    char *infile;
    char *outfile;
    int append;
} stage_t;

static void stage_push(stage_t *s, const char *word)
{
    if (s->argc + 1 >= s->cap)
    {
        s->cap = s->cap ? s->cap * 2 : 8;
        s->argv = realloc(s->argv, sizeof(char *) * s->cap);
    }
    s->argv[s->argc++] = strdup(word);
    s->argv[s->argc] = NULL;
}

static void free_stages(stage_t *st, int n)
{
    for (int i = 0; i < n; i++)
    {
        for (int k = 0; k < st[i].argc; k++)
            free(st[i].argv[k]);
        free(st[i].argv);
        free(st[i].infile);
        free(st[i].outfile);
    }
    free(st);
}

/* "~/x" -> "<shell home>/x", same meaning of ~ as warp and the prompt */
static char *expand_tilde(const char *s)
{
    if (s[0] == '~' && (s[1] == '\0' || s[1] == '/'))
    {
        char *r = malloc(strlen(my_home_dir) + strlen(s) + 1);
        sprintf(r, "%s%s", my_home_dir, s + 1);
        return r;
    }
    return strdup(s);
}

static const char *op_name(int kind)
{
    switch (kind)
    {
    case T_PIPE:
        return "|";
    case T_IN:
        return "<";
    case T_OUT:
        return ">";
    case T_APPEND:
        return ">>";
    }
    return "?";
}

/* Groups tokens into pipeline stages. Returns stage count, or -1 on a syntax error. */
static int build_stages(token_t *toks, int n, stage_t **out)
{
    int cap = 4, ns = 1;
    stage_t *st = calloc(cap, sizeof(stage_t));

    for (int i = 0; i < n; i++)
    {
        stage_t *cur = &st[ns - 1];
        switch (toks[i].kind)
        {
        case T_WORD:
            stage_push(cur, toks[i].text);
            break;

        case T_PIPE:
            if (cur->argc == 0)
            {
                fprintf(stderr, "Invalid use of pipe\n");
                free_stages(st, ns);
                return -1;
            }
            if (ns == cap)
            {
                cap *= 2;
                st = realloc(st, sizeof(stage_t) * cap);
            }
            memset(&st[ns], 0, sizeof(stage_t));
            ns++;
            break;

        case T_IN:
        case T_OUT:
        case T_APPEND:
            if (i + 1 >= n || toks[i + 1].kind != T_WORD)
            {
                fprintf(stderr, "Syntax error: expected a file name after '%s'\n", op_name(toks[i].kind));
                free_stages(st, ns);
                return -1;
            }
            i++;
            if (toks[i - 1].kind == T_IN)
            {
                free(cur->infile);
                cur->infile = expand_tilde(toks[i].text);
            }
            else
            {
                free(cur->outfile);
                cur->outfile = expand_tilde(toks[i].text);
                cur->append = (toks[i - 1].kind == T_APPEND);
            }
            break;
        }
    }

    if (st[ns - 1].argc == 0)
    {
        fprintf(stderr, ns > 1 ? "Invalid use of pipe\n" : "Invalid command\n");
        free_stages(st, ns);
        return -1;
    }

    *out = st;
    return ns;
}

/* ------------------------------------------------- child-side helpers */

/* Runs in the child, after the pipe ends have been wired to 0/1.
   Redirections are applied last so they win over the pipe, as in bash. */
static void apply_redirections(const stage_t *s)
{
    if (s->infile)
    {
        int fd = open(s->infile, O_RDONLY);
        if (fd < 0)
        {
            fprintf(stderr, "No such input file found: %s\n", s->infile);
            _exit(1);
        }
        dup2(fd, STDIN_FILENO);
        close(fd);
    }
    if (s->outfile)
    {
        int flags = O_WRONLY | O_CREAT | (s->append ? O_APPEND : O_TRUNC);
        int fd = open(s->outfile, flags, 0644);
        if (fd < 0)
        {
            fprintf(stderr, "Unable to open output file %s: %s\n", s->outfile, strerror(errno));
            _exit(1);
        }
        dup2(fd, STDOUT_FILENO);
        close(fd);
    }
}

static int is_shell_builtin(const char *name)
{
    return strcmp(name, "warp") == 0 || strcmp(name, "peek") == 0 ||
           strcmp(name, "seek") == 0 || strcmp(name, "proclore") == 0 ||
           strcmp(name, "pastevents") == 0 || strcmp(name, "activities") == 0;
}

/* Built-ins used inside a pipeline or with redirection run in a child process,
   just like bash. Their output goes wherever stdout now points. */
static int run_builtin_in_child(int argc, char **argv)
{
    const char *name = argv[0];

    if (strcmp(name, "peek") == 0)
    {
        int l = 0, a = 0, i = 1;
        for (; i < argc && argv[i][0] == '-' && argv[i][1] != '\0'; i++)
        {
            for (int k = 1; argv[i][k]; k++)
            {
                if (argv[i][k] == 'l')
                    l = 1;
                else if (argv[i][k] == 'a')
                    a = 1;
                else
                {
                    printf("Error: Invalid Flag\n");
                    return 1;
                }
            }
        }
        peek(i < argc ? argv[i] : "", l, a);
        return 0;
    }

    if (strcmp(name, "seek") == 0)
    {
        int e = 0, f = 0, d = 0, i = 1;
        getcwd(current_add_1011, 4097);
        for (; i < argc; i++)
        {
            if (strcmp(argv[i], "-e") == 0)
                e = 1;
            else if (strcmp(argv[i], "-f") == 0)
                f = 1;
            else if (strcmp(argv[i], "-d") == 0)
                d = 1;
            else
                break;
        }
        if (i >= argc)
        {
            printf("Error: Invalid Command as no target specified for seek\n");
            return 1;
        }
        if (f && d)
        {
            printf("Invalid Flags\n");
            return 1;
        }
        char *target = argv[i++];
        if (i < argc)
            warp(argv[i], 0);
        char base[4097];
        getcwd(base, sizeof(base));
        int matches = seek_to_count(target, strlen(base), e, f, d);
        if (matches == 0)
            printf("No matches found !\n");
        int occured = 0;
        seek(target, strlen(base), 0, f, d, &occured);
        chdir(base);
        if (matches == 1 && e)
            seek(target, strlen(base), 1, f, d, &occured);
        return 0;
    }

    if (strcmp(name, "proclore") == 0)
    {
        /* with no pid, report on the shell itself (our parent), not this child */
        proclore(argc > 1 ? atoi(argv[1]) : (int)getppid());
        return 0;
    }

    if (strcmp(name, "pastevents") == 0)
    {
        events_past e;
        e.instruction_executed = NULL;
        if (argc == 1)
            pastevents(1, 1, &e);
        else if (strcmp(argv[1], "purge") == 0)
            pastevents(2, 0, &e);
        else
        {
            printf("pastevents %s cannot be used with pipes or redirection\n", argv[1]);
            return 1;
        }
        return 0;
    }

    if (strcmp(name, "activities") == 0)
    {
        print_activities();
        return 0;
    }

    if (strcmp(name, "warp") == 0)
    {
        /* like `cd` in a bash pipeline: prints, but cannot change the shell's directory */
        if (argc == 1)
            warp(my_home_dir, 1);
        for (int i = 1; i < argc; i++)
            warp(argv[i], 1);
        return 0;
    }

    return 1;
}

/* -------------------------------------------------------------- launch */

int execute_line(const char *line, int background)
{
    token_t *toks;
    int nt = tokenize(line, &toks);
    if (nt <= 0)
    {
        if (nt == 0)
            free(toks);
        return 0;
    }

    stage_t *st;
    int ns = build_stages(toks, nt, &st);
    free_tokens(toks, nt);
    if (ns < 0)
        return 0;

    pid_t *pids = calloc(ns, sizeof(pid_t));
    pid_t pgid = 0;
    int launched = 0;
    int prev_read = -1;

    struct timeval start, end;
    gettimeofday(&start, NULL);

    /* otherwise anything still buffered (e.g. the prompt) gets printed again by each child */
    fflush(stdout);
    fflush(stderr);

    for (int i = 0; i < ns; i++)
    {
        int pfd[2] = {-1, -1};
        if (i < ns - 1 && pipe(pfd) < 0)
        {
            perror("pipe");
            break;
        }

        pid_t pid = fork();
        if (pid < 0)
        {
            perror("fork");
            if (pfd[0] != -1)
            {
                close(pfd[0]);
                close(pfd[1]);
            }
            break;
        }

        if (pid == 0)
        {
            /* every process of the pipeline joins one process group */
            setpgid(0, pgid);
            if (!background && shell_interactive)
                tcsetpgrp(STDIN_FILENO, pgid ? pgid : getpid());
            reset_child_signals();

            if (prev_read != -1)
            {
                dup2(prev_read, STDIN_FILENO);
                close(prev_read);
            }
            if (pfd[1] != -1)
            {
                dup2(pfd[1], STDOUT_FILENO);
                close(pfd[1]);
                close(pfd[0]);
            }
            apply_redirections(&st[i]);

            if (is_shell_builtin(st[i].argv[0]))
            {
                int rc = run_builtin_in_child(st[i].argc, st[i].argv);
                fflush(stdout);
                _exit(rc);
            }

            execvp(st[i].argv[0], st[i].argv);
            fprintf(stderr, "Invalid command: %s\n", st[i].argv[0]);
            _exit(127);
        }

        /* parent: also set the group here to avoid a race with the child */
        if (pgid == 0)
            pgid = pid;
        setpgid(pid, pgid);
        pids[launched++] = pid;

        if (prev_read != -1)
            close(prev_read);
        if (pfd[1] != -1)
            close(pfd[1]);
        prev_read = pfd[0];
    }
    if (prev_read != -1)
        close(prev_read);

    free_stages(st, ns);

    if (launched == 0)
    {
        free(pids);
        return 0;
    }

    job_t *j = job_add(pgid, pids, launched, line);
    free(pids);

    if (background)
    {
        printf("%d\n", pgid);
        return 0;
    }

    int stopped = wait_foreground(j, 0);
    gettimeofday(&end, NULL);

    if (stopped)
    {
        printf("\n[%d] Stopped %s\n", j->pgid, j->cmd);
        j->notified_stop = 1;
        return 0;
    }
    job_remove(j);

    double secs = (end.tv_sec - start.tv_sec) + (end.tv_usec - start.tv_usec) / 1e6;
    return (int)secs;
}
