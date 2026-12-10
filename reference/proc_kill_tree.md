# Kill a process and everything it started

Finds the tree three ways, because each misses something the others
catch:

## Usage

``` r
proc_kill_tree(p, grace = 2)
```

## Arguments

- p:

  A process handle.

- grace:

  Seconds between `SIGTERM` and `SIGKILL`; `0` sends `SIGKILL` at once.

## Value

Invisibly, the pids that were signalled.

## Details

- **Parent links**: every descendant of `p` reachable through `ppid`,
  wherever it is, including in a process group or session of its own.

- **The environment marker**, when `p` was spawned with
  `mark_tree = TRUE` (as
  [`run()`](https://pedrobtz.github.io/zuproc/reference/run.md) does
  with `cleanup_tree = TRUE`): every process whose environment carries
  `p`'s marker. This finds descendants re-parented to init after their
  parent exited, which parent links cannot reach. A descendant that
  clears its environment escapes it.

- **The process group**, when `p` was spawned with `group = TRUE` and is
  still running.

Every process found is bound by pidfd before it is signalled, so a pid
reused during the kill is never hit. It sends `SIGTERM`, waits up to
`grace` seconds, looks again for anything started meanwhile, and sends
`SIGKILL` to whatever is left.

`p` itself may have exited already: the marker and the group still find
what it left behind.
