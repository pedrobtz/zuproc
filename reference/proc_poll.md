# Wait for activity on several processes at once

One `poll(2)` over the chosen output streams and the pidfds of every
handle. Returns as soon as anything is ready, or at the timeout.

## Usage

``` r
proc_poll(procs, timeout = Inf, streams = c("stdout", "stderr"))
```

## Arguments

- procs:

  A process handle or a list of them.

- timeout:

  Seconds.

- streams:

  Streams the child writes to watch: `"stdout"`, `"stderr"`, or extra
  descriptor numbers.

## Value

A data frame with one row per handle, the pid, a logical column per
stream (`TRUE` when data or end of stream is waiting, `NA` when the
handle has no such pipe) and `exited`.
