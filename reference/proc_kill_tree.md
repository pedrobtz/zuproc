# Kill a process and everything it started

Signals the descendants found through the parent links (each through its
own pidfd) and, when the process was spawned with `group = TRUE`, its
whole process group, which also catches daemonised grandchildren that
were re-parented to init. Then waits `grace` seconds and repeats with
`SIGKILL`.

## Usage

``` r
proc_kill_tree(p, grace = 2)
```

## Arguments

- p:

  A process handle.

- grace:

  Seconds between `SIGTERM` and `SIGKILL`.

## Value

Invisibly, the pids that were signalled.
