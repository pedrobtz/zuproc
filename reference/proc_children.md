# Children of a process

Children of a process

## Usage

``` r
proc_children(p, recursive = FALSE)
```

## Arguments

- p:

  A process handle.

- recursive:

  Include grandchildren and below.

## Value

A list of handles, each bound to its process by pidfd.
