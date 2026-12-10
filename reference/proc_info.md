# Everything known about one process

One read of `/proc/<pid>/stat` plus `cmdline`, `exe` and `cwd`.

## Usage

``` r
proc_info(p)
```

## Arguments

- p:

  A process handle.

## Value

A list.
