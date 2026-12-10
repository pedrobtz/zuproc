#' Find a command on the PATH (Go's exec.LookPath rules)
#'
#' A name containing a slash is used as given. Otherwise each PATH entry is
#' searched. An entry that is empty or relative (such as `.`) is never used:
#' if the command is only found there, `which_cmd()` stops with an error, as
#' Go's `exec.ErrDot` does, so a file planted in the working directory
#' cannot shadow a system command.
#' @param cmd Command name.
#' @return The absolute path, invisibly normalised.
#' @export
which_cmd <- function(cmd) {
  stopifnot(is.character(cmd), length(cmd) == 1L, nzchar(cmd))
  if (grepl("/", cmd, fixed = TRUE)) {
    if (!file.exists(cmd)) start_error("command not found: ", cmd)
    return(cmd)
  }
  dirs <- strsplit(Sys.getenv("PATH"), ":", fixed = TRUE)[[1]]
  for (d in dirs) {
    candidate <- file.path(if (nzchar(d)) d else ".", cmd)
    if (file.access(candidate, 1L) == 0L && !dir.exists(candidate)) {
      if (!startsWith(d, "/")) {
        start_error("'", cmd, "' resolves to ", candidate,
             " through a relative PATH entry; write './", cmd,
             "' to run it deliberately")
      }
      return(candidate)
    }
  }
  start_error("command not found on PATH: ", cmd)
}

signal_number <- function(sig) {
  if (is.numeric(sig)) return(as.integer(sig))
  sig <- sub("^SIG", "", toupper(sig))
  nums <- c(HUP = 1L, INT = 2L, QUIT = 3L, KILL = 9L, USR1 = 10L,
            USR2 = 12L, TERM = 15L, CONT = 18L, STOP = 19L, TSTP = 20L)
  if (!sig %in% names(nums)) stop("unknown signal: ", sig, call. = FALSE)
  nums[[sig]]
}

build_env <- function(env, clear_env) {
  if (is.null(env) && !clear_env) return(NULL)
  base <- if (clear_env) character() else Sys.getenv()
  base <- stats::setNames(as.character(base), names(base))
  if (!is.null(env)) {
    if (is.null(names(env)) || any(!nzchar(names(env))))
      stop("`env` must be a named character vector", call. = FALSE)
    base[names(env)] <- as.character(env)
  }
  paste0(names(base), "=", base)
}

stdio_spec <- function(x, name) {
  if (inherits(x, "zuproc_proc")) return(x$ptr)
  if (is.null(x)) return("null")
  if (isFALSE(x)) return("null")
  if (isTRUE(x)) return("pipe")
  stopifnot(is.character(x), length(x) == 1L)
  if (name != "stderr" && x == "stdout") stop("only stderr can be \"stdout\"")
  x
}

new_proc <- function(ptr, command) {
  structure(list(ptr = ptr, command = command), class = "zuproc_proc")
}

#' Start a process
#'
#' Starts `cmd` with `args` and returns a process handle at once. The child
#' is created with `clone(CLONE_VM | CLONE_VFORK | CLONE_PIDFD)`, so R's
#' heap is never copied and the handle holds a pidfd from the first
#' instant: signals and waits can never reach a different process that
#' reused the pid.
#'
#' @param cmd Command; looked up with [which_cmd()].
#' @param args Character vector of arguments.
#' @param stdin,stdout,stderr `"pipe"`, `"null"`, `"inherit"`, a file
#'   path, or for `stdin` another process handle whose stdout pipe is
#'   connected directly (fd to fd, never through R). `stderr = "stdout"`
#'   merges the two streams.
#' @param env Named character vector of variables to set or override.
#' @param clear_env Start from an empty environment instead of R's.
#' @param wd Working directory for the child.
#' @param group Put the child in its own process group, so
#'   [proc_kill_tree()] also reaches descendants that were re-parented.
#' @param session Start a new session (`setsid()`), detaching from the
#'   terminal. Implies a new group.
#' @param die_with_parent Kill the child if R dies (`PR_SET_PDEATHSIG`).
#' @param cleanup Kill the child when the handle is garbage collected.
#' @param cgroup A cgroup v2 directory to start the child in.
#' @return A `zuproc_proc` handle.
#' @export
spawn <- function(cmd, args = character(), stdin = "null", stdout = "pipe",
                  stderr = "pipe", env = NULL, clear_env = FALSE, wd = NULL,
                  group = TRUE, session = FALSE, die_with_parent = TRUE,
                  cleanup = TRUE, cgroup = NULL) {
  path <- which_cmd(cmd)
  argv <- c(cmd, as.character(args))
  if (!is.null(wd)) wd <- normalizePath(wd, mustWork = FALSE)
  if (!is.null(cgroup)) cgroup <- file.path(cgroup, "cgroup.procs")
  stdio <- list(stdio_spec(stdin, "stdin"), stdio_spec(stdout, "stdout"),
                stdio_spec(stderr, "stderr"))
  opts <- as.integer(c(group, session, die_with_parent, cleanup, 0L, 0L))
  ptr <- tryCatch(
    .Call(zp_spawn, path, argv, build_env(env, clear_env), wd, stdio,
          opts, cgroup),
    error = function(e) stop(structure(
      class = c("zuproc_start", "zuproc_error", "error", "condition"),
      list(message = conditionMessage(e), call = NULL, command = argv))))
  new_proc(ptr, argv)
}

#' Attach to a running process
#'
#' Returns a handle for a process this R session did not start. The handle
#' holds a pidfd, opened between two reads of the process's start time, so
#' it is bound to that exact process even if the pid is later reused.
#' Its exit status is not available (only the parent can reap a process).
#' @param pid Process id.
#' @param start_ticks Optional start time (clock ticks after boot) the
#'   process must have, as returned in `procs()$start_ticks`.
#' @export
proc <- function(pid, start_ticks = NA_real_) {
  ptr <- .Call(zp_attach, as.integer(pid), as.double(start_ticks))
  new_proc(ptr, NULL)
}

#' @rdname proc
#' @export
proc_self <- function() proc(Sys.getpid())

#' @export
format.zuproc_proc <- function(x, ...) {
  st <- proc_status(x)
  what <- if (is.null(x$command)) "attached" else paste(x$command, collapse = " ")
  state <- if (st$running) "running"
           else if (!is.na(st$exit_code)) paste("exited", st$exit_code)
           else if (!is.na(st$signal)) paste("killed by signal", st$signal)
           else "exited"
  sprintf("<zuproc %d: %s> %s", proc_pid(x), state, what)
}

#' @export
print.zuproc_proc <- function(x, ...) {
  cat(format(x), "\n", sep = "")
  invisible(x)
}

start_error <- function(...) {
  stop(structure(class = c("zuproc_start", "zuproc_error", "error", "condition"),
                 list(message = paste0(...), call = NULL)))
}
