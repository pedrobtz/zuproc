#ifndef ZUPROC_H
#define ZUPROC_H

#define R_NO_REMAP
#include <R.h>
#include <Rinternals.h>
#include <sys/types.h>

typedef struct {
  unsigned char *data;
  size_t len, cap;
} zp_buf;

typedef struct {
  pid_t pid;
  pid_t pgid;          /* own process group, or 0 */
  int pidfd;
  int fd[3];           /* parent ends: stdin (write), stdout, stderr (read) */
  int eof[3];
  int owned;           /* our child: we may reap it */
  int cleanup;         /* kill when the handle is garbage collected */
  int reaped, lost_status;
  int exit_code, term_signal;
  double start_ticks;  /* /proc/<pid>/stat field 22: identity with pid */
  double start_ms, end_ms;
  zp_buf buf[2];       /* collected stdout and stderr for communicate() */
} zp_proc;

zp_proc *zp_get(SEXP x);
zp_proc *zp_alloc(void);
SEXP zp_new_handle(zp_proc *p);
int zp_exited(zp_proc *p);
int zp_pidfd_open(pid_t pid);
double zp_now_ms(void);
double zp_stat_starttime(pid_t pid);

#endif
