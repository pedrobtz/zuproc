#' Run a command and collect its output
#'
#' The one-call form, after Python's `subprocess.run()`: start, feed
#' `input`, collect both streams without deadlocking, and wait. On timeout
#' the process is sent `SIGTERM`, then `SIGKILL` after `grace` seconds. If
#' the wait is interrupted (Ctrl-C) or errors, the child and its process
#' group are killed before control returns to R.
#'
#' @inheritParams spawn
#' @param input Character or raw data written to the child's stdin.
#' @param timeout Seconds before the child is stopped.
#' @param grace Seconds between `SIGTERM` and `SIGKILL` after a timeout.
#' @param check Raise an error when the exit status is not zero, the
#'   process was killed, or the timeout passed.
#' @param text Decode output as UTF-8 text; `FALSE` returns raw vectors.
#' @param stdout,stderr `"pipe"` captures; see [spawn()] for the others.
#' @param cleanup_tree When the run ends, by exit, timeout, interrupt or
#'   error, also stop everything the command started that is still
#'   running, including descendants that moved to a process group or
#'   session of their own or were re-parented to init. See
#'   [proc_kill_tree()] for how they are found. Like `processx::run()`'s
#'   argument of the same name, but on by default.
#' @return A `zuproc_result`: `command`, `status`, `signal`, `stdout`,
#'   `stderr`, `timed_out`, `pipes_held`, `elapsed`. `pipes_held` is
#'   `TRUE` when, `grace` seconds after the command exited, something it
#'   started still held its output pipes open and was not stopped (only
#'   possible with `cleanup_tree = FALSE`); output written after that is
#'   not in the result.
#' @export
run <- function(cmd, args = character(), input = NULL, timeout = Inf,
                grace = 2, check = TRUE, text = TRUE, stdout = "pipe",
                stderr = "pipe", env = NULL, clear_env = FALSE, wd = NULL,
                cleanup_tree = TRUE) {
  stdin <- if (is.null(input)) "null" else "pipe"
  p <- spawn(cmd, args, stdin = stdin, stdout = stdout, stderr = stderr,
             env = env, clear_env = clear_env, wd = wd,
             mark_tree = cleanup_tree)
  finish(list(p), input, timeout, grace, check, text,
         cleanup_tree = cleanup_tree)
}

#' Run a pipeline of commands
#'
#' Each argument is a character vector, command first. Stdout of each is
#' connected to stdin of the next by a kernel pipe, so the data never passes
#' through R. Like `set -o pipefail`, the pipeline fails if any stage fails.
#' @param ... Commands, e.g. `c("sort", "-r")`.
#' @inheritParams run
#' @return A `zuproc_result` for the last stage, with `status` holding
#'   every stage's exit status.
#' @export
pipeline <- function(..., input = NULL, timeout = Inf, grace = 2,
                     check = TRUE, text = TRUE, cleanup_tree = TRUE) {
  cmds <- list(...)
  stopifnot(length(cmds) >= 1L)
  n <- length(cmds)
  # Input and the stderr of every stage but the last go through files, so
  # no stage can block on a full pipe that R is not draining.
  tmp <- character()
  on.exit(unlink(tmp), add = TRUE)
  prev <- "null"
  if (!is.null(input)) {
    f <- tempfile("zuproc-in-"); tmp <- c(tmp, f)
    if (is.character(input)) input <- charToRaw(enc2utf8(paste(input, collapse = "")))
    writeBin(input, f)
    prev <- f
  }
  errf <- vapply(seq_len(n - 1L), function(i) tempfile("zuproc-err-"), "")
  tmp <- c(tmp, errf)
  procs <- vector("list", n)
  ok <- FALSE
  on.exit(if (!ok) for (q in procs) if (!is.null(q)) stop_proc(q, 0, cleanup_tree), add = TRUE)
  for (i in seq_len(n)) {
    cmd <- cmds[[i]]
    procs[[i]] <- spawn(cmd[[1]], cmd[-1], stdin = prev, stdout = "pipe",
                        stderr = if (i < n) errf[[i]] else "pipe",
                        mark_tree = cleanup_tree)
    prev <- procs[[i]]
  }
  ok <- TRUE
  finish(procs, NULL, timeout, grace, check, text, errf,
         cleanup_tree = cleanup_tree)
}

