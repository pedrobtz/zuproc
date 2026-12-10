/* Process inspection from /proc: one read of /proc/<pid>/stat answers
   most questions (psutil's oneshot idea), and procs() lists the whole
   table in one C pass. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "zuproc.h"

typedef struct {
  int pid, ppid, pgrp, threads;
  char state;
  char comm[64];
  double utime, stime, starttime, vsize, rss;
  int uid;
} zp_stat;

static ssize_t zp_slurp(const char *path, char *buf, size_t cap) {
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return -1;
  ssize_t n, tot = 0;
  while (tot < (ssize_t) cap - 1 && (n = read(fd, buf + tot, cap - 1 - tot)) > 0) tot += n;
  close(fd);
  buf[tot] = 0;
  return tot;
}

static int zp_read_stat(int pid, zp_stat *s) {
  char path[64], buf[1024];
  snprintf(path, sizeof path, "/proc/%d/stat", pid);
  if (zp_slurp(path, buf, sizeof buf) <= 0) return -1;
  char *open_p = strchr(buf, '('), *close_p = strrchr(buf, ')');
  if (!open_p || !close_p) return -1;
  size_t len = close_p - open_p - 1;
  if (len >= sizeof s->comm) len = sizeof s->comm - 1;
  memcpy(s->comm, open_p + 1, len); s->comm[len] = 0;
  s->pid = pid;
  /* fields from 3 on, after the comm */
  char *f = close_p + 2;
  double v[50];
  int k = 3;
  s->state = *f;
  f += 2;
  for (k = 4; k <= 24 && *f; k++) {
    char *end;
    v[k] = strtod(f, &end);
    f = end;
    while (*f == ' ') f++;
  }
  if (k <= 24) return -1;
  s->ppid = (int) v[4]; s->pgrp = (int) v[5];
  s->utime = v[14]; s->stime = v[15];
  s->threads = (int) v[20]; s->starttime = v[22];
  s->vsize = v[23]; s->rss = v[24];
  struct stat st;
  snprintf(path, sizeof path, "/proc/%d", pid);
  s->uid = stat(path, &st) == 0 ? (int) st.st_uid : NA_INTEGER;
  return 0;
}

double zp_stat_starttime(pid_t pid) {
  zp_stat s;
  return zp_read_stat(pid, &s) == 0 ? s.starttime : NA_REAL;
}

static double zp_btime(void) {
  static double bt = -1;
  if (bt >= 0) return bt;
  char buf[8192];
  if (zp_slurp("/proc/stat", buf, sizeof buf) > 0) {
    char *p = strstr(buf, "\nbtime ");
    if (p) bt = strtod(p + 7, NULL);
  }
  return bt;
}

static SEXP zp_cmdline1(int pid) {
  char path[64];
  snprintf(path, sizeof path, "/proc/%d/cmdline", pid);
  size_t cap = 65536;
  char *buf = R_alloc(cap, 1);
  ssize_t n = zp_slurp(path, buf, cap);
  if (n < 0) return Rf_ScalarString(NA_STRING);
  int k = 0;
  for (ssize_t i = 0; i < n; i++) if (buf[i] == 0) k++;
  if (n > 0 && buf[n - 1] != 0) k++;
  SEXP out = PROTECT(Rf_allocVector(STRSXP, k));
  char *s = buf;
  for (int i = 0; i < k; i++) {
    SET_STRING_ELT(out, i, Rf_mkCharCE(s, CE_NATIVE));
    s += strlen(s) + 1;
  }
  UNPROTECT(1);
  return out;
}

SEXP zp_cmdline(SEXP pid) { return zp_cmdline1(Rf_asInteger(pid)); }

static SEXP zp_readlink(int pid, const char *what) {
  char path[64], buf[PATH_MAX];
  snprintf(path, sizeof path, "/proc/%d/%s", pid, what);
  ssize_t n = readlink(path, buf, sizeof buf - 1);
  if (n < 0) return Rf_ScalarString(NA_STRING);
  buf[n] = 0;
  return Rf_mkString(buf);
}

SEXP zp_exe(SEXP pid) { return zp_readlink(Rf_asInteger(pid), "exe"); }
SEXP zp_cwd(SEXP pid) { return zp_readlink(Rf_asInteger(pid), "cwd"); }

static int zp_cmp_int(const void *a, const void *b) {
  int x = *(const int *) a, y = *(const int *) b;
  return (x > y) - (x < y);
}

