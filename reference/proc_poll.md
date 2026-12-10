# Wait for activity on several processes at once

One `poll(2)` over the stdout and stderr pipes and the pidfds of every
handle. Returns as soon as anything is ready, or at the timeout.

## Usage

``` r
proc_poll(procs, timeout = Inf)
```

## Arguments

- procs:

  A process handle or a list of them.

- timeout:

  Seconds.

## Value

A data frame with one row per handle and logical columns `stdout`,
`stderr` (`NA` when there is no pipe) and `exited`.
