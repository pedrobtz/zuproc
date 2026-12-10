#include <R_ext/Rdynload.h>
#include "zuproc.h"

SEXP zp_spawn(SEXP, SEXP, SEXP, SEXP, SEXP, SEXP, SEXP, SEXP, SEXP);
SEXP zp_attach(SEXP, SEXP);
SEXP zp_pid(SEXP);
SEXP zp_meta(SEXP);
SEXP zp_status(SEXP);
SEXP zp_wait(SEXP, SEXP);
SEXP zp_signal(SEXP, SEXP);
SEXP zp_killpg(SEXP, SEXP);
SEXP zp_close_stream(SEXP, SEXP);
SEXP zp_streams(SEXP);
SEXP zp_find_marker(SEXP);
SEXP zp_communicate(SEXP, SEXP, SEXP, SEXP);
SEXP zp_read(SEXP, SEXP, SEXP, SEXP);
SEXP zp_write(SEXP, SEXP, SEXP);
SEXP zp_poll(SEXP, SEXP, SEXP);
SEXP zp_ps(SEXP);
SEXP zp_cmdline(SEXP);
SEXP zp_exe(SEXP);
SEXP zp_cwd(SEXP);
SEXP zp_usernames(SEXP);

#define DEF(name, n) {#name, (DL_FUNC) &name, n}
static const R_CallMethodDef calls[] = {
  DEF(zp_spawn, 9), DEF(zp_attach, 2), DEF(zp_pid, 1), DEF(zp_meta, 1),
  DEF(zp_status, 1), DEF(zp_wait, 2), DEF(zp_signal, 2), DEF(zp_killpg, 2),
  DEF(zp_close_stream, 2), DEF(zp_streams, 1), DEF(zp_find_marker, 1), DEF(zp_communicate, 4),
  DEF(zp_read, 4), DEF(zp_write, 3), DEF(zp_poll, 3), DEF(zp_ps, 1),
  DEF(zp_cmdline, 1), DEF(zp_exe, 1), DEF(zp_cwd, 1), DEF(zp_usernames, 1),
  {NULL, NULL, 0}
};

void R_init_zuproc(DllInfo *dll) {
  R_registerRoutines(dll, NULL, calls, NULL, NULL);
  R_useDynamicSymbols(dll, FALSE);
  R_forceSymbols(dll, TRUE);
}
