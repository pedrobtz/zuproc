# zuproc: Spawn, Manage and Inspect Processes Through 'pidfds'

Runs and manages child processes and inspects running processes through
one process handle. Children are started without copying the R heap,
handles are Linux process file descriptors ('pidfds') so a reused
process id is never signalled, no 'SIGCHLD' handler is installed, and
resource limits are read from the process's control group so that
results are correct inside containers. A successor to 'processx' and
'ps'.

## See also

Useful links:

- <https://pedrobtz.github.io/zuproc/>

## Author

**Maintainer**: Pedro Baltazar <pedrobtz@gmail.com>
