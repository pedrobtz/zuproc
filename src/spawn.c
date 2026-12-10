/*
 * zuproc: process handles on Linux.
 *
 * Spawning uses glibc clone() with CLONE_VM | CLONE_VFORK | CLONE_PIDFD,
 * the technique posix_spawn uses internally, so a large R heap is never
 * copied and the pidfd is obtained atomically with the child. No SIGCHLD
 * handler is installed: exits are observed by polling the pidfd and reaped
 * with waitid(P_PIDFD), so only our own children are ever reaped.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "zuproc.h"

#ifndef CLONE_PIDFD
#define CLONE_PIDFD 0x00001000
#endif
#ifndef P_PIDFD
#define P_PIDFD 3
#endif
#ifndef SYS_pidfd_open
#define SYS_pidfd_open 434
#endif
#ifndef SYS_pidfd_send_signal
#define SYS_pidfd_send_signal 424
#endif
#ifndef SYS_close_range
#define SYS_close_range 436
#endif

extern char **environ;

int zp_pidfd_open(pid_t pid) {
  return (int) syscall(SYS_pidfd_open, pid, 0);
}

static int zp_pidfd_signal(int pidfd, int sig) {
  return (int) syscall(SYS_pidfd_send_signal, pidfd, sig, NULL, 0);
}

double zp_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/* ---------------------------------------------------------------- handle */

static SEXP zp_tag = NULL;

static void zp_close(int *fd) {
  if (*fd >= 0) { close(*fd); *fd = -1; }
}

static void zp_reap(zp_proc *p, int options);

static void zp_finalize(SEXP x) {
  zp_proc *p = R_ExternalPtrAddr(x);
  if (!p) return;
  if (p->owned && !p->reaped) {
    if (p->cleanup && p->pidfd >= 0) {
      zp_pidfd_signal(p->pidfd, SIGKILL);
      zp_reap(p, 0);
    } else {
      zp_reap(p, WNOHANG);
    }
  }
  zp_close(&p->pidfd);
  for (int i = 0; i < p->nstreams; i++) {
    zp_close(&p->s[i].pfd);
    free(p->s[i].buf.data);
  }
  free(p);
  R_ClearExternalPtr(x);
}

SEXP zp_new_handle(zp_proc *p) {
  if (!zp_tag) zp_tag = Rf_install("zuproc_proc");
  SEXP x = PROTECT(R_MakeExternalPtr(p, zp_tag, R_NilValue));
  R_RegisterCFinalizerEx(x, zp_finalize, TRUE);
  UNPROTECT(1);
  return x;
}

zp_proc *zp_get(SEXP x) {
  if (TYPEOF(x) != EXTPTRSXP || R_ExternalPtrTag(x) != zp_tag)
    Rf_error("not a zuproc process handle");
  zp_proc *p = R_ExternalPtrAddr(x);
  if (!p) Rf_error("process handle is closed");
  return p;
}

zp_proc *zp_alloc(void) {
  zp_proc *p = calloc(1, sizeof(zp_proc));
  if (!p) Rf_error("out of memory");
  p->pidfd = -1;
  p->nstreams = 3;
  for (int i = 0; i < ZP_MAX_STREAMS; i++) {
    p->s[i].pfd = -1;
    p->s[i].target = i;
    p->s[i].dir = i == 0 ? ZP_TO_CHILD : ZP_FROM_CHILD;
  }
  p->exit_code = NA_INTEGER; p->term_signal = NA_INTEGER;
  return p;
}

/* Reap our own child through its pidfd; never touches other children. */
static void zp_reap(zp_proc *p, int options) {
  if (p->reaped || !p->owned || p->pidfd < 0) return;
  siginfo_t info;
  memset(&info, 0, sizeof info);
  int r;
  do {
    r = waitid(P_PIDFD, p->pidfd, &info, WEXITED | options);
  } while (r < 0 && errno == EINTR);
  if (r < 0) {
    /* ECHILD: some other code reaped it (a foreign waitpid(-1)). */
    if (errno == ECHILD) { p->reaped = 1; p->lost_status = 1; }
    return;
  }
  if (info.si_pid == 0) return; /* WNOHANG, still running */
  p->reaped = 1;
  p->end_ms = zp_now_ms();
  if (info.si_code == CLD_EXITED) p->exit_code = info.si_status;
  else p->term_signal = info.si_status;
}

