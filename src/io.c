/* Pipe I/O: communicate (run's engine), incremental read/write, and a
   poll(2) over many handles at once. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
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

/* Read what is available from fd into b. Returns 1 on EOF. */
static int zp_drain(int fd, zp_buf *b) {
  for (;;) {
    zp_buf_reserve(b, 65536);
    ssize_t n = read(fd, b->data + b->len, b->cap - b->len);
    if (n > 0) { b->len += n; continue; }
    if (n == 0) return 1;
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
    return 1;
  }
}

static SEXP zp_buf_take(zp_buf *b) {
  SEXP r = PROTECT(Rf_allocVector(RAWSXP, b->len));
  if (b->len) memcpy(RAW(r), b->data, b->len);
  b->len = 0;
  UNPROTECT(1);
  return r;
}

/* Feed `input` to stdin, collect stdout and stderr, until the process has
   exited and both pipes are at EOF, or the timeout passes. Buffers live in
   the handle, so an interrupt (which longjmps out) leaks nothing. */
SEXP zp_communicate(SEXP h, SEXP input, SEXP timeout_) {
  zp_proc *p = zp_get(h);
  double timeout = Rf_asReal(timeout_);
  double deadline = timeout < 0 ? -1 : zp_now_ms() + timeout;
  const unsigned char *in = Rf_isNull(input) ? NULL : RAW(input);
  size_t in_len = Rf_isNull(input) ? 0 : XLENGTH(input), in_off = 0;
  if (!in && p->fd[0] >= 0) { close(p->fd[0]); p->fd[0] = -1; }
  int timed_out = 0;

  for (;;) {
    struct pollfd pf[4];
    int map[4], n = 0;
    if (p->fd[0] >= 0 && in_off < in_len) { pf[n] = (struct pollfd){p->fd[0], POLLOUT, 0}; map[n++] = 0; }
    if (p->fd[1] >= 0 && !p->eof[1]) { pf[n] = (struct pollfd){p->fd[1], POLLIN, 0}; map[n++] = 1; }
    if (p->fd[2] >= 0 && !p->eof[2]) { pf[n] = (struct pollfd){p->fd[2], POLLIN, 0}; map[n++] = 2; }
    int done = zp_exited(p);
    if (!done) { pf[n] = (struct pollfd){p->pidfd, POLLIN, 0}; map[n++] = 3; }
    if (n == 0) break;
    /* Exited and only stdin left to write: nobody will read it. */
    if (done && n == 1 && map[0] == 0) break;

    double left = deadline < 0 ? 200 : deadline - zp_now_ms();
    if (left <= 0) { timed_out = 1; break; }
    int r = poll(pf, n, left > 200 ? 200 : (int) left + 1);
    if (r < 0 && errno != EINTR) Rf_error("poll: %s", strerror(errno));
    for (int i = 0; r > 0 && i < n; i++) {
      if (!pf[i].revents) continue;
      if (map[i] == 0) {
        ssize_t w = write(p->fd[0], in + in_off, in_len - in_off);
        if (w > 0) in_off += w;
        else if (w < 0 && errno != EAGAIN && errno != EINTR) in_off = in_len;
        if (in_off >= in_len) { close(p->fd[0]); p->fd[0] = -1; }
      } else if (map[i] == 1 || map[i] == 2) {
        if (zp_drain(p->fd[map[i]], &p->buf[map[i] - 1])) p->eof[map[i]] = 1;
      }
    }
    R_CheckUserInterrupt();
  }

  const char *nm[] = {"stdout", "stderr", "timed_out", ""};
  SEXP out = PROTECT(Rf_mkNamed(VECSXP, nm));
  SET_VECTOR_ELT(out, 0, zp_buf_take(&p->buf[0]));
  SET_VECTOR_ELT(out, 1, zp_buf_take(&p->buf[1]));
  SET_VECTOR_ELT(out, 2, Rf_ScalarLogical(timed_out));
  UNPROTECT(1);
  return out;
}

/* Non-blocking read of what is available now (after waiting up to
   timeout ms for something to arrive). Attribute "eof" marks the end. */
