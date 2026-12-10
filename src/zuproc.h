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

/* Direction from the parent's point of view. */
enum { ZP_TO_CHILD = 0, ZP_FROM_CHILD = 1 };

/* One pipe between R and the child. Streams 0, 1 and 2 are stdin, stdout
   and stderr; streams 3 and up are extra descriptors (spawn(extra_fds =)),
   each landing on its own fd number in the child. */
typedef struct {
  int target;          /* fd number in the child */
  int pfd;             /* parent end, or -1 */
  int dir;             /* ZP_TO_CHILD or ZP_FROM_CHILD */
  int eof;
  zp_buf buf;          /* bytes read but not yet returned */
} zp_stream;

#define ZP_MAX_STREAMS 16

typedef struct {
  pid_t pid;
  pid_t pgid;          /* own process group, or 0 */
  int pidfd;
  int nstreams;
  zp_stream s[ZP_MAX_STREAMS];
  int owned;           /* our child: we may reap it */
  int cleanup;         /* kill when the handle is garbage collected */
  int reaped, lost_status;
  int exit_code, term_signal;
  double start_ticks;  /* /proc/<pid>/stat field 22: identity with pid */
  double start_ms, end_ms;
} zp_proc;

zp_proc *zp_get(SEXP x);
zp_proc *zp_alloc(void);
SEXP zp_new_handle(zp_proc *p);
int zp_exited(zp_proc *p);
int zp_pidfd_open(pid_t pid);
double zp_now_ms(void);
double zp_stat_starttime(pid_t pid);

#endif
