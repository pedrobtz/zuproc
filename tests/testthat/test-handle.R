test_that("spawn, poll, read and wait", {
  p <- spawn("sh", c("-c", "echo one; sleep 0.2; echo two"))
  expect_true(proc_alive(p))
  ready <- proc_poll(p, 2)
  expect_true(ready$stdout)
  expect_identical(proc_read_all(p), "one\ntwo\n")
  expect_true(proc_wait(p, 5))
  expect_identical(proc_status(p)$exit_code, 0L)
  expect_false(proc_alive(p))
})

test_that("proc_wait times out and proc_kill stops the process", {
  p <- spawn("sleep", "10")
  expect_false(proc_wait(p, 0.1))
  expect_true(proc_kill(p, grace = 1))
  expect_identical(proc_status(p)$signal, 15L)
  expect_false(proc_signal(p, "TERM"))   # already gone: a no-op
})

test_that("write and close stdin", {
  p <- spawn("cat", stdin = "pipe")
  expect_identical(proc_write(p, "hello\n"), 6)
  proc_close_stdin(p)
  expect_identical(proc_read_all(p), "hello\n")
  proc_wait(p)
})

test_that("poll watches many processes at once", {
  ps <- lapply(c(0.05, 5), function(s) spawn("sleep", as.character(s)))
  r <- proc_poll(ps, 3)
  expect_identical(r$exited, c(TRUE, FALSE))
  proc_kill(ps[[2]], grace = 0)
})

test_that("attach binds to a process by pid and start time", {
  child <- spawn("sleep", "10")
  p <- proc(proc_pid(child))
  expect_true(proc_alive(p))
  expect_true(is.na(proc_status(p)$exit_code))
  t <- procs(user = FALSE)
  ticks <- t$start_ticks[t$pid == proc_pid(child)]
  expect_error(proc(proc_pid(child), ticks + 1), "reused")
  proc_kill(child, grace = 0)
  expect_true(proc_wait(p, 2))
  expect_false(proc_alive(p))
  expect_error(proc_info(p), "exited")
})

test_that("inspection: procs, info, children, kill tree", {
  me <- proc_info(proc_self())
  expect_identical(me$pid, Sys.getpid())
  expect_true(me$rss > 0)
  expect_true(file.exists(me$exe))
  t <- procs()
  expect_true(Sys.getpid() %in% t$pid)
  expect_true(all(c("pid", "ppid", "name", "user", "start_ticks") %in% names(t)))

  p <- spawn("sh", c("-c", "sleep 30 & sleep 30 & wait"))
  Sys.sleep(0.2)
  kids <- proc_children(p)
  expect_length(kids, 2L)
  killed <- proc_kill_tree(p, grace = 1)
  expect_length(killed, 3L)
  for (k in kids) expect_true(proc_wait(k, 2))
  expect_false(proc_alive(p))
})

test_that("garbage collection kills and reaps owned children", {
  pid <- local({ p <- spawn("sleep", "30"); proc_pid(p) })
  gc(); gc()
  Sys.sleep(0.1)
  stat <- tryCatch(suppressWarnings(readLines(sprintf("/proc/%d/stat", pid))), error = function(e) "")
  expect_false(grepl(") [RS] ", stat))
})

test_that("cgroup limits are read", {
  cg <- proc_cgroup()
  expect_true(cg$version %in% 1:2)
  expect_true(is.numeric(cg$memory_max))
  expect_true(cg$cpus_allowed >= 1)
})

test_that("no SIGCHLD handler is installed and foreign children are untouched", {
  # A child started by base R is reaped by base R, not by zuproc.
  expect_identical(system2("sh", c("-c", shQuote("exit 7"))), 7L)
  p <- spawn("true"); proc_wait(p)
  expect_identical(system2("sh", c("-c", shQuote("exit 5"))), 5L)
  expect_identical(proc_status(p)$exit_code, 0L)
})