/* Has the process exited? Uses the pidfd's readability. */
int zp_exited(zp_proc *p) {
  if (p->reaped) return 1;
  if (p->pidfd < 0) return 1;
  struct pollfd pf = { p->pidfd, POLLIN, 0 };
  int r = poll(&pf, 1, 0);
  if (r > 0) {
    if (p->owned) zp_reap(p, 0);
    else { p->reaped = 1; p->lost_status = 1; }
    return 1;
  }
  return 0;
}

/* ----------------------------------------------------------------- spawn */

typedef struct {
  const char *path;
  char **argv, **envp;
  const char *wd;
  int n;                       /* descriptors to install in the child */
  int src[ZP_MAX_STREAMS];     /* parent-side fd to install, -1 = leave */
  int dst[ZP_MAX_STREAMS];     /* fd number it must have in the child */
  int maxdst;
  int setpgid, setsid, pdeathsig, cgroup_fd;
  pid_t parent;
  volatile int err, stage;
} zp_child_args;

enum { ST_SIGNALS = 1, ST_SESSION, ST_PDEATH, ST_CGROUP, ST_DUP, ST_CHDIR, ST_EXEC };

static void zp_close_range(unsigned lo, unsigned hi) {
  if (lo > hi) return;
  if (syscall(SYS_close_range, lo, hi, 0) < 0) {
    unsigned top = hi > 65535 ? 65535 : hi;
    for (unsigned fd = lo; fd <= top; fd++) close((int) fd);
  }
}

/* Runs in the child, sharing the parent's memory until exec. Only
   async-signal-safe calls, no allocation, no stdio. Exits through the
   exit_group syscall: _exit() is fine here but R CMD check flags it. */
static int zp_child(void *arg) {
  zp_child_args *a = arg;
  sigset_t all;

  a->stage = ST_SIGNALS;
  for (int s = 1; s < NSIG; s++) {
    if (s == SIGKILL || s == SIGSTOP) continue;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_DFL;
    sigaction(s, &sa, NULL); /* invalid numbers fail harmlessly */
  }

  a->stage = ST_SESSION;
  if (a->setsid) { if (setsid() < 0) goto fail; }
  else if (a->setpgid) { if (setpgid(0, 0) < 0) goto fail; }

  a->stage = ST_PDEATH;
  if (a->pdeathsig) {
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0) goto fail;
    if (getppid() != a->parent) syscall(SYS_exit_group, 127);
  }

  a->stage = ST_CGROUP;
  if (a->cgroup_fd >= 0) {
    if (write(a->cgroup_fd, "0", 1) != 1) goto fail;
  }

  a->stage = ST_DUP;
  /* 1. Lift every source above all targets, so no dup2() below can
        overwrite a source that is still needed. The copies are
        close-on-exec. Copies share the child's private fd table only. */
  int floor = a->maxdst + 1;
  for (int i = 0; i < a->n; i++) {
    if (a->src[i] < 0) continue;
    int nfd = fcntl(a->src[i], F_DUPFD_CLOEXEC, floor);
    if (nfd < 0) goto fail;
    for (int j = i + 1; j < a->n; j++) if (a->src[j] == a->src[i]) a->src[j] = nfd;
    a->src[i] = nfd;
  }
  /* 2. Install each on its number; dup2() clears close-on-exec. */
  for (int i = 0; i < a->n; i++) {
    if (a->src[i] < 0) continue;
    if (dup2(a->src[i], a->dst[i]) < 0) goto fail;
  }
  /* 3. Close everything from 3 up that is not a target. */
  {
    unsigned lo = 3;
    for (int t = 3; t <= a->maxdst; t++) {
      int keep = 0;
      for (int i = 0; i < a->n; i++) if (a->dst[i] == t && a->src[i] >= 0) keep = 1;
      if (keep) { zp_close_range(lo, (unsigned) t - 1); lo = (unsigned) t + 1; }
    }
    zp_close_range(lo, ~0U);
  }

  a->stage = ST_CHDIR;
  if (a->wd && chdir(a->wd) < 0) goto fail;

  sigemptyset(&all);
  sigprocmask(SIG_SETMASK, &all, NULL);

  a->stage = ST_EXEC;
  execve(a->path, a->argv, a->envp);
fail:
  a->err = errno ? errno : EINVAL;
  syscall(SYS_exit_group, 127);
  return 127; /* not reached */
}

static char **zp_strv(SEXP x) {
  R_xlen_t n = XLENGTH(x);
  char **v = (char **) R_alloc(n + 1, sizeof(char *));
  for (R_xlen_t i = 0; i < n; i++) v[i] = (char *) Rf_translateChar(STRING_ELT(x, i));
  v[n] = NULL;
  return v;
}

