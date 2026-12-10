# TRUE while `pid` exists and is not a zombie.
pid_running <- function(pid) {
  st <- tryCatch(suppressWarnings(readLines(sprintf("/proc/%d/stat", pid))),
                 error = function(e) "")
  length(st) == 1L && grepl(") [RSDT] ", st)
}

wait_gone <- function(pid, secs = 5) {
  deadline <- Sys.time() + secs
  while (pid_running(pid) && Sys.time() < deadline) Sys.sleep(0.05)
  !pid_running(pid)
}

read_pid <- function(file, secs = 5) {
  deadline <- Sys.time() + secs
  while ((!file.exists(file) || !length(readLines(file, warn = FALSE))) &&
         Sys.time() < deadline) Sys.sleep(0.05)
  as.integer(readLines(file, warn = FALSE)[[1]])
}
