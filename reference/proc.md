# Attach to a running process

Returns a handle for a process this R session did not start. The handle
holds a pidfd, opened between two reads of the process's start time, so
it is bound to that exact process even if the pid is later reused. Its
exit status is not available (only the parent can reap a process).

## Usage

``` r
proc(pid, start_ticks = NA_real_)

proc_self()
```

## Arguments

- pid:

  Process id.

- start_ticks:

  Optional start time (clock ticks after boot) the process must have, as
  returned in `procs()$start_ticks`.