static const char *zp_stage_name(int st) {
  switch (st) {
  case ST_SIGNALS: return "resetting signals";
  case ST_SESSION: return "creating the process group";
  case ST_PDEATH:  return "setting the parent-death signal";
  case ST_CGROUP:  return "joining the cgroup";
  case ST_DUP:     return "setting up file descriptors";
  case ST_CHDIR:   return "changing directory";
  default:         return "executing";
  }
}

/* Everything the parent opened for one spawn, so a failure part-way can
   close it all before raising. */
typedef struct {
  int child[ZP_MAX_STREAMS];   /* closed in the parent after clone */
  int parent[ZP_MAX_STREAMS];  /* kept by the handle */
  int cgroup_fd;
} zp_opened;

static void zp_opened_close(zp_opened *o, int parent_too) {
  for (int i = 0; i < ZP_MAX_STREAMS; i++) {
    if (o->child[i] >= 0) { close(o->child[i]); o->child[i] = -1; }
    if (parent_too && o->parent[i] >= 0) { close(o->parent[i]); o->parent[i] = -1; }
  }
  if (o->cgroup_fd >= 0) { close(o->cgroup_fd); o->cgroup_fd = -1; }
}

static void zp_fail(zp_opened *o, const char *fmt, const char *arg, int e) {
  zp_opened_close(o, 1);
  if (e) Rf_error(fmt, arg, strerror(e));
  Rf_error("%s", arg);
}

/* A pipe whose parent end is non-blocking. dir is the parent's view. */
static void zp_pipe(zp_opened *o, int i, int dir) {
  int pp[2];
  if (pipe2(pp, O_CLOEXEC) < 0) zp_fail(o, "%s: %s", "pipe2", errno);
  if (dir == ZP_TO_CHILD) { o->child[i] = pp[0]; o->parent[i] = pp[1]; }
  else                    { o->child[i] = pp[1]; o->parent[i] = pp[0]; }
  fcntl(o->parent[i], F_SETFL, fcntl(o->parent[i], F_GETFL) | O_NONBLOCK);
}

/* One standard-stream spec: "pipe", "null", "inherit", "stdout" (stderr
   only, resolved by the caller), a file path, or for stdin a process
   handle whose stdout pipe is taken over. Returns the fd to install, or
   -1 for inherit. */
static int zp_stdio(zp_opened *o, SEXP spec, int i, int append) {
  if (TYPEOF(spec) == EXTPTRSXP) {
    zp_proc *q = zp_get(spec);
    if (i != 0) zp_fail(o, "%s%s", "only stdin can be connected to another process", 0);
    if (q->s[1].pfd < 0) zp_fail(o, "%s%s", "the upstream process has no stdout pipe", 0);
    int fd = q->s[1].pfd;
    q->s[1].pfd = -1;
    q->s[1].eof = 1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    o->child[i] = fd;
    return fd;
  }
  const char *s = CHAR(STRING_ELT(spec, 0));
  if (!strcmp(s, "inherit")) return -1;
  if (!strcmp(s, "pipe")) {
    zp_pipe(o, i, i == 0 ? ZP_TO_CHILD : ZP_FROM_CHILD);
    return o->child[i];
  }
  const char *path = !strcmp(s, "null") ? "/dev/null" : Rf_translateChar(STRING_ELT(spec, 0));
  int flags = i == 0 ? O_RDONLY : (O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC));
  int fd = open(path, flags | O_CLOEXEC, 0666);
  if (fd < 0) zp_fail(o, "cannot open '%s': %s", path, errno);
  o->child[i] = fd;
  return fd;
}

/* extra: integer vector of child fd numbers, with attribute "dir" giving
   ZP_TO_CHILD (child reads) or ZP_FROM_CHILD (child writes) for each. */
