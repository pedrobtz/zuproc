# Resource limits that apply to a process

Reads the process's cgroup and walks up its hierarchy, taking the
tightest limit at each level, so the answer is right inside containers
and Kubernetes pods, where the host's CPU and memory totals are not.
Supports cgroup v2 and the v1 `memory`, `cpu` and `pids` controllers.

## Usage

``` r
proc_cgroup(p = proc_self())
```

## Arguments

- p:

  A process handle; defaults to this R session.

## Value

A list: `version`, `path`, `memory_max`, `memory_current` (bytes),
`cpu_max` (cores, `Inf` when unlimited), `cpus_allowed` (affinity),
`pids_max`.
