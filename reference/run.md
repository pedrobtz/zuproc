# Run a command and collect its output

The one-call form, after Python's `subprocess.run()`: start, feed
`input`, collect both streams without deadlocking, and wait. On timeout
the process is sent `SIGTERM`, then `SIGKILL` after `grace` seconds. If
the wait is interrupted (Ctrl-C) or errors, the child and its process
group are killed before control returns to R.

## Usage

``` r
run(
  cmd,
  args = character(),
  input = NULL,
  timeout = Inf,
  grace = 2,
  check = TRUE,
  text = TRUE,
  stdout = "pipe",
  stderr = "pipe",
  env = NULL,
  clear_env = FALSE,
  wd = NULL,
  cleanup_tree = TRUE
)
```

## Arguments

- cmd:

  Command; looked up with
  [`which_cmd()`](https://pedrobtz.github.io/zuproc/reference/which_cmd.md).

- args:

  Character vector of arguments.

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

- stdout, stderr:

  `"pipe"` captures; see
  [`spawn()`](https://pedrobtz.github.io/zuproc/reference/spawn.md) for
  the others.

- env:

  Named character vector of variables to set or override.

- clear_env:

  Start from an empty environment instead of R's.

- wd:

  Working directory for the child.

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

A `zuproc_result`: `command`, `status`, `signal`, `stdout`, `stderr`,
`timed_out`, `elapsed`.
