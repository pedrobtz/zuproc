# RFC 0086: `zuproc`, spawning and inspecting processes on pidfds

Adopted from [RFC 0086](https://github.com/pedrobtz/packages/blob/4fa703a8e11ed6bc72b4ee64bb82b99d02ff797c/rfcs/not-started/0086-zuproc-processes-on-pidfds.md)
on 2026-12-10. This file is the single source of truth for the design; the
RFC is now a pointer here.

- **Status:** Proposed. Merging this file adopts the design as the starting
  point for the package's own `.agents/design.md`; each decision in section
  13 stays the maintainer's until the package repository records it.
- **Date:** 2026-12-10.
- **Packages:** `zuproc` (repository `pedrobtz/zuproc` being created by the
  maintainer; CRAN availability of the name still to be confirmed, as the
  lookup could not be made from the session). No `Imports`,
  no `LinkingTo`, no vendored code. `Suggests: testthat` only: the family
  takes no dependency outside base R and `zu*` packages, so the event-loop
  integration (§7) is implemented here rather than borrowed from `later`,
  and comparison tests against `processx` run as a CI script outside the
  package (§9). One shared object written in C. MIT.
- **Platforms:** Linux, macOS and Windows, all three in v0.1.0 (§8).
- **Source:** the conversation of 2026-12-10, which asked for one package
  replacing both `processx` and `ps`, in pure C, with modern Linux APIs,
  an event loop, container awareness and a smaller API, and which asked
  what Python and Go offer that R lacks. `processx` 3.8.3 and `ps` 1.7.6
  as installed (exported API, `nm` of their shared objects, their
  `kill_tree` implementation). Python's `subprocess`, `asyncio`, `trio`
  and `psutil`; Go's `os/exec`, `syscall.SysProcAttr` and `gopsutil`. A
  working Linux prototype, built in the same session, that passes
  `R CMD check` with status OK and 65 tests; its measurements are in §10.
- **Supersedes:** the line in
  [`candidates/base-layer-candidates.md`](https://github.com/pedrobtz/packages/blob/main/rfcs/candidates/base-layer-candidates.md)
  §8 that listed process management (processx) among the things not
  worth replacing. The prototype's numbers in §10 are the reason.

## 1. What zuproc is

`zuproc` starts processes, talks to them through pipes, waits for them,
stops them, and inspects any process on the machine, all through one
handle type. A handle is a pidfd: a file descriptor that names one
process for its whole life, so no signal and no wait can ever reach a
different process that happened to get the same pid.

The one-line statement that governs every decision below:

> **One process handle, bound to the process by a pidfd, with nothing
> global and nothing to install.**

### 1.1 What zuproc is not

- **Not a sandbox.** Confinement (Landlock, seccomp, namespaces,
  rlimits) is `landlock`'s job. `zuproc` exposes one hook (§6.7) so the
  two compose; it never restricts a child itself.
- **Not a system-facts package.** Host CPU model, total memory, disks
  and network interfaces are `fax`'s. `zuproc` reads only the limits of
  a process's own cgroup, because a scheduler of child processes needs
  them (§6.6).
- **Not a shell.** Arguments are a vector, never a parsed string. Shell
  syntax is available by running `sh -c` explicitly.
- **Not a job scheduler.** No queues, no retries, no pools. `mirai`,
  `callr` and friends can be built on top.

### 1.2 Where it sits among existing packages

| Package | Covers | Handle | Language |
| --- | --- | --- | --- |
| `processx` | spawn, pipes, wait, kill | R6 object, 50 methods | C |
| `ps` | inspect, signal, tree | `ps_handle`, 60 exports | C |
| `sys` | spawn, wait | pid integer | C |
| base `system2()` | spawn, wait | none | C via shell |
| `zuproc` | all of the above | external pointer over a pidfd | C |

`processx` and `ps` are good, widely used and maintained. Four things
about their design are fixed by when they were written, and those are
what this package changes:

1. **`fork()`.** `processx` starts every child with `fork()` (its shared
   object imports `fork@GLIBC_2.2.5`). Fork copies the page tables of
   the whole R process, so the cost of starting `true` grows with R's
   heap: 4.4 ms with a small heap and 91 ms with a 2 GB one on the
   prototype's machine (§10).
2. **A global `SIGCHLD` handler.** `processx` installs one at load and
   chains to the previous handler (`processx__setup_sigchld`,
   `processx__notify_old_sigchld_handler`). Signal handlers are process
   state shared with every other package, `parallel` included.
3. **pids as identity.** Both packages guard against pid reuse by
   comparing the start time before acting, which narrows the race but
   cannot close it: the time between the check and `kill()` is still a
   window.
4. **Two packages, two handle types.** `processx` objects convert to `ps`
   handles; the tree kill goes through an environment-variable marker
   that `ps_kill_tree()` finds by scanning every process's environment.

None of the four is a bug. All four have kernel answers that did not
exist, or were not widespread, when the packages were designed: pidfds
(Linux 5.3, 2019), `waitid(P_PIDFD)` (5.4), `CLONE_PIDFD` (5.2),
`close_range()` (5.9), cgroup v2 as the default (most distributions
since 2021).

## 2. Scope

**In v0.1.0 (Linux):**

- **`run()`** (§5.1): the one-call form with `input`, `timeout`,
  `grace`, `check`, `text`, `env`, `wd`, and classed errors carrying the
  result.
- **`spawn()` and the handle** (§5.2): pipes, files, `/dev/null`,
  inheritance, `stderr = "stdout"`, process groups, sessions,
  die-with-parent, cleanup on garbage collection, starting inside a
  cgroup.
- **Handle operations**: wait, status, signal, graceful kill, read,
  write, close stdin.
- **`proc_poll()`** (§6.3): one `poll(2)` over many processes' pipes and
  exits.
- **`pipeline()`** (§6.4): stages connected fd to fd, `pipefail`
  semantics.
- **Inspection** (§6.5): `procs()`, `proc()`, `proc_self()`,
  `proc_info()`, `proc_children()`, `proc_kill_tree()`.
- **`proc_cgroup()`** (§6.6): memory, CPU and pid limits from cgroup v2
  and v1, walking up the hierarchy.
- **`which_cmd()`** with Go's relative-PATH rule (§6.8).
- **Event-loop callbacks** (§7): run R code when a process exits or
  writes output, from R's own event loop, without `later`.
- **Linux, macOS and Windows** (§8), each on its native primitives.

**Not in v0.1.0, and why:**

- **Pseudo-terminals.** `processx` has `pty = TRUE`. Useful for driving
  interactive programs, rare otherwise; later (§14).
- **A `processx` compatibility layer.** Tempting, but the R6 surface is
  what §1.2 argues against. A migration table in the README instead.
- **Per-process I/O counters, open files, sockets, memory maps.**
  `psutil` has them; nobody has asked. Later, each one a column or a
  function, from `/proc`.

## 3. Position in the `zu*` family

| | zuproc |
| --- | --- |
| Role | provider; R API |
| R prefix | `proc_`; plus `run`, `spawn`, `pipeline`, `procs` |
| Info function | `zuproc_info()` (kernel features found at load) |
| Root condition class | `zuproc_error` (subclasses in §6.2) |
| Public C prefix | `zp_` |
| From C | none in v0.1.0 (Q4) |
| Hides symbols | yes (R3) |
| Vendored code | none |
| `Depends: R` | 4.1 (R2) |
| Language | en-GB (R2) |

**Relationships:**

- **`landlock`**: the confinement package. `spawn(pre_exec = )` (§6.7)
  is where its restrictions attach to a child, so `landlock` need not
  spawn processes itself.
- **`fax`**: system facts. It is not a `zu*` package, so `zuproc` does
  not depend on it; `fax` may call `proc_cgroup()` for the container view
  rather than duplicating the cgroup walk (Q3).
- **`zulog`**: RFC 0038 §6.6 writes from forked and daemon processes;
  `zuproc` children that log through `zulog` need nothing special.
- **`zufuzz`**: the first consumer (D13). It runs harnesses, `afl-fuzz`
  and replays through `processx::run(cleanup_tree = TRUE)` in six
  places, and its AFL fork-server mock hands the child pipes on fds 198
  and 199. Those two needs set §6.1's extra descriptors and §6.10's tree
  cleanup. Its switch is a v0.1.0 acceptance criterion (§12).
- **`zuhttp`, `zuspark`**: start helper processes today through
  `processx`; both move when `zuproc` is released.

## 4. Architecture

### 4.1 The handle

One C struct behind an external pointer with a finalizer:

```c
typedef struct {
  pid_t pid, pgid;      /* pgid: own process group, or 0 */
  int pidfd;            /* the identity */
  int fd[3];            /* parent ends of stdin, stdout, stderr */
  int owned;            /* our child: we may reap it */
  int cleanup;          /* kill on garbage collection */
  int reaped, exit_code, term_signal;
  double start_ticks;   /* /proc/<pid>/stat field 22 */
  zp_buf buf[2];        /* output collected by communicate */
} zp_proc;
```

The R object is a two-element list, `ptr` and `command`, with class
`zuproc_proc`. No R6, no environment, no methods: everything is a
function of the handle.

A handle is **owned** when this R process spawned it, and **attached**
when it was opened with `proc(pid)`. Both can be waited on, signalled
and inspected; only an owned handle has an exit status, because only the
parent can reap.

### 4.2 Spawning

The child is created with glibc's `clone()` and the flags
`CLONE_VM | CLONE_VFORK | CLONE_PIDFD | SIGCHLD`, the technique
`posix_spawn()` uses internally:

- `CLONE_VM | CLONE_VFORK`: the child shares R's memory until it calls
  `execve()`, and the parent is suspended until then. No page tables are
  copied, so start-up cost does not depend on R's heap (§10).
- `CLONE_PIDFD`: the pidfd is returned by the same system call that
  created the process. There is no instant at which the child exists
  and the handle does not.

Because the child shares memory, the child function follows the
`posix_spawn` rules: async-signal-safe calls only, no allocation, a
private stack, all signals blocked in the parent across the call. In
order, it resets every signal disposition to default, creates the
process group or session, sets `PR_SET_PDEATHSIG` and rechecks
`getppid()`, writes itself into the target cgroup, moves and duplicates
the three standard descriptors, closes everything else with
`close_range(3, ~0)`, changes directory, unblocks signals and calls
`execve()`.

Errors are reported through the shared memory: the child stores
`errno` and the step it was on before exiting. The parent turns that
into one message, such as `failed to start '/usr/bin/echo' while
changing directory: No such file or directory`, the
idea Python's `subprocess` implements with an extra pipe.

glibc 2.39 added `pidfd_spawn()` and `posix_spawnattr_setcgroup_np()`,
which give the same result through a public interface. The package
prefers them when the build finds them (D8) and keeps the `clone()`
path for older systems.

### 4.3 Waiting without `SIGCHLD`

`zuproc` installs no signal handler. A pidfd becomes readable when its
process exits, so waiting is `poll()` on the pidfd, and reaping is
`waitid(P_PIDFD, pidfd, WEXITED)`, which reaps that one child and no
other. Children started by `system()`, `parallel` or `processx` are
never touched, and the test suite checks it (§9).

If foreign code reaps a `zuproc` child first, for example a third-party
handler calling `waitpid(-1)`, `waitid` fails with `ECHILD`. The handle
then reports the process as exited with `lost = TRUE` and no status,
rather than an error.

Every wait is a loop of `poll()` slices of at most 200 ms with
`R_CheckUserInterrupt()` between them. All state a wait accumulates
lives in the handle, so an interrupt that unwinds the C stack leaks
nothing.

### 4.4 Internal layout

| File | Contents |
| --- | --- |
| `src/spawn.c` | handle, finalizer, `clone()` child, attach, wait, signal |
| `src/io.c` | communicate, read, write, poll |
| `src/procfs.c` | `/proc` parsing, the process table, user names |
| `src/init.c` | registration |
| `R/spawn.R` | `spawn()`, `proc()`, `which_cmd()`, printing |
| `R/handle.R` | handle operations, `proc_poll()` |
| `R/run.R` | `run()`, `pipeline()`, result and errors |
| `R/inspect.R` | `procs()`, `proc_info()`, tree, `proc_cgroup()` |

## 5. Public R API (v0.1.0 shape)

### 5.1 Run

```r
run(cmd, args = character(), input = NULL, timeout = Inf, grace = 2,
    check = TRUE, text = TRUE, stdout = "pipe", stderr = "pipe",
    env = NULL, clear_env = FALSE, wd = NULL, cleanup_tree = TRUE)
pipeline(..., input = NULL, timeout = Inf, grace = 2, check = TRUE,
         text = TRUE, cleanup_tree = TRUE)
```

Both return a `zuproc_result`: `command`, `status`, `signal`, `stdout`,
`stderr`, `timed_out`, `pipes_held`, `elapsed`. For a pipeline,
`status` and `signal` hold one value per stage. A process killed by a
signal has `status = NA` and `signal` set; `processx` encodes the same
as a negative `status`, so a caller moving over reads `signal` instead
(zufuzz's `death_by_signal()` is the one place this matters there).

### 5.2 Spawn and operate

```r
spawn(cmd, args, stdin = "null", stdout = "pipe", stderr = "pipe",
      env = NULL, clear_env = FALSE, wd = NULL, group = TRUE,
      session = FALSE, die_with_parent = TRUE, cleanup = TRUE,
      cgroup = NULL, extra_fds = NULL, mark_tree = FALSE)

proc_pid(p);  proc_status(p);  proc_alive(p)
proc_wait(p, timeout = Inf)
proc_signal(p, signal = "TERM")
proc_kill(p, grace = 2, signal = "TERM")
proc_read(p, stream = "stdout", timeout = 0, text = TRUE, n = Inf)
proc_read_all(p, stream = "stdout")
proc_write(p, data, stream = "stdin")
proc_close(p, stream = "stdin");  proc_close_stdin(p)
proc_poll(procs, timeout = Inf, streams = c("stdout", "stderr"))
```

### 5.3 Inspect

```r
procs(user = TRUE)                 # data frame, the whole table
proc(pid, start_ticks = NA);  proc_self()
proc_info(p)                       # list
proc_children(p, recursive = FALSE)  # list of handles
proc_kill_tree(p, grace = 2)
proc_cgroup(p = proc_self())       # list of limits
which_cmd(cmd)
```

About 25 exports against `processx`'s 50 methods plus `ps`'s 60
functions. The reduction comes from one handle type, from `procs()`
returning a data frame instead of one accessor per field, and from
`proc_info()` returning everything known about a process at once.

## 6. Semantics

### 6.1 Standard streams

Each of `stdin`, `stdout`, `stderr` is `"pipe"`, `"null"`,
`"inherit"`, or a file path; `stderr = "stdout"` merges the two output
streams onto one destination; `stdin` may also be another handle, whose
stdout pipe is then given to the child (§6.4). Parent ends are
non-blocking and close-on-exec; child ends are closed in the parent
right after the spawn.

**Extra descriptors.** `extra_fds = c("198" = "read", "199" =
"write")` gives the child one more pipe per entry, on the descriptor
number named, with the value saying what the child does with it. This
is Go's `Cmd.ExtraFiles` and Python's `pass_fds`, with the number chosen
by the caller, because protocols fix it: AFL's fork server talks on 198
and 199. The descriptor number is then the stream name for
`proc_read()`, `proc_write()`, `proc_close()` and `proc_poll()`. Every
other descriptor above 2 is closed in the child, so nothing else
leaks into it. In the child, every source descriptor is first lifted
above the highest target, then each is `dup2()`ed onto its number, so
targets that collide with sources (or with 0 to 2) cannot clobber each
other. Writes to any pipe block `SIGPIPE` for the call, so a child that
closed its end gives `NA` from `proc_write()`, not a signal in R.

Extra descriptors are pipes only in v0.1.0. Passing an existing file or
socket descriptor through waits for a consumer (§14).

### 6.2 Timeouts, grace and interrupts

A timeout is Go's `CommandContext` with `Cmd.WaitDelay`: when it
passes, the process group gets `SIGTERM`, then `SIGKILL` after `grace`
seconds, and output produced meanwhile is still collected. The result
has `timed_out = TRUE` and the terminating signal; with `check = TRUE`
it is raised as `zuproc_timeout`. A non-zero status raises
`zuproc_status` and a failure to start raises `zuproc_start`; all three
inherit from `zuproc_error` and carry the result.

An interrupt (Ctrl-C) or error during `run()` or `pipeline()` kills
the command's whole tree (§6.10) before control returns to R, trio's
`run_process` rule; the interrupt condition then propagates, so
`tryCatch(interrupt = )` in the caller sees a tree that is already gone.
With `group = TRUE`, the default, the child is in its own process group,
so the terminal's Ctrl-C reaches R only and R decides.

**Output after exit.** A descendant that inherited stdout keeps the pipe
open after the command itself has exited, and a reader waiting for end
of file would wait for the descendant. `run()` reads on for at most
`grace` seconds after the exit (Go's `Cmd.WaitDelay`). Then, with
`cleanup_tree = TRUE`, it stops the holders, which closes the pipe, and
collects the rest; without it, it returns what it has with `pipes_held
= TRUE`.

### 6.3 Polling many processes

`proc_poll(procs, timeout)` runs one `poll()` over every handle's
stdout and stderr pipes and pidfd and returns as soon as anything is
ready: a data frame with `stdout`, `stderr` and `exited` per handle.
Data is left in the pipe for `proc_read()`. A pipe can report end of
file a moment before its pidfd, so exits are re-checked after a wake-up.

### 6.4 Pipelines

`pipeline(c("seq", "1", "100000"), c("wc", "-l"))` spawns each stage
with the previous stage's stdout pipe as its stdin. The bytes flow
through the kernel and never through R. Input and the stderr of every
stage but the last go through temporary files, so that no stage can
block on a full pipe that R is not reading. Failure is `set -o
pipefail`: the first failing stage is named in the error.

### 6.5 Identity and inspection

A process is identified by `(pid, start_ticks)`, the pair `psutil` and
`ps` use. `proc(pid)` reads the start time, opens a pidfd, and reads the
start time again; if the two reads agree, the pidfd names the intended
process whatever happens to the pid later. A caller that already holds
the pair from `procs()` passes `start_ticks` and gets an error if the
pid has been reused.

`procs()` reads the whole table in one C pass, one `stat` file per
process, and resolves user names once per distinct uid. `proc_info()`
adds `cmdline`, `exe` and `cwd`. The idea is `psutil`'s `oneshot()`: one
read answers every field.

`proc_kill_tree()` is described with `run()`'s cleanup in §6.10.

### 6.6 Container limits

`proc_cgroup(p)` reads `/proc/<pid>/cgroup`, maps each controller to its
mount through `/proc/self/mountinfo` (so it works inside a cgroup
namespace), and walks from the process's cgroup to the root taking the
tightest limit at each level. It reports `memory_max`,
`memory_current`, `cpu_max` in cores (`cpu.max`, or `cfs_quota_us /
cfs_period_us` on v1), `cpus_allowed` from the affinity mask, and
`pids_max`.

On the prototype's machine, a hybrid v1 container, `ps` reports 8.4 GB
of memory and `proc_cgroup()` reports the 6.4 GB limit that actually
applies. In a Kubernetes pod with `cpu: 2` on a 64-core node, the
answer to "how many workers" is 2, not 64; that is the reason the
function is here and not only in `fax`.

### 6.7 Composition with `landlock`

`spawn(pre_exec = )` (not in the prototype) takes an external pointer,
with a fixed tag so stray pointers are refused, to a C function with the
signature `int (*)(void *data)` and its data. The function returns `0`
or `-errno`. It runs in the child after the descriptors are set and the
directory changed, and before signals are unmasked and `execve()` is
called, under the same async-signal-safe rules: no allocation, so a
package such as `landlock` prepares its rules in the parent and only
applies them in the child. A non-zero return aborts the spawn with the
error "while running the pre_exec hook". This is how `landlock`
restricts a child without spawning it. R code is never run there (D6).

A hook forces the `clone()` path on Linux, since `pidfd_spawn()` has no
hook point (D16). On macOS (`posix_spawn()`) and Windows
(`CreateProcessW`) there is no point between creation and execution, so
a non-`NULL` `pre_exec` raises a classed `zuproc_unsupported` error;
the argument stays on all three so the API is the same (D12).

The tests use a test-only hook in zuproc's own C, reached through an
unexported helper, because `landlock` may not be in any dependency field
(D11). Composition with the real `landlock` is a CI-only script, like
the `processx` comparison (§9), once `landlock` exposes a hook of this
shape: today it exposes no callable, and its installer allocates.

### 6.8 Finding commands

`which_cmd()` follows Go's `exec.LookPath` after Go 1.19: a name with a
slash is used as given; otherwise PATH is searched, and a hit in an
empty or relative entry such as `.` is an error that tells the user to
write `./cmd`. A file planted in the working directory cannot shadow a
system command.

### 6.9 Garbage collection and exit

An owned handle with `cleanup = TRUE` that is collected while its
process runs sends `SIGKILL` and reaps it. The finalizer is registered
with `onexit = TRUE`, so the same happens when R exits normally.
`die_with_parent = TRUE` covers the abnormal case: if R is killed, the
kernel sends `SIGKILL` to the child.

### 6.10 Cleaning up a tree

`run(cleanup_tree = TRUE)`, the default, stops everything the command
started when the run ends, whichever way it ends: exit, timeout,
interrupt or error. This is `processx`'s `cleanup_tree`, on by default
here (D14), and it is what zufuzz issue #73 needs: a harness's
grandchild, or `afl-fuzz`'s targets, must not outlive the campaign even
when they moved to a process group or session of their own.

No single mechanism finds every descendant, so `proc_kill_tree()` uses
three and takes the union:

| Mechanism | Finds | Misses |
| --- | --- | --- |
| Parent links | other groups and sessions | re-parented to init |
| Environment marker | re-parented descendants | cleared environments |
| Process group | the group, while its leader lives | those that left it |

The marker is an entry `ZUPROC_TREE=<R pid>-<random>` that `spawn(mark_tree
= TRUE)` adds to the child's environment; every descendant inherits it
unless it builds a new environment. The scan reads `/proc/*/environ`
for the exact entry, which a user may do for their own processes.
Parent links are followed from the marked processes as well, which
catches what a marked process started after clearing its environment.
The group is signalled only while the root is alive, when its id cannot
have been reused.

Every process found is attached by pidfd (§6.5) before any signal, so a
pid reused during the kill is never hit. Then `SIGTERM`, a wait of up
to `grace` seconds, a second search for anything forked meanwhile, and
`SIGKILL` to the survivors, repeated until a search finds nothing alive
(at most three rounds).

After a normal exit the sweep still runs: the root is gone, so it is the
marker that finds what was left behind. It costs one pass over `/proc`,
2.8 ms on the prototype's machine with 71 processes, against 1.9 ms for
the whole `run("true")` without it. A run that must be as cheap as
possible passes `cleanup_tree = FALSE`.

When the child was started in a cgroup of its own (`cgroup =`), writing
`1` to `cgroup.kill` (Linux 5.14) is complete by construction and is
used in addition.

## 7. The event-loop integration

Interactive tools want to be told when a process exits or writes,
without blocking R. The usual answer in R is `later` and `promises`;
the family does not depend on them (D11), and does not need to, because
R's own event loop already watches file descriptors.

```r
proc_on_exit(p, function(status) ...)       # once, when p exits
proc_on_output(p, function(chunk) ...,      # each chunk of output
               stream = "stdout")
proc_cancel_callbacks(p)
run_background(cmd, args, callback)         # run() without blocking
```

**Unix.** `R_ext/eventloop.h` exports `addInputHandler()` and
`removeInputHandler()`: R's console loop, and every front end that
honours input handlers (the terminal, RStudio, Positron's kernel),
`select()`s on the registered descriptors and calls the handler when
one is readable. A pidfd and the stdout pipe are such descriptors on
Linux. On macOS, where there is no pidfd, the descriptor is the
package's single `kqueue` (§8), which is itself pollable. This is the
same base-R hook `later` uses internally, called directly.

**Windows.** R has no input handlers there, so the package does what
Rterm's own reader thread and `later`'s Windows backend do (D17). A
message-only window is created lazily from R code, so it belongs to R's
thread. A waiter thread watches process handles
(`RegisterWaitForSingleObject`, or `WaitForMultipleObjects` on at most 63
handles) and reads pipes through an I/O completion port (§8), and does
nothing with R: it only calls `PostMessage()`. The window procedure runs
on R's thread when R pumps messages. Because R also pumps them from
`R_CheckUserInterrupt()`, from `eval` and from console writes, the window
procedure runs callbacks only when `sys.nframe()` is 0 (read with
interrupts suspended, with a re-entrancy counter); otherwise it leaves a
`SetTimer` to retry. Each callback runs under `R_ToplevelExec`, so an
error never unwinds through the window procedure.

Callbacks run only when R is idle at the prompt or processing events,
never in the middle of other R code, and an error in one is reported as
a warning and does not remove the others. On Unix that includes
`Sys.sleep()`; on Windows it does not, since `sys.nframe()` is not 0
there, and a script that waits calls `proc_wait()` or `proc_poll()`
instead. This difference is documented on each callback function.
Bridging to `promises` for packages that use them is a five-line
wrapper on the user's side, documented in the README.

## 8. Platforms

| Need | Linux | macOS | Windows |
| --- | --- | --- | --- |
| Spawn | `clone(CLONE_VFORK)` | `posix_spawn()` | `CreateProcessW` |
| Identity handle | pidfd | `kqueue` `EVFILT_PROC` + pid | process `HANDLE` |
| Wait | `poll()` on pidfd | `kevent()` | `WaitForMultipleObjects` |
| Tree | process group, cgroup | process group | job object |
| Die with parent | `PR_SET_PDEATHSIG` | kqueue watcher | job object (1) |
| Inspect | `/proc` | `proc_pidinfo()`, `sysctl` | `NtQuery*`, Toolhelp |
| Limits | cgroups | none | job object limits |

(1) `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`.

The handle struct and the R layer do not change; each platform is one
`spawn_<os>.c` and one `procinfo_<os>.c`, and the R API is the same on
all three. What differs, and is documented per function:

- **Identity.** Linux has pidfds. macOS has none, so a handle pairs the
  pid with its start time and an `EVFILT_PROC` registration; the race
  that pidfds close is narrowed to the instant between check and signal,
  as in `ps` today. A Windows process `HANDLE` is as strong as a pidfd.
- **Tree kill.** Windows job objects give the tree kill and
  die-with-parent exactly, and replace the marker. On macOS the tree
  kill is parent links, the group and the marker, the environment being
  read with `sysctl(KERN_PROCARGS2)`; macOS refuses that for
  platform binaries, so a re-parented `/bin/sleep` is not found by
  marker there (zufuzz's fixture uses an R process for this reason).
- **Limits.** `proc_cgroup()` is Linux only; on Windows the equivalent
  is the job object's limits, on macOS there is none and the function
  returns the machine's totals with `version = NA`.
- **Pipes.** Anonymous pipe handles cannot be waited on, so Windows
  pipes are overlapped named pipes read through an I/O completion port,
  as `processx` does; this also lifts `WaitForMultipleObjects()`'s limit
  of 64 handles.
- **Signals.** Windows has no signals. `proc_signal(p, "TERM")` sends
  `CTRL_BREAK_EVENT` to a child started in its own process group
  (`CREATE_NEW_PROCESS_GROUP`), `"KILL"` is `TerminateProcess()`, and
  other names are an error.
- **Arguments.** Windows takes one command line, not a vector, so
  `spawn()` quotes the vector by the `CommandLineToArgvW` rules, and
  refuses `.bat` and `.cmd` targets whose arguments would need
  `cmd.exe` quoting (the BatBadBut issue of 2024), as Rust's standard
  library does.

## 9. Testing

Oracles, not coverage (the shared assurance rule):

- **Behaviour against `processx`.** For each `run()` case, the same
  command through `processx::run()` gives the same stdout, stderr and
  status. This runs as a CI script that installs `processx` next to
  `zuproc`, not as a package test, so `processx` is in no dependency
  field.
- **zufuzz's scenarios.** A grandchild in its own session killed on
  timeout; a double-forked daemon swept after a normal exit; a run in a
  child R interrupted with `SIGINT`, returning `"interrupted"` and
  leaving no process; `cleanup_tree = FALSE` leaving the daemon alone;
  the AFL shape on fds 198 and 199 (write, read, poll, close, end of
  file); only the requested descriptors present in the child; `NA` from
  a write to a closed reader.
- **Platform parity.** The same test files run on the Linux, macOS and
  Windows legs; a behaviour that differs by platform (§8) is tested
  under `skip_on_os()` with the documented alternative asserted.
- **Isolation.** A child started by `system2()` before and after a
  `zuproc` child returns its own status, proving no handler or reaper
  interferes.
- **Deadlock.** Megabytes on stdout and stderr at once, megabytes of
  input, both through `run()`.
- **Identity.** `proc(pid, start_ticks + 1)` errors as reused; a handle
  attached before the process exits reports the exit.
- **Interrupts.** A script sends `SIGINT` to an R process inside
  `run(sh -c "sleep & sleep; wait")`; no `sleep` survives.
- **Garbage collection.** A dropped handle's process is gone after
  `gc()`.
- **Containers.** CI runs the cgroup tests inside a container with
  `--memory` and `--cpus` set, comparing `proc_cgroup()` to the flags.
- **gctorture** at the scheduled step over the C entry points.

**Oracles per boundary**, chosen when the roadmap was written
(2026-12-10):

- `run()` results: `processx::run()` on the same command, in a CI script.
- Input, arguments and environment the child receives (`emits`): a
  recorder child that writes back, as hex, the bytes it got; on Windows
  the same recorder checks `CommandLineToArgvW` quoting.
- `/proc/<pid>/stat`, `environ` and `cmdline` (`untrusted-input`): a
  round trip against lines built from known fields, in a C test binary
  and a fuzz harness, which needs those parsers in C that builds without
  R headers.
- The two Linux spawn paths (D8): each other, case by case.
- `proc_cgroup()`: the limits a CI container was started with.
- `procs()` on macOS: `ps` on the same machine.

## 10. Performance targets

Measured on the prototype (2 vCPU cloud container, Linux 6.18, R 4.3.3),
mean of 200 calls of `run("true")`:

| R heap | `zuproc` | `processx` 3.8.3 |
| --- | --- | --- |
| small | 1.7 ms | 4.4 ms |
| 2 GB, touched | 1.1 ms | 91 ms |

The second row is the point: `fork()` cost grows with resident memory,
and `CLONE_VFORK` cost does not. Data science R sessions are large, and
tools such as `callr` and `targets` spawn often.

Targets for v0.1.0: `run("true")` under 2 ms regardless of heap size;
`procs()` on 1000 processes under 20 ms; `proc_poll()` over 100
handles waking within 1 ms of the first event.

## 11. Roadmap

The stages, their order and exit criteria are in [roadmap.md](roadmap.md).

## 12. Acceptance criteria for v0.1.0

- Every behaviour in §6 and §7 has a passing test with an oracle.
- No `sigaction()` call outside the child; `nm` of the shared object
  shows no `fork`.
- §10's targets met on the r-actions Linux runners; start-up on macOS
  and Windows no slower than `processx` on the same runner.
- zufuzz's test suite passes with `processx` replaced by `zuproc`, on
  the platforms zufuzz supports.
- `R CMD check --as-cran` clean on the Linux, macOS and Windows legs;
  no `Imports`; `Suggests: testthat` only.
- A README table mapping each common `processx` and `ps` call to its
  `zuproc` form.

## 13. Decisions

Marked **(M)** when the maintainer decided it in the conversation and
**(C)** when this RFC decides it and the maintainer may overturn it.

- **D1 (M).** One package for spawning and inspection, one handle type.
- **D2 (M).** Pure C, no external libraries, no Rust.
- **D3 (M).** Name `zuproc` (over `zupsx`).
- **D4 (M).** Modern kernel interfaces: pidfds and vfork-style spawning
  on Linux, no `SIGCHLD` handler anywhere.
- **D5 (C).** Handles are external pointers in a plain list, not R6;
  operations are functions.
- **D6 (C).** No R code runs between clone and exec. The `pre_exec`
  hook takes C function pointers only.
- **D7 (C).** Defaults: own process group, die with parent, kill on
  garbage collection, stdin from `/dev/null`. They favour not leaking
  processes over compatibility with `processx` defaults.
- **D8 (C).** Prefer glibc's `pidfd_spawn()` when available; keep the
  `clone()` path for glibc before 2.39 and musl.
- **D9 (C).** Linux 5.3 is the floor (pidfds). Older kernels get a
  clear error at load, not a fallback to pids and `SIGCHLD`.
- **D10 (C).** Pipeline side channels (input, early stderr) go through
  temporary files rather than an R-level multiplexer.
- **D11 (M).** No dependency outside base R and the `zu*` family, in
  any field but `Suggests: testthat`. What another package would
  provide is implemented here or left out; hence §7 without `later`.
- **D12 (M).** Linux, macOS and Windows in v0.1.0, one R API on all
  three (§8).
- **D13 (M).** zufuzz is the first consumer; its needs are v0.1.0 scope.
- **D14 (C).** `cleanup_tree = TRUE` is the default for `run()` and
  `pipeline()`, and finds descendants by parent links, an environment
  marker and the process group together (§6.10).
- **D15 (C).** Extra descriptors are pipes with caller-chosen numbers;
  passing arbitrary existing descriptors waits for a consumer.
- **D16 (M, 2026-12-10).** The `pre_exec` hook is tested through a
  test-only hook in zuproc's own C, with real `landlock` composition as a
  CI-only script; it forces the `clone()` path, and is a classed
  unsupported error on macOS and Windows (§6.7). Main reason: `landlock`
  cannot be a dependency (D11) and exposes no callable today, and a
  function pointer exercises the same path whichever library defines it.
- **D17 (M, 2026-12-10).** Windows callbacks go through a message-only
  window on R's thread, posted to by a waiter thread and guarded by
  `sys.nframe() == 0` (§7). Main reason: Rterm and `later` already use
  this path, which reaches Rgui, Rterm, RStudio and Positron at the idle
  prompt; without the guard callbacks would run inside other R code.

## 14. Later versions, in the order they are expected

- **Pseudo-terminals**: `spawn(pty = TRUE)` over `posix_openpt()`.
- **More inspection** from `psutil`: I/O counters, open files, sockets,
  memory maps, environment.
- **Resource usage at exit**: `waitid` does not return `rusage`; read it
  from `/proc/<pid>/stat` just before reaping, or use `wait4`.
- **Spawning into a fresh cgroup** created and removed by `zuproc`, for
  per-child memory and CPU limits.
- **Passing existing descriptors** (files, sockets) through
  `extra_fds`, not only new pipes.

## 15. What Python and Go contribute

The conversation asked which ideas from those two ecosystems belong
here. Each entry says where it landed.

**Python:**

- `subprocess.run(check, timeout, input, capture_output)` is `run()`
  (§5.1): the one call most code needs, with a result object and a
  classed error.
- `Popen.communicate()` is `run()`'s engine: one loop that feeds stdin
  and drains both outputs, so neither side can fill a pipe and deadlock.
- `psutil`'s `(pid, create_time)` identity and `oneshot()` are §6.5.
- `psutil.process_iter(attrs=)` is `procs()`, as a data frame.
- `psutil.wait_procs(procs, timeout, callback)` is `proc_poll()`.
- `Process.children(recursive=True)` is `proc_children()`.
- trio's `run_process` cancelling the child when the caller is
  cancelled is §6.2's interrupt rule.
- asyncio's awaitable processes are §7, as callbacks on R's own event
  loop.
- `os.pidfd_open()` and `os.posix_spawn()` in the standard library are
  the evidence that these interfaces are mainstream.

**Go:**

- `exec.Cmd` as a value configured then started is `spawn()`'s
  argument list; no object to mutate.
- `exec.CommandContext` with `Cmd.Cancel` and `Cmd.WaitDelay` is
  `timeout` plus `grace` (§6.2).
- `SysProcAttr{Setpgid, Setsid, Pdeathsig}` are `group`, `session`,
  `die_with_parent`; `SysProcAttr.CgroupFD` (`CLONE_INTO_CGROUP`) is
  `cgroup`.
- `exec.LookPath` returning `ErrDot` is `which_cmd()` (§6.8).
- `os.Process` holding a pidfd since Go 1.23 is the handle (§4.1).
- `gopsutil`'s container awareness is `proc_cgroup()` (§6.6).
- `io.Pipe` chaining between commands is `pipeline()` (§6.4).

## 16. Open questions

- **Q1.** Settled: all three platforms in v0.1.0 (D12).
- **Q2.** `run()` raises on a non-zero status by default, as
  `processx::run(error_on_status = TRUE)` does. Python defaults to
  `check=False`. Keep R's convention? This RFC keeps it.
- **Q3.** Does the cgroup walk live here only, or should `fax` also call
  it?
- **Q5.** Is `testthat` in `Suggests` the accepted exception to D11, as
  in the rest of the family?
- **Q4.** Should sibling packages get a C API (spawn and wait from C)?
  `zuhttp` and `zuspark` would use it; v0.1.0 waits for a request.
