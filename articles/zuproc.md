# Get started with zuproc

``` r

library(zuproc)
```

zuproc starts processes, talks to them, waits for them and stops them,
and inspects any process on the machine, all through one handle bound to
the process by a pidfd. This page runs one small shell script through
each part of the package.

``` r

script <- c("-c", "echo one; sleep 1; echo two >&2")
```

## Run a command

[`run()`](https://pedrobtz.github.io/zuproc/reference/run.md) is the one
call most code needs: it starts the command, feeds it `input`, collects
both output streams without deadlocking, and waits.

``` r

r <- run("sh", script)
r$stdout
r$stderr
r$status
```

## Timeouts and failures

A timeout sends `SIGTERM`, then `SIGKILL` after `grace` seconds, and
everything the command started goes with it, because
`cleanup_tree = TRUE` is the default. A non-zero status, a timeout and a
failure to start are classed errors that carry the result.

``` r

# Open: Q2, should run() raise on a non-zero status by default?
tryCatch(
  run("sh", script, timeout = 0.5),
  zuproc_timeout = function(e) e$result$timed_out
)
run("sh", script, timeout = 0.5, check = FALSE)$signal
```

## One handle for every process

[`spawn()`](https://pedrobtz.github.io/zuproc/reference/spawn.md)
returns a handle at once. Every operation is a function of the handle,
and the same functions work on a process this session did not start,
opened with
[`proc()`](https://pedrobtz.github.io/zuproc/reference/proc.md).

``` r

p <- spawn("sh", script)
proc_poll(list(p), timeout = 2)
proc_read_all(p)
proc_wait(p)
proc_status(p)

proc_info(proc_self())
head(procs())
```

## Limits as the container sees them

[`proc_cgroup()`](https://pedrobtz.github.io/zuproc/reference/proc_cgroup.md)
reads the memory, CPU and pid limits from the process’s control group,
so inside a container it reports the limits that apply there, not the
host’s totals.

``` r

proc_cgroup()
```

## Where next

Every function is in the
[reference](https://pedrobtz.github.io/zuproc/reference/index.html).