SEXP zp_spawn(SEXP path, SEXP argv, SEXP env, SEXP wd, SEXP stdio,
              SEXP opts, SEXP cgroup, SEXP extra, SEXP extra_dir) {
  /* opts: setpgid, setsid, pdeathsig, cleanup, append_out, append_err */
  int *o = INTEGER(opts);
  int nextra = Rf_length(extra);
  if (nextra > ZP_MAX_STREAMS - 3) Rf_error("at most %d extra descriptors", ZP_MAX_STREAMS - 3);

  zp_child_args a;
  memset(&a, 0, sizeof a);
  a.path = Rf_translateChar(STRING_ELT(path, 0));
  a.argv = zp_strv(argv);
  a.envp = Rf_isNull(env) ? environ : zp_strv(env);
  a.wd = Rf_isNull(wd) ? NULL : Rf_translateChar(STRING_ELT(wd, 0));
  a.setpgid = o[0]; a.setsid = o[1]; a.pdeathsig = o[2];
  a.cgroup_fd = -1;
  a.parent = getpid();

  zp_opened op;
  for (int i = 0; i < ZP_MAX_STREAMS; i++) op.child[i] = op.parent[i] = -1;
  op.cgroup_fd = -1;

  /* Standard streams. */
  SEXP err_spec = VECTOR_ELT(stdio, 2);
  int err_to_out = TYPEOF(err_spec) == STRSXP && !strcmp(CHAR(STRING_ELT(err_spec, 0)), "stdout");
  a.n = 3 + nextra;
  for (int i = 0; i < 3; i++) {
    a.dst[i] = i;
    if (i == 2 && err_to_out) {
      a.src[2] = a.src[1] >= 0 ? a.src[1] : 1;  /* inherit stdout: dup fd 1 */
      continue;
    }
    a.src[i] = zp_stdio(&op, VECTOR_ELT(stdio, i), i, i == 1 ? o[4] : (i == 2 ? o[5] : 0));
  }
  a.maxdst = 2;

  /* Extra descriptors: always pipes. */
  int *dirs = INTEGER(extra_dir);
  for (int k = 0; k < nextra; k++) {
    int i = 3 + k;
    int t = INTEGER(extra)[k];
    if (t < 3) { zp_opened_close(&op, 1); Rf_error("extra descriptors must be 3 or above"); }
    zp_pipe(&op, i, dirs[k]);
    a.src[i] = op.child[i];
    a.dst[i] = t;
    if (t > a.maxdst) a.maxdst = t;
  }

  if (!Rf_isNull(cgroup)) {
    const char *cg = Rf_translateChar(STRING_ELT(cgroup, 0));
    op.cgroup_fd = open(cg, O_WRONLY | O_CLOEXEC);
    if (op.cgroup_fd < 0) zp_fail(&op, "cannot open '%s': %s", cg, errno);
    a.cgroup_fd = op.cgroup_fd;
  }

  size_t stack_size = 256 * 1024;
  char *stack = malloc(stack_size);
  if (!stack) { zp_opened_close(&op, 1); Rf_error("out of memory"); }

  sigset_t all, old;
  sigfillset(&all);
  pthread_sigmask(SIG_BLOCK, &all, &old);
  int pidfd = -1;
  double t0 = zp_now_ms();
  pid_t pid = clone(zp_child, stack + stack_size,
                    CLONE_VM | CLONE_VFORK | CLONE_PIDFD | SIGCHLD,
                    &a, &pidfd);
  int clone_errno = errno;
  pthread_sigmask(SIG_SETMASK, &old, NULL);
  free(stack);

  zp_opened_close(&op, 0);   /* child ends and the cgroup fd */

  if (pid < 0) zp_fail(&op, "%s: %s", "clone", clone_errno);

  zp_proc *p = zp_alloc();
  p->pid = pid; p->pidfd = pidfd; p->owned = 1; p->cleanup = o[3];
  p->pgid = (a.setpgid || a.setsid) ? pid : 0;
  p->start_ms = t0;
  p->nstreams = 3 + nextra;
  for (int i = 0; i < p->nstreams; i++) {
    p->s[i].pfd = op.parent[i];
    if (i >= 3) { p->s[i].target = a.dst[i]; p->s[i].dir = dirs[i - 3]; }
  }
  fcntl(pidfd, F_SETFD, FD_CLOEXEC);

  if (a.err) {
    int e = a.err, st = a.stage;
    zp_reap(p, 0);
    zp_close(&p->pidfd);
    for (int i = 0; i < p->nstreams; i++) zp_close(&p->s[i].pfd);
    free(p);
    Rf_error("failed to start '%s' while %s: %s", a.path, zp_stage_name(st), strerror(e));
  }
  p->start_ticks = zp_stat_starttime(pid);
  return zp_new_handle(p);
}

/* Attach to an existing process. Identity is (pid, start time): read the
   start time, open the pidfd, read it again. If both reads agree the pidfd
   refers to the process the caller meant, whatever happened to the pid. */
