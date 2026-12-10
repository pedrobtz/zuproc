# Start a process

Starts `cmd` with `args` and returns a process handle at once. The child
is created with `clone(CLONE_VM | CLONE_VFORK | CLONE_PIDFD)`, so R's
heap is never copied and the handle holds a pidfd from the first
instant: signals and waits can never reach a different process that
reused the pid.

## Usage

``` r
spawn(
  cmd,
  args = character(),
  stdin = "null",
  stdout = "pipe",
  stderr = "pipe",
  env = NULL,
  clear_env = FALSE,
  wd = NULL,
  group = TRUE,
  session = FALSE,
  die_with_parent = TRUE,
  cleanup = TRUE,
  cgroup = NULL
)
```

## Arguments

- cmd:

  Command; looked up with
  [`which_cmd()`](https://pedrobtz.github.io/zuproc/reference/which_cmd.md).

- args:

  Character vector of arguments.

- stdin, stdout, stderr:

  `"pipe"`, `"null"`, `"inherit"`, a file path, or for `stdin` another
  process handle whose stdout pipe is connected directly (fd to fd,
  never through R). `stderr = "stdout"` merges the two streams.

- env:

  Named character vector of variables to set or override.

- clear_env:

  Start from an empty environment instead of R's.

- wd:

  Working directory for the child.

- group:

  Put the child in its own process group, so
  [`proc_kill_tree()`](https://pedrobtz.github.io/zuproc/reference/proc_kill_tree.md)
  also reaches descendants that were re-parented.

- session:

  Start a new session (`setsid()`), detaching from the terminal. Implies
  a new group.

- die_with_parent:

  Kill the child if R dies (`PR_SET_PDEATHSIG`).

- cleanup:

  Kill the child when the handle is garbage collected.

- cgroup:

  A cgroup v2 directory to start the child in.

## Value

A `zuproc_proc` handle.
