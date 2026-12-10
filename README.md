
# zuproc

<!-- badges: start -->
[![R-CMD-check](https://github.com/pedrobtz/zuproc/actions/workflows/R-CMD-check.yaml/badge.svg)](https://github.com/pedrobtz/zuproc/actions/workflows/R-CMD-check.yaml)
[![coverage](https://raw.githubusercontent.com/pedrobtz/zuproc/gh-pages/badges/coverage.svg)](https://github.com/pedrobtz/zuproc/actions/workflows/coverage.yaml)
<!-- badges: end -->

zuproc starts, talks to, waits for and stops processes, and inspects any
process on the machine, through one handle type. It replaces both
processx and ps. The handle is a Linux pidfd, so a reused pid is never
signalled. Children are started vfork-style, so starting one costs the
same whatever the size of R's heap. No `SIGCHLD` handler is installed,
and limits are read from the process's cgroup, which gives the right
numbers inside containers.

The design is RFC 0086 in
[pedrobtz/packages](https://github.com/pedrobtz/packages). The code is a
Linux-only prototype.

## Installation

You can install the development version of zuproc from [GitHub](https://github.com/) with:

``` r
# install.packages("pak")
pak::pak("pedrobtz/zuproc")
```

## Example

``` r
library(zuproc)

run("echo", c("hello", "world"))$stdout
run("sleep", "10", timeout = 0.5, check = FALSE)$timed_out
pipeline(c("seq", "1", "100000"), c("wc", "-l"))$stdout

p <- spawn("sh", c("-c", "echo one; sleep 1; echo two"))
proc_poll(p)
proc_read_all(p)
proc_wait(p)

head(procs())
proc_cgroup()
```

