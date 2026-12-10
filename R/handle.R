ptr_of <- function(p) {
  if (!inherits(p, "zuproc_proc")) stop("not a zuproc process handle", call. = FALSE)
  p$ptr
}

ms <- function(timeout) {
  if (is.null(timeout) || is.infinite(timeout)) -1 else as.double(timeout) * 1000
}

#' Operations on a process handle
#'
#' Timeouts are in seconds; `Inf` waits forever. Every wait can be
#' interrupted with Ctrl-C.
#' @param p A process handle from [spawn()] or [proc()].
#' @name proc_ops
NULL

#' @rdname proc_ops
#' @export
proc_pid <- function(p) .Call(zp_pid, ptr_of(p))

#' @rdname proc_ops
#' @param timeout Seconds to wait.
#' @return `proc_wait()`: `TRUE` if the process exited, `FALSE` on timeout.
#' @export
proc_wait <- function(p, timeout = Inf) .Call(zp_wait, ptr_of(p), ms(timeout))

#' @rdname proc_ops
#' @export
proc_alive <- function(p) proc_status(p)$running

#' @rdname proc_ops
#' @return `proc_status()`: a list with `running`, `exit_code`, `signal`,
#'   `lost` (someone else reaped the child) and `elapsed` seconds.
#' @export
proc_status <- function(p) .Call(zp_status, ptr_of(p))

#' @rdname proc_ops
#' @param signal Signal name (`"TERM"`, `"INT"`, ...) or number.
#' @export
proc_signal <- function(p, signal = "TERM") {
  .Call(zp_signal, ptr_of(p), signal_number(signal))
}

#' @rdname proc_ops
#' @param grace Seconds between the polite signal and `SIGKILL` (Go's
#'   `Cmd.WaitDelay`). `0` sends `SIGKILL` at once.
#' @return `proc_kill()`: `TRUE` if the process was running.
#' @export
proc_kill <- function(p, grace = 2, signal = "TERM") {
  if (!proc_alive(p)) return(invisible(FALSE))
  if (grace > 0) {
    proc_signal(p, signal)
    if (proc_wait(p, grace)) return(invisible(TRUE))
  }
  proc_signal(p, "KILL")
  if (isTRUE(.Call(zp_meta, ptr_of(p))[[3]] == 1)) proc_wait(p, 5)
  invisible(TRUE)
}

#' @rdname proc_ops
#' @export
proc_close_stdin <- function(p) invisible(.Call(zp_close_stdin, ptr_of(p)))

decode <- function(bytes, text) {
  if (!text) return(bytes)
  if (!length(bytes)) return("")
  s <- rawToChar(bytes)
  Encoding(s) <- "UTF-8"
  s
}

#' @rdname proc_ops
#' @param stream `"stdout"` or `"stderr"`.
#' @param text Return a string (`TRUE`) or raw bytes.
#' @return `proc_read()`: what is available now (waiting up to `timeout`
#'   for the first bytes), with attribute `eof`.
#' @export
proc_read <- function(p, stream = c("stdout", "stderr"), timeout = 0,
                      text = TRUE) {
  stream <- match.arg(stream)
  r <- .Call(zp_read, ptr_of(p), if (stream == "stdout") 1L else 2L, ms(timeout))
  eof <- attr(r, "eof")
  out <- decode(r, text)
  attr(out, "eof") <- eof
  out
}

#' @rdname proc_ops
#' @return `proc_read_all()`: everything until end of stream.
#' @export
proc_read_all <- function(p, stream = c("stdout", "stderr"), text = TRUE) {
  stream <- match.arg(stream)
  chunks <- list()
  repeat {
    r <- proc_read(p, stream, timeout = Inf, text = FALSE)
    chunks[[length(chunks) + 1L]] <- r
    if (isTRUE(attr(r, "eof"))) break
  }
  decode(do.call(c, lapply(chunks, as.raw)), text)
}

#' @rdname proc_ops
#' @param data Character string or raw vector.
#' @return `proc_write()`: number of bytes accepted without blocking.
#' @export
proc_write <- function(p, data) {
  if (is.character(data)) data <- charToRaw(enc2utf8(paste(data, collapse = "")))
  .Call(zp_write, ptr_of(p), data)
}

#' Wait for activity on several processes at once
#'
#' One `poll(2)` over the stdout and stderr pipes and the pidfds of every
#' handle. Returns as soon as anything is ready, or at the timeout.
#' @param procs A process handle or a list of them.
#' @param timeout Seconds.
#' @return A data frame with one row per handle and logical columns
#'   `stdout`, `stderr` (`NA` when there is no pipe) and `exited`.
#' @export
proc_poll <- function(procs, timeout = Inf) {
  if (inherits(procs, "zuproc_proc")) procs <- list(procs)
  m <- .Call(zp_poll, lapply(procs, ptr_of), ms(timeout))
  data.frame(pid = vapply(procs, proc_pid, 1L), stdout = m[, 1] == 1L,
             stderr = m[, 2] == 1L, exited = m[, 3] == 1L)
}
