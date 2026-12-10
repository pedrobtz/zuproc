# The scenarios of zufuzz issue #73: whatever a command starts must not
# outlive the run, even when it leaves the command's process group.

test_that("a timeout kills a grandchild in a session of its own", {
  f <- tempfile()
  r <- run("sh", c("-c", sprintf("setsid sleep 300 & echo $! > %s; sleep 300", f)),
           timeout = 0.5, grace = 0.5, check = FALSE)
  expect_true(r$timed_out)
  pid <- read_pid(f)
  expect_true(wait_gone(pid))
})

test_that("a normal exit sweeps up a daemon re-parented to init", {
  f <- tempfile()
  # double fork: the grandchild's parent exits at once, so only the
  # environment marker can still find it
  r <- run("sh", c("-c", sprintf("(setsid sleep 300 & echo $! > %s) ; exit 0", f)))
  expect_identical(r$status, 0L)
  pid <- read_pid(f)
  expect_true(wait_gone(pid))
})

test_that("cleanup_tree = FALSE leaves descendants alone", {
  f <- tempfile()
  r <- run("sh", c("-c", sprintf("(setsid sleep 300 & echo $! > %s) ; exit 0", f)),
           cleanup_tree = FALSE)
  pid <- read_pid(f)
  on.exit(tools::pskill(pid, tools::SIGKILL))
  Sys.sleep(0.2)
  expect_true(pid_running(pid))
})

test_that("an interrupted run leaves no child or grandchild", {
  skip_on_cran()
  dir <- tempfile(); dir.create(dir)
  gfile <- file.path(dir, "grandchild.pid")
  cfile <- file.path(dir, "child.pid")
  out <- file.path(dir, "result.txt")
  code <- sprintf(paste(
    "lib <- %s; .libPaths(c(lib, .libPaths()))",
    "res <- tryCatch(zuproc::run('sh', c('-c', %s)),",
    "  interrupt = function(e) 'interrupted')",
    "writeLines(as.character(res), %s)", sep = "\n"),
    deparse(dirname(system.file(package = "zuproc"))),
    deparse(sprintf("echo $$ > %s; setsid sleep 300 & echo $! > %s; sleep 300",
                    cfile, gfile)),
    deparse(out))
  launcher <- spawn(file.path(R.home("bin"), "Rscript"), c("--vanilla", "-e", code))
  gpid <- read_pid(gfile, 30)
  cpid <- read_pid(cfile, 5)
  on.exit(tools::pskill(c(gpid, cpid), tools::SIGKILL))
  Sys.sleep(0.3)
  proc_signal(launcher, "INT")      # Ctrl-C, as the terminal would send it
  expect_true(proc_wait(launcher, 30))
  expect_identical(readLines(out), "interrupted")
  expect_true(wait_gone(cpid))
  expect_true(wait_gone(gpid))
})

test_that("proc_kill_tree reaches every generation and reports them", {
  p <- spawn("sh", c("-c", "sh -c 'setsid sleep 300 & sleep 300' & sleep 300"),
             mark_tree = TRUE)
  Sys.sleep(0.3)
  kids <- proc_children(p, recursive = TRUE)
  expect_gte(length(kids), 3L)
  pids <- proc_kill_tree(p, grace = 0.5)
  expect_true(all(vapply(kids, proc_pid, 1L) %in% pids))
  for (k in kids) expect_true(proc_wait(k, 2))
  expect_false(proc_alive(p))
})
