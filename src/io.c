/* Pipe I/O over a handle's streams: communicate (run's engine),
   incremental read and write, and one poll(2) over many handles. Stream 0
   is stdin, 1 stdout, 2 stderr; 3 and up are extra descriptors. */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "zuproc.h"

static void zp_buf_reserve(zp_buf *b, size_t extra) {
  if (b->len + extra <= b->cap) return;
  size_t cap = b->cap ? b->cap : 65536;
  while (cap < b->len + extra) cap *= 2;
  unsigned char *d = realloc(b->data, cap);
  if (!d) Rf_error("out of memory");
  b->data = d; b->cap = cap;
}

/* Read what is available from a stream into its buffer, at most `limit`
   bytes in total in the buffer (0 = no limit). Sets eof at end. */
static void zp_drain(zp_stream *st, size_t limit) {
  while (st->pfd >= 0 && !st->eof) {
    if (limit && st->buf.len >= limit) return;
    zp_buf_reserve(&st->buf, 65536);
    size_t room = st->buf.cap - st->buf.len;
    if (limit && room > limit - st->buf.len) room = limit - st->buf.len;
    ssize_t n = read(st->pfd, st->buf.data + st->buf.len, room);
    if (n > 0) { st->buf.len += n; continue; }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
    st->eof = 1;               /* EOF, or an error that ends the stream */
    close(st->pfd); st->pfd = -1;
  }
}

/* Take up to n bytes (n < 0: all) from the front of the buffer. */
static SEXP zp_buf_take(zp_buf *b, R_xlen_t n) {
  if (n < 0 || (size_t) n > b->len) n = (R_xlen_t) b->len;
  SEXP r = PROTECT(Rf_allocVector(RAWSXP, n));
  if (n) memcpy(RAW(r), b->data, n);
  memmove(b->data, b->data + n, b->len - n);
  b->len -= n;
  UNPROTECT(1);
  return r;
}

/* write() without SIGPIPE: R installs a handler for it, and a child that
   closed its end must give EPIPE, not a signal. Block it for the call and
   consume any pending instance before unblocking. */
static ssize_t zp_write_nosig(int fd, const void *buf, size_t len) {
  sigset_t pipe_set, old;
  sigemptyset(&pipe_set);
  sigaddset(&pipe_set, SIGPIPE);
  pthread_sigmask(SIG_BLOCK, &pipe_set, &old);
  ssize_t n;
  do n = write(fd, buf, len); while (n < 0 && errno == EINTR);
  int e = errno;
  if (n < 0 && e == EPIPE) {
    struct timespec zero = {0, 0};
    while (sigtimedwait(&pipe_set, NULL, &zero) > 0) {}
  }
  pthread_sigmask(SIG_SETMASK, &old, NULL);
  errno = e;
  return n;
}

static zp_stream *zp_stream_at(zp_proc *p, SEXP idx_) {
  int i = Rf_asInteger(idx_);
  if (i == NA_INTEGER || i < 0 || i >= p->nstreams) Rf_error("no such stream");
  return &p->s[i];
}

static int zp_ms_slice(double deadline) {
  double left = deadline < 0 ? 200 : deadline - zp_now_ms();
  if (left <= 0) return 0;
  return left > 200 ? 200 : (int) left + 1;
}

/* Feed `input` to stdin, collect stdout and stderr, until the process has
   exited and both pipes are at EOF, or the timeout passes. Buffers live in
   the handle, so an interrupt (which longjmps out) leaks nothing.

   A descendant that inherited stdout keeps the pipe open after the process
   itself has exited. `linger` (ms, < 0 = forever) bounds how long to keep
   reading after the exit, as Go's Cmd.WaitDelay does; the result's
   `lingered` is TRUE when that bound cut the reading short. */
