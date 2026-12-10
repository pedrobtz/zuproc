# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working
with code in this repository.

## Shared conventions

The portfolio’s shared rules (`workflow`, `r-package`, `ci`,
`native-code`, `correctness`, `assurance`) come from the
[r-skills](https://github.com/pedrobtz/r-skills) plugin’s `rules/`,
loaded at session start because of the marker above. Never copy them
here. Where this file and a shared rule disagree, this file wins for
this package. Cloud sessions do not load the plugin and run without
them.

## What this is

zuproc spawns child processes, talks to them through pipes, waits for
and stops them, and inspects any process on the machine, all through one
handle type bound to the process by a pidfd. It replaces both processx
and ps. Dependency stance: no `Imports`, no `LinkingTo`, no vendored
code, `Suggests: testthat` only (plus knitr and rmarkdown for the
vignette); what `later` or processx would provide is implemented here or
left out. It is not a sandbox (that is `landlock`, through a `pre_exec`
hook), not a system-facts package (that is `fax`), not a shell
(arguments are a vector) and not a job scheduler.

The specification is
[`.agents/design.md`](https://pedrobtz.github.io/zuproc/.agents/design.md),
adopted from RFC 0086. It outranks this file: `CLAUDE.md` orients, the
design decides.

## Current state

As of 2026-12-10: a Linux-only prototype covering design §2’s Linux
scope except the event-loop callbacks (§7), `zuproc_info()` and the
`pre_exec` hook (§6.7). Built and working:
[`run()`](https://pedrobtz.github.io/zuproc/reference/run.md),
[`pipeline()`](https://pedrobtz.github.io/zuproc/reference/pipeline.md),
[`spawn()`](https://pedrobtz.github.io/zuproc/reference/spawn.md) with
extra descriptors and tree marking, every `proc_*` handle operation,
[`proc_poll()`](https://pedrobtz.github.io/zuproc/reference/proc_poll.md),
[`procs()`](https://pedrobtz.github.io/zuproc/reference/procs.md),
[`proc()`](https://pedrobtz.github.io/zuproc/reference/proc.md),
[`proc_info()`](https://pedrobtz.github.io/zuproc/reference/proc_info.md),
[`proc_children()`](https://pedrobtz.github.io/zuproc/reference/proc_children.md),
[`proc_kill_tree()`](https://pedrobtz.github.io/zuproc/reference/proc_kill_tree.md),
[`proc_cgroup()`](https://pedrobtz.github.io/zuproc/reference/proc_cgroup.md),
[`which_cmd()`](https://pedrobtz.github.io/zuproc/reference/which_cmd.md).
Not built: the `pidfd_spawn()` path (D8), `cgroup.kill`, macOS and
Windows (§8), the callbacks, the processx oracle script. The roadmap in
[`.agents/roadmap.md`](https://pedrobtz.github.io/zuproc/.agents/roadmap.md)
is still a stub.

## Versions and dependents

`v0.1.0` issue: created by `pkg-roadmap`. Sibling packages that depend
on this one before CRAN does: zufuzz, the first consumer, whose switch
from processx is a v0.1.0 acceptance criterion (design §12, D13). zuhttp
and zuspark move once it is released.

## Commands

Only the shared commands so far. The package does not compile on macOS
(`clone()`, `prctl()`, pidfds), so check and test it on Linux: in a
container or through CI.

## Architecture

The R-to-C boundary is
[`.Call()`](https://rdrr.io/r/base/CallExternal.html) on the `zp_*`
entry points registered in
[src/init.c](https://pedrobtz.github.io/zuproc/src/init.c). A handle is
a list of `ptr` (an external pointer to a `zp_proc`,
[src/zuproc.h](https://pedrobtz.github.io/zuproc/src/zuproc.h)) and
`command`, class `zuproc_proc`; every operation is a function of the
handle, no R6. All per-process state, including output read but not yet
returned, lives in the `zp_proc`.

- [src/spawn.c](https://pedrobtz.github.io/zuproc/src/spawn.c): handle
  and finalizer, the `clone()` child, attach, wait, signal.
- [src/io.c](https://pedrobtz.github.io/zuproc/src/io.c):
  `zp_communicate` (the engine of
  [`run()`](https://pedrobtz.github.io/zuproc/reference/run.md)), read,
  write, poll.
- [src/procfs.c](https://pedrobtz.github.io/zuproc/src/procfs.c):
  `/proc` parsing, the process table, the tree marker scan.
- [R/run.R](https://pedrobtz.github.io/zuproc/R/run.R):
  [`run()`](https://pedrobtz.github.io/zuproc/reference/run.md) and
  [`pipeline()`](https://pedrobtz.github.io/zuproc/reference/pipeline.md)
  share `finish()`, which owns the timeout, grace and cleanup logic.
- [R/inspect.R](https://pedrobtz.github.io/zuproc/R/inspect.R):
  [`procs()`](https://pedrobtz.github.io/zuproc/reference/procs.md),
  [`proc_info()`](https://pedrobtz.github.io/zuproc/reference/proc_info.md),
  the tree kill,
  [`proc_cgroup()`](https://pedrobtz.github.io/zuproc/reference/proc_cgroup.md).

Streams 0 to 2 are stdin, stdout and stderr; streams 3 and up are
`extra_fds`, addressed from R by the child’s descriptor number. macOS
and Windows are planned as one `spawn_<os>.c` and one `procinfo_<os>.c`
each, with the handle struct and the R layer unchanged (design §8).

## Invariants that are easy to break

- **`zp_child()` shares R’s memory** (`CLONE_VM | CLONE_VFORK`). Only
  async-signal-safe calls there: no allocation, no R API, no stdio. It
  exits through `syscall(SYS_exit_group)`, because `R CMD check` flags
  `_exit()`. Errors go back through `a->err` and `a->stage`; a new step
  needs a new stage name in `zp_stage_name()`. Signals stay blocked in
  the parent across `clone()`.
- **No `SIGCHLD` handler, no `waitpid(-1)` or `wait()`.** Reaping is
  only `waitid(P_PIDFD)` on our own pidfd, and signalling an individual
  process is only `pidfd_send_signal()`. A pid-based `kill()` reopens
  the reuse race the package exists to close; `killpg()` is allowed only
  while the group’s leader is alive, as
  [`proc_kill_tree()`](https://pedrobtz.github.io/zuproc/reference/proc_kill_tree.md)
  does. `kill_group()` in `R/run.R` (the `cleanup_tree = FALSE` path)
  still sends its final `SIGKILL` after the leader may have been reaped.
  `test-handle.R` checks
  [`system2()`](https://rdrr.io/r/base/system2.html) children still get
  their status.
- **Everything a wait accumulates lives in the handle.** Waits loop in
  `poll()` slices of at most 200 ms with `R_CheckUserInterrupt()`
  between them, which can longjmp; a local buffer or descriptor would
  leak.
- **[`run()`](https://pedrobtz.github.io/zuproc/reference/run.md) and
  [`pipeline()`](https://pedrobtz.github.io/zuproc/reference/pipeline.md)
  clean up in [`on.exit()`](https://rdrr.io/r/base/on.exit.html) inside
  `finish()`.** An interrupt or error kills with grace 0 before control
  returns; moving the kill out of
  [`on.exit()`](https://rdrr.io/r/base/on.exit.html) breaks the
  interrupted-run test in `test-tree.R`.
- **Child descriptors are lifted above the highest target before any
  `dup2()`**, so a target that collides with a source (or with 0 to 2)
  never clobbers it. `ZP_MAX_STREAMS` (16) caps streams per handle.
- **Writes block `SIGPIPE` for the call** (`pthread_sigmask` in `io.c`):
  a closed reader gives `NA` from
  [`proc_write()`](https://pedrobtz.github.io/zuproc/reference/proc_ops.md),
  never a signal in R.
- **A process killed by a signal has `status = NA` and `signal` set**,
  not processx’s negative status. Callers migrating from processx depend
  on this.
- **Defaults favour not leaking processes** (D7, D14): own process
  group, die with parent, kill on garbage collection with the finalizer
  registered `onexit = TRUE`, stdin from `/dev/null`,
  `cleanup_tree = TRUE`.

## Testing

No external conformance suite; the processx comparison is planned as a
CI script outside the package (design §9), so processx stays out of
every dependency field.
[tests/testthat/helper-tree.R](https://pedrobtz.github.io/zuproc/tests/testthat/helper-tree.R)
provides `pid_running()` (alive and not a zombie, from
`/proc/<pid>/stat`), `wait_gone()` and `read_pid()` (poll a pid file a
script writes) for the tree and daemon scenarios. The interrupted-run
test skips on CRAN. Suite runtime: not measured yet.

## Continuous integration

Calls the shared r-actions `r-cmd-check.yml` (profile `auto`),
`coverage.yml` and `cran-release.yml`, plus the stock r-lib
`pkgdown.yaml`. No package-specific workflows yet; the design plans a
cgroup container leg (stage 3) and macOS and Windows legs (stages 4 and
5).
