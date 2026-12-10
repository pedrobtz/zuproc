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
  zp_close(&p->fd[0]); zp_close(&p->fd[1]); zp_close(&p->fd[2]);
  free(p->buf[0].data); free(p->buf[1].data);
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
  p->pidfd = p->fd[0] = p->fd[1] = p->fd[2] = -1;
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
  int src[3];       /* fds for child's 0,1,2 */
  int setpgid, setsid, pdeathsig, cgroup_fd;
  pid_t parent;
  volatile int err, stage;
} zp_child_args;

enum { ST_SIGNALS = 1, ST_SESSION, ST_PDEATH, ST_CGROUP, ST_DUP, ST_CHDIR, ST_EXEC };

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
  /* Move any source that sits on a low fd it does not belong to. */
  for (int i = 0; i < 3; i++) {
    if (a->src[i] >= 0 && a->src[i] < 3 && a->src[i] != i) {
      int nfd = fcntl(a->src[i], F_DUPFD_CLOEXEC, 3);
      if (nfd < 0) goto fail;
      for (int j = i + 1; j < 3; j++) if (a->src[j] == a->src[i]) a->src[j] = nfd;
      a->src[i] = nfd;
    }
  }
  for (int i = 0; i < 3; i++) {
    if (a->src[i] < 0) continue;            /* inherit */
    if (a->src[i] == i) {
      int fl = fcntl(i, F_GETFD);
      if (fl >= 0) fcntl(i, F_SETFD, fl & ~FD_CLOEXEC);
    } else if (dup2(a->src[i], i) < 0) goto fail;
  }
  if (syscall(SYS_close_range, 3, ~0U, 0) < 0) {
    for (int fd = 3; fd < 65536; fd++) close(fd);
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
  case ST_DUP:     return "redirecting standard streams";
  case ST_CHDIR:   return "changing directory";
  default:         return "executing";
  }
}

/* One stdio spec: "pipe", "null", "inherit", "stdout" (stderr only),
   a file path, or a process handle (its stdout pipe is taken). */
static void zp_stdio(SEXP spec, int i, int *child_fd, int *parent_fd,
                     int *close_after, int append) {
  *parent_fd = -1; *close_after = -1; *child_fd = -1;
  if (TYPEOF(spec) == EXTPTRSXP) {
    zp_proc *q = zp_get(spec);
    if (i != 0) Rf_error("only stdin can be connected to another process");
    if (q->fd[1] < 0) Rf_error("the upstream process has no stdout pipe");
    *child_fd = q->fd[1];
    *close_after = q->fd[1];
    q->fd[1] = -1;
    /* the child needs a blocking fd */
    int fl = fcntl(*child_fd, F_GETFL);
    fcntl(*child_fd, F_SETFL, fl & ~O_NONBLOCK);
    return;
  }
  const char *s = CHAR(STRING_ELT(spec, 0));
  if (!strcmp(s, "pipe")) {
    int pp[2];
    if (pipe2(pp, O_CLOEXEC) < 0) Rf_error("pipe2: %s", strerror(errno));
    if (i == 0) { *child_fd = pp[0]; *parent_fd = pp[1]; }
    else        { *child_fd = pp[1]; *parent_fd = pp[0]; }
    *close_after = *child_fd;
    fcntl(*parent_fd, F_SETFL, fcntl(*parent_fd, F_GETFL) | O_NONBLOCK);
  } else if (!strcmp(s, "null")) {
    *child_fd = open("/dev/null", (i == 0 ? O_RDONLY : O_WRONLY) | O_CLOEXEC);
    if (*child_fd < 0) Rf_error("open /dev/null: %s", strerror(errno));
    *close_after = *child_fd;
  } else if (!strcmp(s, "inherit")) {
    *child_fd = i;
  } else {
    const char *path = Rf_translateChar(STRING_ELT(spec, 0));
    int flags = i == 0 ? O_RDONLY
      : (O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC));
    *child_fd = open(path, flags | O_CLOEXEC, 0666);
    if (*child_fd < 0) Rf_error("cannot open '%s': %s", path, strerror(errno));
    *close_after = *child_fd;
  }
}

