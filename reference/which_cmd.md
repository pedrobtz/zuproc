# Find a command on the PATH (Go's exec.LookPath rules)

A name containing a slash is used as given. Otherwise each PATH entry is
searched. An entry that is empty or relative (such as `.`) is never
used: if the command is only found there, `which_cmd()` stops with an
error, as Go's `exec.ErrDot` does, so a file planted in the working
directory cannot shadow a system command.

## Usage

``` r
which_cmd(cmd)
```

## Arguments

- cmd:

  Command name.

## Value

The absolute path, invisibly normalised.
