# List processes

The whole process table in one C pass over `/proc`, as a data frame.
`start_ticks` with `pid` identifies a process uniquely; pass both to
[`proc()`](https://pedrobtz.github.io/zuproc/reference/proc.md) to
attach without a pid-reuse race.

## Usage

``` r
procs(user = TRUE)
```

## Arguments

- user:

  Also resolve `uid` to a user name.

## Value

A data frame: `pid`, `ppid`, `pgid`, `name`, `state`, `uid`, `threads`,
`cpu_user`, `cpu_system` (seconds), `rss`, `vms` (bytes), `started`
(POSIXct), `start_ticks`, and `user` when requested.