# Shared tail of run() and pipeline(): the last process's stdout is the
# result; stderr is the last stage's pipe plus the earlier stages' files.
finish <- function(procs, input, timeout, grace, check, text,
                   errfiles = character(), cleanup_tree = TRUE) {
  last <- procs[[length(procs)]]
  # Runs on every way out: an interrupt or error kills at once; a normal
  # end (or a timeout, already handled below) sweeps up what the command
  # left behind when cleanup_tree is on.
  done <- FALSE
  on.exit(
    for (q in procs) stop_proc(q, if (done) grace else 0, cleanup_tree),
    add = TRUE
  )
  t0 <- Sys.time()
  if (!is.null(input) && is.character(input))
    input <- charToRaw(enc2utf8(paste(input, collapse = "")))
  # After the command exits, its output pipes may still be held open by
  # something it started. Read on for at most `grace` seconds; then, with
  # cleanup_tree, stop the holders, which closes the pipes, and collect
  # what they wrote. Without it, return what was read (Go's WaitDelay).
  res <- .Call(zp_communicate, ptr_of(last), input, ms(timeout), ms(grace))
  timed_out <- res$timed_out
  held <- res$lingered
  out <- list(res$stdout); err <- list(res$stderr)
  if (timed_out || held) {
    if (timed_out || cleanup_tree) for (q in procs) stop_proc(q, grace, cleanup_tree)
    more <- .Call(zp_communicate, ptr_of(last), NULL, 5000, 500)
    out[[2]] <- more$stdout; err[[2]] <- more$stderr
    held <- more$lingered
  }
  for (q in procs) {
    left <- if (timed_out || !is.finite(timeout)) Inf
            else max(0.1, timeout - as.double(Sys.time() - t0, units = "secs"))
    if (!proc_wait(q, left)) { stop_proc(q, grace, cleanup_tree); timed_out <- TRUE }
  }
  done <- TRUE
  early <- lapply(errfiles, function(f) readBin(f, "raw", file.size(f)))
  st <- lapply(procs, proc_status)
  result <- structure(list(
    command = last$command,
    commands = lapply(procs, `[[`, "command"),
    status = vapply(st, `[[`, 1L, "exit_code"),
    signal = vapply(st, `[[`, 1L, "signal"),
    stdout = decode(do.call(c, out), text),
    stderr = decode(do.call(c, c(early, err)), text),
    timed_out = timed_out,
    pipes_held = held,
    elapsed = as.double(Sys.time() - t0, units = "secs")
  ), class = "zuproc_result")
  if (check) check_result(result)
  result
}

# Stop a run's process: the whole tree when cleanup_tree, else its group.
# After a normal exit this only finds leftovers, and costs one /proc scan.
stop_proc <- function(p, grace, cleanup_tree) {
  if (cleanup_tree) proc_kill_tree(p, grace) else kill_group(p, grace)
}

kill_group <- function(p, grace) {
  meta <- .Call(zp_meta, ptr_of(p))
  pgid <- meta[[4]]
  if (pgid > 0 && grace > 0) .Call(zp_killpg, as.integer(pgid), 15L)
  proc_kill(p, grace = grace)
  if (pgid > 0) .Call(zp_killpg, as.integer(pgid), 9L)
  invisible()
}

check_result <- function(r) {
  cmd <- paste(r$command, collapse = " ")
  tail_err <- function() {
    e <- if (is.character(r$stderr)) r$stderr else rawToChar(r$stderr)
    if (nzchar(e)) paste0("\nstderr:\n", substr(e, max(1, nchar(e) - 1000), nchar(e))) else ""
  }
  if (r$timed_out) {
    stop(structure(class = c("zuproc_timeout", "zuproc_error", "error", "condition"),
      list(message = sprintf("'%s' timed out after %.1fs%s", cmd, r$elapsed, tail_err()),
           call = NULL, result = r)))
  }
  bad <- which(is.na(r$status) | r$status != 0L)
  if (length(bad)) {
    i <- bad[[1]]
    why <- if (!is.na(r$signal[[i]])) sprintf("was killed by signal %d", r$signal[[i]])
           else sprintf("exited with status %d", r$status[[i]])
    stage <- ""
    if (length(r$status) > 1L) {
      cmd <- paste(r$commands[[i]], collapse = " ")
      stage <- sprintf(" (stage %d of %d)", i, length(r$status))
    }
    stop(structure(class = c("zuproc_status", "zuproc_error", "error", "condition"),
      list(message = sprintf("'%s'%s %s%s", cmd, stage, why, tail_err()),
           call = NULL, result = r)))
  }
}

#' @export
print.zuproc_result <- function(x, ...) {
  st <- ifelse(is.na(x$status) & !is.na(x$signal), paste0("SIG", x$signal), x$status)
  cat(sprintf("<zuproc_result> %s\n  status %s%s, %.3fs\n",
              paste(x$command, collapse = " "),
              paste(st, collapse = " | "),
              if (x$timed_out) ", timed out" else "", x$elapsed))
  show <- function(lab, s) {
    if (is.character(s) && nzchar(s)) {
      lines <- strsplit(s, "\n", fixed = TRUE)[[1]]
      cat("  ", lab, ": ", paste(utils::head(lines, 5), collapse = "\n          "),
          if (length(lines) > 5) "\n          ..." else "", "\n", sep = "")
    }
  }
  show("stdout", x$stdout); show("stderr", x$stderr)
  invisible(x)
}
