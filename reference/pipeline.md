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
  text = TRUE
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

## Value

A `zuproc_result` for the last stage, with `status` holding every
stage's exit status.