SEXP zp_read(SEXP h, SEXP which_, SEXP timeout_) {
  zp_proc *p = zp_get(h);
  int w = Rf_asInteger(which_);           /* 1 = stdout, 2 = stderr */
  if (p->fd[w] < 0 && !p->eof[w]) Rf_error("no %s pipe", w == 1 ? "stdout" : "stderr");
  zp_buf *b = &p->buf[w - 1];
  if (p->fd[w] >= 0 && !p->eof[w]) {
    double timeout = Rf_asReal(timeout_);
    if (timeout != 0) {
      double deadline = timeout < 0 ? -1 : zp_now_ms() + timeout;
      for (;;) {
        double left = deadline < 0 ? 200 : deadline - zp_now_ms();
        if (left <= 0) break;
        struct pollfd pf = { p->fd[w], POLLIN, 0 };
        if (poll(&pf, 1, left > 200 ? 200 : (int) left + 1) > 0) break;
        R_CheckUserInterrupt();
      }
    }
    if (zp_drain(p->fd[w], b)) p->eof[w] = 1;
  }
  SEXP r = PROTECT(zp_buf_take(b));
  Rf_setAttrib(r, Rf_install("eof"), Rf_ScalarLogical(p->eof[w]));
  UNPROTECT(1);
  return r;
}

/* Write as much as fits without blocking; returns bytes written. */
SEXP zp_write(SEXP h, SEXP data) {
  zp_proc *p = zp_get(h);
  if (p->fd[0] < 0) Rf_error("stdin is not an open pipe");
  ssize_t n = write(p->fd[0], RAW(data), XLENGTH(data));
  if (n < 0) {
    if (errno == EAGAIN) n = 0;
    else Rf_error("write: %s", strerror(errno));
  }
  return Rf_ScalarReal((double) n);
}

/* Poll a list of handles. Returns an integer matrix: one row per handle,
   columns stdout, stderr, exit; 1 = ready, 0 = not yet, NA = no such fd.
   Data that becomes ready is left in the pipe for proc_read(). */
SEXP zp_poll(SEXP handles, SEXP timeout_) {
  R_xlen_t k = XLENGTH(handles);
  double timeout = Rf_asReal(timeout_);
  struct pollfd *pf = (struct pollfd *) R_alloc(3 * k + 1, sizeof(struct pollfd));
  int *row = (int *) R_alloc(3 * k + 1, sizeof(int));
  int *col = (int *) R_alloc(3 * k + 1, sizeof(int));
  SEXP out = PROTECT(Rf_allocMatrix(INTSXP, k, 3));
  int *o = INTEGER(out);
  double deadline = timeout < 0 ? -1 : zp_now_ms() + timeout;

  for (;;) {
    int n = 0, any = 0;
    for (R_xlen_t i = 0; i < k; i++) {
      zp_proc *p = zp_get(VECTOR_ELT(handles, i));
      for (int c = 0; c < 2; c++) {
        int fd = p->fd[c + 1];
        if (fd < 0) { o[i + c * k] = p->eof[c + 1] ? 1 : NA_INTEGER; any |= p->eof[c+1] && p->buf[c].len; continue; }
        o[i + c * k] = p->buf[c].len ? 1 : 0;
        any |= p->buf[c].len > 0;
        pf[n] = (struct pollfd){fd, POLLIN, 0}; row[n] = i; col[n++] = c;
      }
      int ex = zp_exited(p);
      o[i + 2 * k] = ex;
      any |= ex;
      if (!ex) { pf[n] = (struct pollfd){p->pidfd, POLLIN, 0}; row[n] = i; col[n++] = 2; }
    }
    double left = deadline < 0 ? 200 : deadline - zp_now_ms();
    int r = poll(pf, n, any ? 0 : (left <= 0 ? 0 : (left > 200 ? 200 : (int) left + 1)));
    for (int j = 0; r > 0 && j < n; j++)
      if (pf[j].revents) { o[row[j] + col[j] * k] = 1; any = 1; }
    /* A pipe can report EOF a moment before the pidfd: re-check exits. */
    if (r > 0) {
      if (r > 0) { struct timespec ts = {0, 2000000}; nanosleep(&ts, NULL); }
      for (R_xlen_t i = 0; i < k; i++)
        o[i + 2 * k] = zp_exited(zp_get(VECTOR_ELT(handles, i)));
    }
    if (any || left <= 0) break;
    R_CheckUserInterrupt();
  }
  UNPROTECT(1);
  return out;
}