SEXP zp_spawn(SEXP path, SEXP argv, SEXP env, SEXP wd, SEXP stdio,
              SEXP opts, SEXP cgroup) {
  /* opts: setpgid, setsid, pdeathsig, cleanup, append_out, append_err */
  int *o = INTEGER(opts);
  zp_child_args a;
  memset(&a, 0, sizeof a);
  a.path = Rf_translateChar(STRING_ELT(path, 0));
  a.argv = zp_strv(argv);
  a.envp = Rf_isNull(env) ? environ : zp_strv(env);
  a.wd = Rf_isNull(wd) ? NULL : Rf_translateChar(STRING_ELT(wd, 0));
  a.setpgid = o[0]; a.setsid = o[1]; a.pdeathsig = o[2];
  a.cgroup_fd = -1;
  a.parent = getpid();

  int parent_fd[3] = {-1, -1, -1}, close_after[3] = {-1, -1, -1};
  /* stderr = "stdout" shares the stdout destination */
  int err_to_out = TYPEOF(VECTOR_ELT(stdio, 2)) == STRSXP &&
    !strcmp(CHAR(STRING_ELT(VECTOR_ELT(stdio, 2), 0)), "stdout");
  for (int i = 0; i < 3; i++) {
    if (i == 2 && err_to_out) { a.src[2] = a.src[1]; continue; }
    zp_stdio(VECTOR_ELT(stdio, i), i, &a.src[i], &parent_fd[i], &close_after[i],
             i == 1 ? o[4] : (i == 2 ? o[5] : 0));
  }
  /* "inherit" leaves fd i untouched; mark it so the child skips dup2 */
  for (int i = 0; i < 3; i++) {
    SEXP s = VECTOR_ELT(stdio, i);
    if (TYPEOF(s) == STRSXP && !strcmp(CHAR(STRING_ELT(s, 0)), "inherit"))
      a.src[i] = -1;
  }

  if (!Rf_isNull(cgroup)) {
    const char *cg = Rf_translateChar(STRING_ELT(cgroup, 0));
    a.cgroup_fd = open(cg, O_WRONLY | O_CLOEXEC);
    if (a.cgroup_fd < 0) {
      int e = errno;
      for (int i = 0; i < 3; i++) { if (close_after[i] >= 0) close(close_after[i]); if (parent_fd[i] >= 0) close(parent_fd[i]); }
      Rf_error("cannot open '%s': %s", cg, strerror(e));
    }
  }

  size_t stack_size = 256 * 1024;
  char *stack = malloc(stack_size);
  if (!stack) Rf_error("out of memory");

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

  for (int i = 0; i < 3; i++) if (close_after[i] >= 0) close(close_after[i]);
  if (a.cgroup_fd >= 0) close(a.cgroup_fd);

  if (pid < 0) {
    for (int i = 0; i < 3; i++) if (parent_fd[i] >= 0) close(parent_fd[i]);
    Rf_error("clone: %s", strerror(clone_errno));
  }

  zp_proc *p = zp_alloc();
  p->pid = pid; p->pidfd = pidfd; p->owned = 1; p->cleanup = o[3];
  p->pgid = (a.setpgid || a.setsid) ? pid : 0;
  p->start_ms = t0;
  for (int i = 0; i < 3; i++) p->fd[i] = parent_fd[i];
  fcntl(pidfd, F_SETFD, FD_CLOEXEC);

  if (a.err) {
    int e = a.err, st = a.stage;
    zp_reap(p, 0);
    zp_close(&p->pidfd);
    for (int i = 0; i < 3; i++) zp_close(&p->fd[i]);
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

SEXP zp_close_stdin(SEXP h) {
  zp_close(&zp_get(h)->fd[0]);
  return R_NilValue;
}

SEXP zp_fds(SEXP h) {
  zp_proc *p = zp_get(h);
  SEXP out = PROTECT(Rf_allocVector(INTSXP, 4));
  INTEGER(out)[0] = p->pidfd;
  for (int i = 0; i < 3; i++) INTEGER(out)[i + 1] = p->fd[i];
  UNPROTECT(1);
  return out;
}
