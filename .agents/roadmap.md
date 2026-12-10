# zuproc: roadmap

Status: draft 2026-12-10. Implements [design.md](design.md).
Target: v0.1.0, the first CRAN release.
Tracking: [v0.1.0 (#3)](https://github.com/pedrobtz/zuproc/issues/3), with
one sub-issue per stage.

The Linux prototype is already on `main` (pull requests #1 and #2): the
design's §2 Linux scope without the callbacks, `zuproc_info()`, the
`pidfd_spawn()` path and `pre_exec`, with zufuzz's extra descriptors and
tree cleanup. The stages below start from it. It merged on the quick
profile only, so its C has never run under the full set; Stage 0 does
that first.

## Stages

<!-- markdownlint-disable MD013 -->
| Stage | Title | CI | Issue | Pull request | Done |
| --- | --- | --- | --- | --- | --- |
| 0 | [Package identity](#stage-0--package-identity) | full | [#4](https://github.com/pedrobtz/zuproc/issues/4) | | |
| 1 | [Oracles](#stage-1--oracles) | quick | [#5](https://github.com/pedrobtz/zuproc/issues/5) | | |
| 2 | [Handle lifetime and /proc parsing](#stage-2--handle-lifetime-and-proc-parsing) | full | [#6](https://github.com/pedrobtz/zuproc/issues/6) | | |
| 3 | [pidfd_spawn path and zuproc_info](#stage-3--pidfd_spawn-path-and-zuproc_info) | full | [#7](https://github.com/pedrobtz/zuproc/issues/7) | | |
| 4 | [Container limits and cgroup.kill](#stage-4--container-limits-and-cgroupkill) | quick | [#8](https://github.com/pedrobtz/zuproc/issues/8) | | |
| 5 | [macOS](#stage-5--macos) | full | [#9](https://github.com/pedrobtz/zuproc/issues/9) | | |
| 6 | [Windows](#stage-6--windows) | full | [#10](https://github.com/pedrobtz/zuproc/issues/10) | | |
| 7 | [Event-loop callbacks](#stage-7--event-loop-callbacks) | full | [#11](https://github.com/pedrobtz/zuproc/issues/11) | | |
| 8 | [pre_exec hook](#stage-8--pre_exec-hook) | quick | [#12](https://github.com/pedrobtz/zuproc/issues/12) | | |
| 9 | [Performance and zufuzz acceptance](#stage-9--performance-and-zufuzz-acceptance) | quick | [#13](https://github.com/pedrobtz/zuproc/issues/13) | | |
| 10 | [Assurance](#stage-10--assurance) | quick | [#14](https://github.com/pedrobtz/zuproc/issues/14) | | |
| 11 | [Full CI](#stage-11--full-ci) | full | [#15](https://github.com/pedrobtz/zuproc/issues/15) | | |
| 12 | [v0.1.0 readiness](#stage-12--v010-readiness) | full | [#16](https://github.com/pedrobtz/zuproc/issues/16) | | |
| 13 | [Review](#stage-13--review) | full | [#17](https://github.com/pedrobtz/zuproc/issues/17) | | |
<!-- markdownlint-enable MD013 -->

The README's `processx` and `ps` migration table (design §12) is prose: it
goes in its own documentation pull request beside any stage, not in one.

## Stage 0 — Package identity

**Issue.** [#4](https://github.com/pedrobtz/zuproc/issues/4), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full — first compiled code: the prototype's C (clone child,
finalizer, external pointers) has never run under valgrind, ASan or
gctorture step 100, and every later stage builds on it.`

**Goal.** The package has its identity, its assurance file and every CI
caller it needs, the full set is green on the prototype, and a quick pull
request finishes in under five minutes.

**Work.**

- `DESCRIPTION`: `Authors@R` with `cph`; `NEWS.md` without the "Initial
  CRAN submission" bullet until there is one.
- `.agents/assurance.md` from `templates/assurance.md`, kinds `compiled`,
  `untrusted-input` (`/proc/<pid>/stat`, `environ` and `cmdline` are
  written by any process: a `comm` may hold a closing parenthesis and a
  space, or a newline), `lifecycle` (the process handle) and `emits`
  (input, arguments and environment the child receives). Rows for what
  exists today; each later stage adds its own. Gaps filed as issues.
- Callers: `assurance.yml` with `ungated-jobs: fail`, `native-checks.yml`
  (sanitizers with ASan, valgrind, lto, rchk, analyzers, cran-special),
  `gctorture.yml` with the daily cron. Each on its own schedule slot.
- `R-CMD-check.yaml`: `runners` limited to the Ubuntu rows. The package
  compiles only on Linux until Stage 5 (macOS) and Stage 6 (Windows), which
  put those rows back; Stage 6 adds the Windows R-devel row, which
  `pkg-implement` otherwise adds here.
- The test runner: `tools/ci-run-tests.R`, shuffled, printing its seed,
  run from the file, with coverage on.
- Timing of the quick profile recorded here, and tuned if over five
  minutes (`quick-containers`, gctorture `quick-step`).

**Tests.**

- Order independence of the existing suite: the shuffled runner with its
  printed seed, `tools/ci-run-tests.R`.
- The prototype's C: the full set's sanitizers, valgrind and gctorture
  step 100 over the existing suite.

**Exit criteria.**

- `assurance.yml` green: every `done` backed by a calling workflow, every
  gap an open issue.
- A quick-profile pull request run finishes in under five minutes.
- A full-profile run green on the pull request, and a dispatched step-100
  gctorture run green on its last commit.

**Design.** [§3](design.md#3-position-in-the-zu-family),
[§9](design.md#9-testing).

## Stage 1 — Oracles

**Issue.** [#5](https://github.com/pedrobtz/zuproc/issues/5), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `quick`.

**Goal.** Every behaviour the prototype has is checked against something
that knows the answer, before any stage changes the code under it.

**Work.**

- `tools/oracle/processx.R` and its own gated workflow on Linux: installs
  `processx` beside `zuproc` (no dependency field names it) and compares
  `run()` case by case.
- A child-side recorder: a small R or `sh` script that writes back, as
  hex, exactly the bytes it received on stdin, its argv and its
  environment.
- The `kill_group()` fix: no group signal after the leader may have been
  reaped (the `cleanup_tree = FALSE` path in `R/run.R`).
- The deadlock, isolation and interrupt cases of design §9 that the suite
  does not have yet.

**Tests.**

- `run()` stdout, stderr, status and signal: `processx::run()` on the same
  command, in `tools/oracle/processx.R`.
- Input, argv and environment reaching the child (the `emits` boundary):
  the bytes the recorder received, including NUL-free binary input, empty
  arguments, non-ASCII and `=` in values, in `test-emits.R`.
- Megabytes on stdout and stderr at once, and megabytes of input: byte
  counts and checksums compared with what the child wrote, in
  `test-run.R`.
- No foreign child touched: `system2()` and `parallel::mcparallel()`
  statuses before and after a `zuproc` child, in `test-isolation.R`.
- `kill_group()` after the leader is reaped: a group whose id is reused
  by a recorder process is not signalled, in `test-tree.R`.
- An `SIGINT` to an R process inside `run(sh -c "sleep & sleep; wait")`
  leaves no `sleep`, in `test-tree.R`.

**Exit criteria.**

- Each test above exists, compares with its named oracle, and was seen to
  fail (the `kill_group()` test against the unfixed code).
- The processx oracle workflow green on the pull request.
- `.agents/assurance.md` rows for the `emits` boundary and the processx
  comparison, each naming its test.
- `R CMD check` passes on the quick r-actions profile.

**Design.** [§6.2](design.md#62-timeouts-grace-and-interrupts),
[§6.10](design.md#610-cleaning-up-a-tree), [§9](design.md#9-testing).

## Stage 2 — Handle lifetime and /proc parsing

**Issue.** [#6](https://github.com/pedrobtz/zuproc/issues/6), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full — a finalizer change and a new fuzzed parser of untrusted
input: ASan, valgrind and gctorture step 100 before the spawn paths and
platforms build on both.`

**Goal.** A handle behaves in every order of use, survives a fork of R,
and the `/proc` parsers are C that builds without R and is fuzzed.

**Work.**

- Fork guard: the handle records the pid that created it; the finalizer
  and every signalling operation act only in that process. Today a handle
  inherited by an `mcparallel()` child would `SIGKILL` the parent's child
  when collected there.
- The `/proc/<pid>/stat`, `environ` and `cmdline` parsers moved to a
  C file with no R headers, with a C test binary (`ctest/`) and a fuzz
  harness.
- `fuzz.yml` with a `reach-floor`, `alloc-failure.yml` and `mutation.yml`
  callers wired now that there is C to run them on.

**Tests.**

- Handle sequences: wait after kill, read after close, write after exit,
  close twice, `proc_kill_tree()` on a reaped handle, `gc()` mid-read; a
  state-transition test comparing each step with a model of the handle,
  in `test-handle-sequences.R`.
- Fork guard: a handle collected in an `mcparallel()` child leaves the
  process running in the parent, in `test-fork.R`.
- Unwind: an interrupt or error during `proc_wait()`, `proc_read()` and
  `run()` leaves no descriptor open (`/proc/self/fd` before and after), in
  `test-unwind.R`.
- `stat` parser: round trip against stat lines built from known fields,
  with `comm` holding `)`, `(`, spaces and newlines, in `ctest/` and the
  fuzz harness, which compares with the same builder.
- `ZP_MAX_STREAMS`: 12, 13 and 14 extra descriptors (the limit is 13), in
  `test-extra-fds.R`.

**Exit criteria.**

- Each test above exists, compares with its named oracle, and was seen to
  fail (the fork test against the unguarded finalizer).
- `.agents/assurance.md`: the handle's Objects row (sequences, fork,
  unwind, owner), the `/proc` Boundaries row, the `extra_fds` Limits row;
  `fuzz`, `fuzz-reach`, `alloc-failure` and `mutation` rows `done`.
- A full-profile run green on the pull request, and a dispatched step-100
  gctorture run green on its last commit.

**Design.** [§4.1](design.md#41-the-handle),
[§6.5](design.md#65-identity-and-inspection),
[§6.9](design.md#69-garbage-collection-and-exit).

## Stage 3 — pidfd_spawn path and zuproc_info

**Issue.** [#7](https://github.com/pedrobtz/zuproc/issues/7), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full — a second spawn path selected at build time: ASan and
valgrind on both paths before every platform stage copies the shape.`

**Goal.** zuproc uses glibc's `pidfd_spawn()` where the build finds it,
keeps the `clone()` path for older glibc and musl, refuses kernels below
5.3 at load, and reports what it found.

**Work.**

- A `configure` probe for `pidfd_spawn()` and
  `posix_spawnattr_setcgroup_np()`; both paths compiled where available,
  with an internal switch that forces `clone()` for tests.
- `zuproc_info()`: kernel version, pidfd, `close_range()`,
  `cgroup.kill` support, the spawn path in use.
- Load-time error below Linux 5.3 (D9).

**Tests.**

- Spawn path parity: every `test-run.R` and `test-extra-fds.R` case under
  both paths gives the same result (a differential pair), in
  `test-spawn-paths.R`.
- Start-failure messages name the same step on both paths, in
  `test-spawn-paths.R`.
- `zuproc_info()` agrees with `uname -r` and with probing each feature
  directly, in `test-info.R`.

**Exit criteria.**

- Each test above exists, compares with its named oracle, and was seen to
  fail.
- `nm` of the shared object shows no `fork` (design §12).
- A full-profile run green on the pull request.

**Design.** [§4.2](design.md#42-spawning), D8, D9 in
[§13](design.md#13-decisions).

## Stage 4 — Container limits and cgroup.kill

**Issue.** [#8](https://github.com/pedrobtz/zuproc/issues/8), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `quick`.

**Goal.** `proc_cgroup()` is checked against limits CI set itself, and a
child started in its own cgroup is stopped by `cgroup.kill`.

**Work.**

- A package workflow, gated, running the cgroup tests inside a container
  started with `--memory`, `--cpus` and `--pids-limit`, on Linux only.
- `cgroup.kill` (Linux 5.14) in the tree kill when the child has its own
  cgroup, in addition to the three mechanisms of §6.10.

**Tests.**

- `memory_max`, `cpu_max` and `pids_max`: the container's flags, in
  `test-cgroup.R` under the container job.
- `cgroup.kill`: a child in a delegated cgroup whose descendants left its
  group and session and cleared their environment; the cgroup's
  `cgroup.procs` is empty afterwards, in `test-tree.R`.
- cgroup v1: the hybrid layout's files built in a temporary directory and
  read through the same walk, compared with their values, in
  `test-cgroup.R`; GitHub runners have v2 only.

**Exit criteria.**

- Each test above exists, compares with its named oracle, and was seen to
  fail.
- The container workflow green on the pull request.
- `R CMD check` passes on the quick r-actions profile.

**Design.** [§6.6](design.md#66-container-limits),
[§6.10](design.md#610-cleaning-up-a-tree).

## Stage 5 — macOS

**Issue.** [#9](https://github.com/pedrobtz/zuproc/issues/9), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full — a macOS-only code path: the macOS legs.`

**Goal.** The same R API works on macOS through `posix_spawn()`, `kqueue`
and `proc_pidinfo()`.

**Work.**

- `spawn_macos.c` and `procinfo_macos.c`; the macOS row back in
  `runners`.
- The tree kill by parent links, group and marker, the environment read
  with `sysctl(KERN_PROCARGS2)`.
- `proc_cgroup()` returning the machine's totals with `version = NA`.

**Tests.**

- The existing test files on the macOS leg; each documented difference
  (identity narrowed to the check-to-signal instant, marker blind to
  platform binaries, no cgroup) under `skip_on_os()` with the documented
  alternative asserted.
- `procs()` and `proc_info()`: `ps -o pid,ppid,uid,comm` on the same
  machine, in `test-inspect.R`.

**Exit criteria.**

- Each test above exists, compares with its named oracle, and was seen to
  fail.
- `.agents/assurance.md` rows for the macOS paths.
- A full-profile run green on the pull request, macOS legs included.

**Design.** [§8](design.md#8-platforms).

## Stage 6 — Windows

**Issue.** [#10](https://github.com/pedrobtz/zuproc/issues/10), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full — a Windows-only code path: the Windows legs, R-devel
included.`

**Goal.** The same R API works on Windows through `CreateProcessW`, job
objects and Toolhelp.

**Work.**

- `spawn_windows.c` and `procinfo_windows.c`; `OS_type: unix` and the
  Linux-only `SystemRequirements` removed; the Windows release and R-devel
  rows in `runners`.
- Argument quoting by the `CommandLineToArgvW` rules, refusing `.bat` and
  `.cmd` targets that need `cmd.exe` quoting.
- Job objects for the tree kill and die-with-parent; `"TERM"` as
  `CTRL_BREAK_EVENT`, `"KILL"` as `TerminateProcess()`.
- Pipes as overlapped named pipes read through an I/O completion port
  (design §8), which Stage 7's waiter thread reuses.

**Tests.**

- Argument quoting (an `emits` boundary): the argv the child receives,
  from a recorder child, for spaces, quotes, trailing backslashes and
  empty strings, in `test-emits.R`.
- BatBadBut refusal: `.bat` targets with `"` and `%` in arguments refused
  before anything starts, in `test-run.R`.
- Tree kill: a grandchild outside the group is gone after
  `proc_kill_tree()`, in `test-tree.R`.
- Signal names other than `TERM` and `KILL` refused, in `test-handle.R`.
- More than 64 handles in one `proc_poll()`: 70 children, every exit
  reported, in `test-handle.R`.

**Exit criteria.**

- Each test above exists, compares with its named oracle, and was seen to
  fail.
- `.agents/assurance.md` rows for the Windows argument boundary and paths.
- A full-profile run green on the pull request, both Windows legs included.

**Design.** [§8](design.md#8-platforms).

## Stage 7 — Event-loop callbacks

**Issue.** [#11](https://github.com/pedrobtz/zuproc/issues/11), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full — a worker thread on Windows and R's input handlers on
Unix: threadcheck, valgrind and the platform legs.`

**Goal.** R code runs when a process exits or writes output, from R's own
event loop, on all three platforms, without `later`.

**Work.**

- `proc_on_exit()`, `proc_on_output()`, `proc_cancel_callbacks()`,
  `run_background()`.
- Unix through `addInputHandler()`; Windows through a message-only window
  on R's thread with the `sys.nframe() == 0` guard and a retry timer
  (D17).

**Tests.**

- Order and count: callbacks for a script that writes three chunks and
  exits arrive as three outputs then one exit, compared with the script's
  own log, in `test-callbacks.R` (run inside `Sys.sleep()` loops).
- An error in one callback is a warning and the others still run, in
  `test-callbacks.R`.
- Cancelled callbacks never run; a collected handle's callbacks are
  removed, in `test-callbacks.R`.
- Never inside other R code: a callback due while a long R loop runs
  inside a function fires only after it returns, on every platform, in
  `test-callbacks.R`.
- No R API off the main thread: `threadcheck`.

**Exit criteria.**

- Each test above exists, compares with its named oracle, and was seen to
  fail.
- A full-profile run green on the pull request, `threadcheck` included.

**Design.** [§7](design.md#7-the-event-loop-integration).

## Stage 8 — pre_exec hook

**Issue.** [#12](https://github.com/pedrobtz/zuproc/issues/12), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `quick`.

**Goal.** Another package can restrict a child between descriptor setup
and `execve()` through a C callable, without spawning it.

**Work.**

- `spawn(pre_exec = )` on Linux, forcing the `clone()` path; a classed
  `zuproc_unsupported` error on macOS and Windows (D16).
- A test-only hook in zuproc's own C behind an unexported helper.
- A CI-only `landlock` composition script, filed as an issue if
  `landlock` has no hook of this shape yet; not an exit criterion.

**Tests.**

- After descriptors were set: the hook writes `H` to fd 1, then `echo x`
  runs, and stdout is exactly `"Hx\n"`, in `test-pre-exec.R`.
- Inherited descriptors already closed: the hook's `fcntl()` on one gives
  `EBADF`, in `test-pre-exec.R`.
- In the child, before `execve()`: an `RLIMIT_NOFILE` the hook sets is
  what `sh -c 'ulimit -n'` prints, and R's own limit is unchanged, in
  `test-pre-exec.R`.
- `-EPERM` aborts the spawn: a classed error naming the hook step, the
  target never runs, no descriptor leaks, in `test-pre-exec.R`.
- macOS and Windows: `expect_error(class = "zuproc_unsupported")`, in
  `test-pre-exec.R`.

**Exit criteria.**

- Each test above exists, compares with its named oracle, and was seen to
  fail.
- `R CMD check` passes on the quick r-actions profile.

**Design.** [§6.7](design.md#67-composition-with-landlock), D6 in
[§13](design.md#13-decisions).

## Stage 9 — Performance and zufuzz acceptance

**Issue.** [#13](https://github.com/pedrobtz/zuproc/issues/13), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `quick`.

**Goal.** The performance targets hold on the r-actions runners, and
zufuzz's suite passes with `zuproc` in place of `processx`.

**Work.**

- `tools/bench/` measuring `run("true")` with a small and a 2 GB heap,
  `procs()` over the runner's table, `proc_poll()` over 100 handles; run by
  a gated job in the full profile, which fails over the targets.
- A job that installs zufuzz's `zuproc` branch with this pull request's
  package and runs its suite.
- The Get started vignette evaluated (`pkg-docs`).

**Tests.**

- `run("true")` under 2 ms whatever the heap, `procs()` under 20 ms on
  1000 processes, `proc_poll()` waking within 1 ms: the targets of §10, in
  `tools/bench/`, with `processx` on the same runner as the reference for
  macOS and Windows.
- zufuzz's suite: its own expectations, in the zufuzz job.

**Exit criteria.**

- The benchmark job green on a `full-ci` dispatch on the branch.
- The zufuzz job green on the pull request.
- `R CMD check` passes on the quick r-actions profile, vignette included.

**Design.** [§10](design.md#10-performance-targets),
[§12](design.md#12-acceptance-criteria-for-v010).

## Stage 10 — Assurance

**Issue.** [#14](https://github.com/pedrobtz/zuproc/issues/14), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `quick`.

**Goal.** No new features. The package meets the shared assurance rules
for `compiled`, `untrusted-input`, `lifecycle` and `emits`.

**Work.**

- Every required check wired, every row of `.agents/assurance.md` filled.
- The mutation survivors, the fuzz-reach gaps and the native coverage gaps
  read; those missing an oracle filed as issues.

**Tests.**

- Whatever the gap lists show is unchecked: each new test names its
  oracle in the issue that asked for it.

**Exit criteria.**

- `assurance.yml` green.
- Every remaining `gap #<issue>` closed, or moved under "After 0.1.0" with
  a reason.

**Design.** [§9](design.md#9-testing).

## Stage 11 — Full CI

**Issue.** [#15](https://github.com/pedrobtz/zuproc/issues/15), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full` (always).

**Goal.** No new features. The full r-actions profile is green on the
default branch's code.

**Work.**

- Run the full profile (`full-ci`): valgrind, ASan, every platform leg,
  `nosuggests`, `nold`, cran-special; fix what it finds.
- Dispatch gctorture at step 100 on the branch and fix what it finds,
  with any open `gctorture` issue the scheduled run filed.

**Tests.**

- Each fix carries the test that reproduced its finding.

**Exit criteria.**

- A full-profile run green on the pull request, and a dispatched one green
  on the merge commit.
- A dispatched step-100 gctorture run green on the pull request's last
  commit.

**Design.** [§12](design.md#12-acceptance-criteria-for-v010).

## Stage 12 — v0.1.0 readiness

**Issue.** [#16](https://github.com/pedrobtz/zuproc/issues/16), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full` (always).

**Goal.** The package is version 0.1.0 and everything a submission needs
is in place.

**Work.**

- `Version: 0.1.0` and the matching `NEWS.md` heading.
- `cran-comments.md` listing the r-actions CI legs as test environments.
- `urlchecker::url_check()` and `spelling::spell_check_package()` clean
  (en-GB).
- The name's CRAN availability confirmed (design header).

**Tests.**

- None new; the suite as it stands.

**Exit criteria.**

- `DESCRIPTION` says 0.1.0 and `NEWS.md` has its heading.
- URL and spelling checks clean.
- A full-profile r-actions run green on the merge commit.

**Design.** [§12](design.md#12-acceptance-criteria-for-v010).

## Stage 13 — Review

**Issue.** [#17](https://github.com/pedrobtz/zuproc/issues/17), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuproc/issues/3).

**CI.** `full` (always).

**Goal.** No new features. The release candidate has passed a critical
review and a CRAN review.

**Work.**

1. Critical review with `pkg-critical-review` (code, tests and style). Its
   blocking and required findings become sub-issues of the Review issue,
   fixed together in one pull request that closes each.
2. CRAN review with `pkg-cran-review`, after those fixes, every FAIL and
   WARN resolved.

**Tests.**

- Each finding's fix carries the test that shows it.

**Exit criteria.**

- Every blocking and required review issue closed.
- The `pkg-cran-review` table clean.
- `NEWS.md` reflects every user-visible fix.
- A full-profile run green on the default branch, whose head becomes the
  release commit.

**Design.** [§12](design.md#12-acceptance-criteria-for-v010).

## After 0.1.0

- [§14](design.md#14-later-versions-in-the-order-they-are-expected):
  pseudo-terminals, more inspection, resource usage at exit, fresh
  cgroups, passing existing descriptors; each waits for a consumer.
- [§2](design.md#2-scope), "Not in v0.1.0": a `processx` compatibility
  layer is not planned at all; the README table replaces it.
- Q4 in [§16](design.md#16-open-questions): a C API for sibling packages
  waits for zuhttp or zuspark to ask.

## Blocking open questions

- Q2 in [§16](design.md#16-open-questions) blocks Stage 12: whether
  `run()` raises on a non-zero status by default is API, settled before
  the version is.

Settled 2026-12-10, before any stage started: §7 on Windows (D17) and
§6.7's fixture and platforms (D16).