SEXP zp_communicate(SEXP h, SEXP input, SEXP timeout_, SEXP linger_) {
  zp_proc *p = zp_get(h);
  double timeout = Rf_asReal(timeout_);
  double linger = Rf_asReal(linger_);
  double exit_seen = -1;
  int lingered = 0;
  double deadline = timeout < 0 ? -1 : zp_now_ms() + timeout;
  const unsigned char *in = Rf_isNull(input) ? NULL : RAW(input);
  size_t in_len = Rf_isNull(input) ? 0 : XLENGTH(input), in_off = 0;
  zp_stream *sin = &p->s[0], *sout = &p->s[1], *serr = &p->s[2];
  if (!in && sin->pfd >= 0) { close(sin->pfd); sin->pfd = -1; }
  int timed_out = 0;

  for (;;) {
    struct pollfd pf[4];
    int map[4], n = 0;
    if (sin->pfd >= 0 && in_off < in_len) { pf[n] = (struct pollfd){sin->pfd, POLLOUT, 0}; map[n++] = 0; }
    if (sout->pfd >= 0) { pf[n] = (struct pollfd){sout->pfd, POLLIN, 0}; map[n++] = 1; }
    if (serr->pfd >= 0) { pf[n] = (struct pollfd){serr->pfd, POLLIN, 0}; map[n++] = 2; }
    int done = zp_exited(p);
    if (!done) { pf[n] = (struct pollfd){p->pidfd, POLLIN, 0}; map[n++] = 3; }
    if (n == 0) break;
    /* Exited and only stdin left to write: nobody will read it. */
    if (done && n == 1 && map[0] == 0) break;

    int slice = zp_ms_slice(deadline);
    if (slice == 0) { timed_out = 1; break; }
    if (done && linger >= 0) {
      if (exit_seen < 0) exit_seen = zp_now_ms();
      double left = exit_seen + linger - zp_now_ms();
      if (left <= 0) { lingered = 1; break; }
      if (left < slice) slice = (int) left + 1;
    }
    int r = poll(pf, n, slice);
    if (r < 0 && errno != EINTR) Rf_error("poll: %s", strerror(errno));
    for (int i = 0; r > 0 && i < n; i++) {
      if (!pf[i].revents) continue;
      if (map[i] == 0) {
        ssize_t w = zp_write_nosig(sin->pfd, in + in_off, in_len - in_off);
        if (w > 0) in_off += w;
        else if (w < 0 && errno != EAGAIN && errno != EINTR) in_off = in_len;
        if (in_off >= in_len) { close(sin->pfd); sin->pfd = -1; }
      } else if (map[i] == 1 || map[i] == 2) {
        zp_drain(&p->s[map[i]], 0);
      }
    }
    R_CheckUserInterrupt();
  }

  const char *nm[] = {"stdout", "stderr", "timed_out", "lingered", ""};
  SEXP out = PROTECT(Rf_mkNamed(VECSXP, nm));
  SET_VECTOR_ELT(out, 0, zp_buf_take(&sout->buf, -1));
  SET_VECTOR_ELT(out, 1, zp_buf_take(&serr->buf, -1));
  SET_VECTOR_ELT(out, 2, Rf_ScalarLogical(timed_out));
  SET_VECTOR_ELT(out, 3, Rf_ScalarLogical(lingered));
  UNPROTECT(1);
  return out;
}

/* Read from a stream the child writes. Waits up to timeout ms for the
   first byte, then returns what is there, at most n bytes (n < 0: all).
   Attribute "eof" is TRUE once the stream has ended and nothing is left. */
SEXP zp_read(SEXP h, SEXP idx_, SEXP timeout_, SEXP n_) {
  zp_proc *p = zp_get(h);
  zp_stream *st = zp_stream_at(p, idx_);
  if (st->dir != ZP_FROM_CHILD) Rf_error("the child does not write to this stream");
  double nn = Rf_asReal(n_);
  R_xlen_t n = nn < 0 ? -1 : (R_xlen_t) nn;
  if (st->pfd < 0 && !st->eof && !st->buf.len) Rf_error("the stream is not a pipe");
  if (!st->buf.len && st->pfd >= 0) {
    double timeout = Rf_asReal(timeout_);
    double deadline = timeout < 0 ? -1 : zp_now_ms() + timeout;
    while (timeout != 0) {
      int slice = zp_ms_slice(deadline);
      if (slice == 0) break;
      struct pollfd pf = { st->pfd, POLLIN, 0 };
      if (poll(&pf, 1, slice) > 0) break;
      R_CheckUserInterrupt();
    }
  }
  zp_drain(st, n > 0 ? (size_t) n : 0);
  SEXP r = PROTECT(zp_buf_take(&st->buf, n));
  Rf_setAttrib(r, Rf_install("eof"), Rf_ScalarLogical(st->eof && !st->buf.len));
  UNPROTECT(1);
  return r;
}