/* The process table as a list of columns. pids = NULL lists all. */
SEXP zp_ps(SEXP pids_) {
  int n = 0, cap = 1024;
  int *pids;
  if (Rf_isNull(pids_)) {
    pids = (int *) R_alloc(cap, sizeof(int));
    DIR *d = opendir("/proc");
    if (!d) Rf_error("cannot open /proc: %s", strerror(errno));
    struct dirent *e;
    while ((e = readdir(d))) {
      char *end;
      long v = strtol(e->d_name, &end, 10);
      if (*end || v <= 0) continue;
      if (n == cap) {
        int *np = (int *) R_alloc(cap * 2, sizeof(int));
        memcpy(np, pids, cap * sizeof(int));
        pids = np; cap *= 2;
      }
      pids[n++] = (int) v;
    }
    closedir(d);
    qsort(pids, n, sizeof(int), zp_cmp_int);
  } else {
    n = LENGTH(pids_);
    pids = INTEGER(pids_);
  }

  double ticks = sysconf(_SC_CLK_TCK), page = sysconf(_SC_PAGESIZE), bt = zp_btime();
  const char *nm[] = {"pid", "ppid", "pgid", "name", "state", "uid", "threads",
                      "cpu_user", "cpu_system", "rss", "vms", "started",
                      "start_ticks", ""};
  SEXP out = PROTECT(Rf_mkNamed(VECSXP, nm));
  SEXP pid = Rf_allocVector(INTSXP, n);  SET_VECTOR_ELT(out, 0, pid);
  SEXP ppid = Rf_allocVector(INTSXP, n); SET_VECTOR_ELT(out, 1, ppid);
  SEXP pgid = Rf_allocVector(INTSXP, n); SET_VECTOR_ELT(out, 2, pgid);
  SEXP name = Rf_allocVector(STRSXP, n); SET_VECTOR_ELT(out, 3, name);
  SEXP state = Rf_allocVector(STRSXP, n); SET_VECTOR_ELT(out, 4, state);
  SEXP uid = Rf_allocVector(INTSXP, n);  SET_VECTOR_ELT(out, 5, uid);
  SEXP thr = Rf_allocVector(INTSXP, n);  SET_VECTOR_ELT(out, 6, thr);
  SEXP cu = Rf_allocVector(REALSXP, n);  SET_VECTOR_ELT(out, 7, cu);
  SEXP cs = Rf_allocVector(REALSXP, n);  SET_VECTOR_ELT(out, 8, cs);
  SEXP rss = Rf_allocVector(REALSXP, n); SET_VECTOR_ELT(out, 9, rss);
  SEXP vms = Rf_allocVector(REALSXP, n); SET_VECTOR_ELT(out, 10, vms);
  SEXP st = Rf_allocVector(REALSXP, n);  SET_VECTOR_ELT(out, 11, st);
  SEXP tk = Rf_allocVector(REALSXP, n);  SET_VECTOR_ELT(out, 12, tk);

  int m = 0;
  for (int i = 0; i < n; i++) {
    zp_stat s;
    if (zp_read_stat(pids[i], &s) < 0) continue; /* exited meanwhile */
    char stc[2] = { s.state, 0 };
    INTEGER(pid)[m] = s.pid; INTEGER(ppid)[m] = s.ppid; INTEGER(pgid)[m] = s.pgrp;
    SET_STRING_ELT(name, m, Rf_mkChar(s.comm));
    SET_STRING_ELT(state, m, Rf_mkChar(stc));
    INTEGER(uid)[m] = s.uid; INTEGER(thr)[m] = s.threads;
    REAL(cu)[m] = s.utime / ticks; REAL(cs)[m] = s.stime / ticks;
    REAL(rss)[m] = s.rss * page; REAL(vms)[m] = s.vsize;
    REAL(st)[m] = bt >= 0 ? bt + s.starttime / ticks : NA_REAL;
    REAL(tk)[m] = s.starttime;
    m++;
  }
  for (int j = 0; j < 13; j++) SET_VECTOR_ELT(out, j, Rf_xlengthgets(VECTOR_ELT(out, j), m));
  UNPROTECT(1);
  return out;
}

SEXP zp_usernames(SEXP uids) {
  int n = LENGTH(uids);
  SEXP out = PROTECT(Rf_allocVector(STRSXP, n));
  char buf[4096];
  for (int i = 0; i < n; i++) {
    struct passwd pw, *res = NULL;
    int u = INTEGER(uids)[i];
    if (u != NA_INTEGER && getpwuid_r((uid_t) u, &pw, buf, sizeof buf, &res) == 0 && res)
      SET_STRING_ELT(out, i, Rf_mkChar(pw.pw_name));
    else SET_STRING_ELT(out, i, NA_STRING);
  }
  UNPROTECT(1);
  return out;
}

/* Processes whose environment holds the exact entry `marker`
   ("NAME=value"). Used to find descendants that were re-parented to init
   and so are no longer reachable through parent links. Only processes
   whose environ this process may read are seen (same user, or
   CAP_SYS_PTRACE); that is every process a user's own run can start. */
SEXP zp_find_marker(SEXP marker_) {
  const char *marker = CHAR(STRING_ELT(marker_, 0));
  size_t mlen = strlen(marker);
  int n = 0, cap = 64;
  int *found = (int *) R_alloc(cap, sizeof(int));
  pid_t self = getpid();
  DIR *d = opendir("/proc");
  if (!d) Rf_error("cannot open /proc: %s", strerror(errno));
  size_t bcap = 1 << 20;
  char *buf = R_alloc(bcap, 1);
  struct dirent *e;
  while ((e = readdir(d))) {
    char *end;
    long v = strtol(e->d_name, &end, 10);
    if (*end || v <= 0 || v == self) continue;
    char path[64];
    snprintf(path, sizeof path, "/proc/%ld/environ", v);
    ssize_t len = zp_slurp(path, buf, bcap);
    if (len <= 0) continue;
    /* entries are NUL-separated; compare whole entries only */
    for (ssize_t i = 0; i < len; ) {
      size_t el = strnlen(buf + i, len - i);
      if (el == mlen && memcmp(buf + i, marker, mlen) == 0) {
        if (n == cap) {
          int *nf = (int *) R_alloc(cap * 2, sizeof(int));
          memcpy(nf, found, cap * sizeof(int));
          found = nf; cap *= 2;
        }
        found[n++] = (int) v;
        break;
      }
      i += el + 1;
    }
  }
  closedir(d);
  SEXP out = PROTECT(Rf_allocVector(INTSXP, n));
  if (n) memcpy(INTEGER(out), found, n * sizeof(int));
  UNPROTECT(1);
  return out;
}
