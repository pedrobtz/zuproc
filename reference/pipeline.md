# Run a pipeline of commands

Each argument is a character vector, command first. Stdout of each is
connected to stdin of the next by a kernel pipe, so the data never
passes through R. Like `set -o pipefail`, the pipeline fails if any
stage fails.

## Usage

``` r
pipeline(
  ...,
  input = NULL,
  timeout = Inf,
  grace = 2,
  check = TRUE,
  text = TRUE,
  cleanup_tree = TRUE
)
```

## Arguments

- ...:

  Commands, e.g. `c("sort", "-r")`.

- input:

  Character or raw data written to the child's stdin.

- timeout:

  Seconds before the child is stopped.

- grace:

  Seconds between `SIGTERM` and `SIGKILL` after a timeout.

- check:

  Raise an error when the exit status is not zero, the process was
  killed, or the timeout passed.

- text:

  Decode output as UTF-8 text; `FALSE` returns raw vectors.

- cleanup_tree:

  When the run ends, by exit, timeout, interrupt or error, also stop
  everything the command started that is still running, including
  descendants that moved to a process group or session of their own or
  were re-parented to init. See
  [`proc_kill_tree()`](https://pedrobtz.github.io/zuproc/reference/proc_kill_tree.md)
  for how they are found. Like
  [`processx::run()`](http://processx.r-lib.org/reference/run.md)'s
  argument of the same name, but on by default.

## Value

A `zuproc_result` for the last stage, with `status` holding every
stage's exit status.