/* Write as much as fits without blocking; returns bytes written. A child
   that has closed its end gives NA rather than an error (EPIPE). */
SEXP zp_write(SEXP h, SEXP idx_, SEXP data) {
  zp_proc *p = zp_get(h);
  zp_stream *st = zp_stream_at(p, idx_);
  if (st->dir != ZP_TO_CHILD) Rf_error("the child does not read from this stream");
  if (st->pfd < 0) Rf_error("the stream is closed");
  ssize_t n;
  n = zp_write_nosig(st->pfd, RAW(data), XLENGTH(data));
  if (n < 0) {
    if (errno == EAGAIN) n = 0;
    else if (errno == EPIPE) return Rf_ScalarReal(NA_REAL);
    else Rf_error("write: %s", strerror(errno));
  }
  return Rf_ScalarReal((double) n);
}

/* Poll handles. `which` lists the child fd numbers of the streams to
   watch (1 = stdout, 2 = stderr, 198 = an extra descriptor).
   Returns an integer matrix: row per handle, one column per watched
   stream position plus a last column for exit; 1 = ready (data or end of
   stream), 0 = not yet, NA = no such stream for that handle. Data is left
   in the stream for zp_read(). */
SEXP zp_poll(SEXP handles, SEXP which, SEXP timeout_) {
  R_xlen_t k = XLENGTH(handles);
  int w = Rf_length(which);
  int *wi = INTEGER(which);
  double timeout = Rf_asReal(timeout_);
  int cap = (w + 1) * k + 1;
  struct pollfd *pf = (struct pollfd *) R_alloc(cap, sizeof(struct pollfd));
  int *row = (int *) R_alloc(cap, sizeof(int));
  int *col = (int *) R_alloc(cap, sizeof(int));
  SEXP out = PROTECT(Rf_allocMatrix(INTSXP, k, w + 1));
  int *o = INTEGER(out);
  double deadline = timeout < 0 ? -1 : zp_now_ms() + timeout;

  for (;;) {
    int n = 0, any = 0;
    for (R_xlen_t i = 0; i < k; i++) {
      zp_proc *p = zp_get(VECTOR_ELT(handles, i));
      for (int c = 0; c < w; c++) {
        int si = -1;
        for (int j = 0; j < p->nstreams; j++) if (p->s[j].target == wi[c]) si = j;
        if (si < 0 || p->s[si].dir != ZP_FROM_CHILD) { o[i + c * k] = NA_INTEGER; continue; }
        zp_stream *st = &p->s[si];
        int ready = st->buf.len > 0 || st->eof;
        if (st->pfd < 0 && !ready) { o[i + c * k] = NA_INTEGER; continue; }
        o[i + c * k] = ready;
        any |= ready;
        if (!ready) { pf[n] = (struct pollfd){st->pfd, POLLIN, 0}; row[n] = i; col[n++] = c; }
      }
      int ex = zp_exited(p);
      o[i + w * k] = ex;
      any |= ex;
      if (!ex) { pf[n] = (struct pollfd){p->pidfd, POLLIN, 0}; row[n] = i; col[n++] = w; }
    }
    int slice = any ? 0 : zp_ms_slice(deadline);
    int r = poll(pf, n, slice);
    for (int j = 0; r > 0 && j < n; j++)
      if (pf[j].revents) { o[row[j] + col[j] * k] = 1; any = 1; }
    /* A pipe can report end of file a moment before the pidfd: give the
       exit a moment to land, then re-check every handle's exit. */
    if (r > 0) {
      struct timespec ts = {0, 2000000};
      nanosleep(&ts, NULL);
      for (R_xlen_t i = 0; i < k; i++)
        o[i + w * k] = zp_exited(zp_get(VECTOR_ELT(handles, i)));
    }
    if (any || slice == 0) break;
    R_CheckUserInterrupt();
  }
  UNPROTECT(1);
  return out;
}
