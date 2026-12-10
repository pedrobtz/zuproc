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
  cgroup = NULL,
  extra_fds = NULL,
  mark_tree = FALSE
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

- extra_fds:

  Pipes to give the child on descriptor numbers of its own, beyond 0 to
  2 (Go's `ExtraFiles`, Python's `pass_fds`). A named character vector:
  names are the numbers, values say what the child does with each,
  `"read"` or `"write"`. For example
  `c("198" = "read", "199" = "write")` is AFL's fork-server pair. Use
  the number as the stream in
  [`proc_read()`](https://pedrobtz.github.io/zuproc/reference/proc_ops.md),
  [`proc_write()`](https://pedrobtz.github.io/zuproc/reference/proc_ops.md),
  [`proc_close()`](https://pedrobtz.github.io/zuproc/reference/proc_ops.md)
  and
  [`proc_poll()`](https://pedrobtz.github.io/zuproc/reference/proc_poll.md).

- mark_tree:

  Put a unique marker in the child's environment, so
  [`proc_kill_tree()`](https://pedrobtz.github.io/zuproc/reference/proc_kill_tree.md)
  also finds descendants that left the tree (see there).
  [`run()`](https://pedrobtz.github.io/zuproc/reference/run.md) sets it
  when `cleanup_tree = TRUE`.

## Value

A `zuproc_proc` handle.