SEXP zp_attach(SEXP pid_, SEXP expect_) {
  pid_t pid = Rf_asInteger(pid_);
  double expect = Rf_asReal(expect_);
  double st1 = zp_stat_starttime(pid);
  if (ISNA(st1)) Rf_error("no process with pid %d", (int) pid);
  if (!ISNA(expect) && st1 != expect) Rf_error("pid %d has been reused", (int) pid);
  int fd = zp_pidfd_open(pid);
  if (fd < 0) Rf_error("pidfd_open(%d): %s", (int) pid, strerror(errno));
  double st2 = zp_stat_starttime(pid);
  if (st2 != st1) { close(fd); Rf_error("pid %d exited while attaching", (int) pid); }
  zp_proc *p = zp_alloc();
  p->pid = pid; p->pidfd = fd; p->owned = 0; p->start_ticks = st1;
  fcntl(fd, F_SETFD, FD_CLOEXEC);
  return zp_new_handle(p);
}

/* ------------------------------------------------------------ operations */

SEXP zp_pid(SEXP h) { return Rf_ScalarInteger(zp_get(h)->pid); }

SEXP zp_meta(SEXP h) {
  zp_proc *p = zp_get(h);
  SEXP out = PROTECT(Rf_allocVector(REALSXP, 4));
  REAL(out)[0] = p->pid;
  REAL(out)[1] = p->start_ticks;
  REAL(out)[2] = p->owned;
  REAL(out)[3] = p->pgid;
  UNPROTECT(1);
  return out;
}

/* The handle's streams: child fd number and direction (0 = to child). */
SEXP zp_streams(SEXP h) {
  zp_proc *p = zp_get(h);
  SEXP out = PROTECT(Rf_allocMatrix(INTSXP, p->nstreams, 2));
  for (int i = 0; i < p->nstreams; i++) {
    INTEGER(out)[i] = p->s[i].target;
    INTEGER(out)[i + p->nstreams] = p->s[i].dir;
  }
  UNPROTECT(1);
  return out;
}

SEXP zp_status(SEXP h) {
  zp_proc *p = zp_get(h);
  int done = zp_exited(p);
  const char *nm[] = {"running", "exit_code", "signal", "lost", "elapsed", ""};
  SEXP out = PROTECT(Rf_mkNamed(VECSXP, nm));
  SET_VECTOR_ELT(out, 0, Rf_ScalarLogical(!done));
  SET_VECTOR_ELT(out, 1, Rf_ScalarInteger(p->exit_code));
  SET_VECTOR_ELT(out, 2, Rf_ScalarInteger(p->term_signal));
  SET_VECTOR_ELT(out, 3, Rf_ScalarLogical(p->lost_status));
  double el = p->owned ? ((done ? p->end_ms : zp_now_ms()) - p->start_ms) / 1e3 : NA_REAL;
  SET_VECTOR_ELT(out, 4, Rf_ScalarReal(el));
  UNPROTECT(1);
  return out;
}

/* Wait for exit in slices so the user can interrupt; returns TRUE if
   the process has exited, FALSE on timeout. timeout < 0 = forever. */
SEXP zp_wait(SEXP h, SEXP timeout_) {
  zp_proc *p = zp_get(h);
  double timeout = Rf_asReal(timeout_);
  double deadline = timeout < 0 ? -1 : zp_now_ms() + timeout;
  while (!zp_exited(p)) {
    double left = deadline < 0 ? 200 : deadline - zp_now_ms();
    if (left <= 0) return Rf_ScalarLogical(0);
    struct pollfd pf = { p->pidfd, POLLIN, 0 };
    poll(&pf, 1, left > 200 ? 200 : (int) left + 1);
    R_CheckUserInterrupt();
  }
  return Rf_ScalarLogical(1);
}

SEXP zp_signal(SEXP h, SEXP sig_) {
  zp_proc *p = zp_get(h);
  if (zp_exited(p)) return Rf_ScalarLogical(0);
  if (zp_pidfd_signal(p->pidfd, Rf_asInteger(sig_)) < 0) {
    if (errno == ESRCH) return Rf_ScalarLogical(0);
    Rf_error("pidfd_send_signal: %s", strerror(errno));
  }
  return Rf_ScalarLogical(1);
}

SEXP zp_killpg(SEXP pgid_, SEXP sig_) {
  pid_t pg = Rf_asInteger(pgid_);
  if (pg <= 1) return Rf_ScalarLogical(0);
  return Rf_ScalarLogical(killpg(pg, Rf_asInteger(sig_)) == 0);
}

SEXP zp_close_stream(SEXP h, SEXP idx_) {
  zp_proc *p = zp_get(h);
  int i = Rf_asInteger(idx_);
  if (i < 0 || i >= p->nstreams) Rf_error("no such stream");
  zp_close(&p->s[i].pfd);
  return R_NilValue;
}
