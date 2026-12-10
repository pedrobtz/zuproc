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

# A stream is "stdin", "stdout", "stderr", or the child's descriptor
# number of an extra pipe (spawn(extra_fds =)). Returns the C index and
# the child fd number.
stream_ref <- function(p, stream) {
  if (length(stream) != 1L || is.na(stream)) stop("`stream` must be one value", call. = FALSE)
  target <- switch(as.character(stream), stdin = 0L, stdout = 1L, stderr = 2L,
                   suppressWarnings(as.integer(stream)))
  if (is.na(target)) stop("unknown stream: ", stream, call. = FALSE)
  tab <- .Call(zp_streams, ptr_of(p))
  idx <- match(target, tab[, 1L])
  if (is.na(idx)) stop("process has no stream ", stream, call. = FALSE)
  c(index = idx - 1L, target = target)
}

#' @rdname proc_ops
#' @param stream `"stdin"`, `"stdout"`, `"stderr"`, or the descriptor
#'   number of an extra pipe given to [spawn()] through `extra_fds`.
#' @export
proc_close <- function(p, stream = "stdin") {
  invisible(.Call(zp_close_stream, ptr_of(p), stream_ref(p, stream)[["index"]]))
}

#' @rdname proc_ops
#' @export
proc_close_stdin <- function(p) proc_close(p, "stdin")

decode <- function(bytes, text) {
  if (!text) return(bytes)
  if (!length(bytes)) return("")
  s <- rawToChar(bytes)
  Encoding(s) <- "UTF-8"
  s
}

#' @rdname proc_ops
#' @param text Return a string (`TRUE`) or raw bytes.
#' @param n Most bytes to return; `Inf` returns everything available.
#' @return `proc_read()`: what is available now (waiting up to `timeout`
#'   for the first bytes), with attribute `eof`, `TRUE` once the stream
#'   has ended and everything has been read.
#' @export
proc_read <- function(p, stream = "stdout", timeout = 0, text = TRUE,
                      n = Inf) {
  ref <- stream_ref(p, stream)
  r <- .Call(zp_read, ptr_of(p), ref[["index"]], ms(timeout),
             if (is.finite(n)) as.double(n) else -1)
  eof <- attr(r, "eof")
  out <- decode(r, text)
  attr(out, "eof") <- eof
  out
}

#' @rdname proc_ops
#' @return `proc_read_all()`: everything until end of stream.
#' @export
proc_read_all <- function(p, stream = "stdout", text = TRUE) {
  chunks <- list()
  repeat {
    r <- proc_read(p, stream, timeout = Inf, text = FALSE)
    chunks[[length(chunks) + 1L]] <- as.raw(r)
    if (isTRUE(attr(r, "eof"))) break
  }
  decode(do.call(c, chunks), text)
}

#' @rdname proc_ops
#' @param data Character string or raw vector.
#' @return `proc_write()`: number of bytes accepted without blocking, or
#'   `NA` if the child has closed its end.
#' @export
proc_write <- function(p, data, stream = "stdin") {
  if (is.character(data)) data <- charToRaw(enc2utf8(paste(data, collapse = "")))
  .Call(zp_write, ptr_of(p), stream_ref(p, stream)[["index"]], data)
}

#' Wait for activity on several processes at once
#'
#' One `poll(2)` over the chosen output streams and the pidfds of every
#' handle. Returns as soon as anything is ready, or at the timeout.
#' @param procs A process handle or a list of them.
#' @param timeout Seconds.
#' @param streams Streams the child writes to watch: `"stdout"`,
#'   `"stderr"`, or extra descriptor numbers.
#' @return A data frame with one row per handle, the pid, a logical
#'   column per stream (`TRUE` when data or end of stream is waiting, `NA`
#'   when the handle has no such pipe) and `exited`.
#' @export
proc_poll <- function(procs, timeout = Inf, streams = c("stdout", "stderr")) {
  if (inherits(procs, "zuproc_proc")) procs <- list(procs)
  targets <- vapply(as.character(streams), function(s)
    switch(s, stdout = 1L, stderr = 2L, as.integer(s)), 1L)
  m <- .Call(zp_poll, lapply(procs, ptr_of), targets, ms(timeout))
  out <- data.frame(pid = vapply(procs, proc_pid, 1L))
  for (j in seq_along(streams)) out[[as.character(streams[[j]])]] <- m[, j] == 1L
  out$exited <- m[, length(streams) + 1L] == 1L
  out
}
