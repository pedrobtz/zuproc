# Operations on a process handle

Timeouts are in seconds; `Inf` waits forever. Every wait can be
interrupted with Ctrl-C.

## Usage

``` r
proc_pid(p)

proc_wait(p, timeout = Inf)

proc_alive(p)

proc_status(p)

proc_signal(p, signal = "TERM")

proc_kill(p, grace = 2, signal = "TERM")

proc_close(p, stream = "stdin")

proc_close_stdin(p)

proc_read(p, stream = "stdout", timeout = 0, text = TRUE, n = Inf)

proc_read_all(p, stream = "stdout", text = TRUE)

proc_write(p, data, stream = "stdin")
```

## Arguments

- p:

  A process handle from
  [`spawn()`](https://pedrobtz.github.io/zuproc/reference/spawn.md) or
  [`proc()`](https://pedrobtz.github.io/zuproc/reference/proc.md).

- timeout:

  Seconds to wait.

- signal:

  Signal name (`"TERM"`, `"INT"`, ...) or number.

- grace:

  Seconds between the polite signal and `SIGKILL` (Go's
  `Cmd.WaitDelay`). `0` sends `SIGKILL` at once.

- stream:

  `"stdin"`, `"stdout"`, `"stderr"`, or the descriptor number of an
  extra pipe given to
  [`spawn()`](https://pedrobtz.github.io/zuproc/reference/spawn.md)
  through `extra_fds`.

- text:

  Return a string (`TRUE`) or raw bytes.

- n:

  Most bytes to return; `Inf` returns everything available.

- data:

  Character string or raw vector.

## Value

`proc_wait()`: `TRUE` if the process exited, `FALSE` on timeout.

`proc_status()`: a list with `running`, `exit_code`, `signal`, `lost`
(someone else reaped the child) and `elapsed` seconds.

`proc_kill()`: `TRUE` if the process was running.

`proc_read()`: what is available now (waiting up to `timeout` for the
first bytes), with attribute `eof`, `TRUE` once the stream has ended and
everything has been read.

`proc_read_all()`: everything until end of stream.

`proc_write()`: number of bytes accepted without blocking, or `NA` if
the child has closed its end.
