test_that("run captures stdout, stderr and status", {
  r <- run("sh", c("-c", "printf out; printf err >&2; exit 3"), check = FALSE)
  expect_identical(r$stdout, "out")
  expect_identical(r$stderr, "err")
  expect_identical(r$status, 3L)
  expect_false(r$timed_out)
})

test_that("check = TRUE raises a classed error carrying the result", {
  e <- tryCatch(run("sh", c("-c", "echo boom >&2; exit 2")), error = identity)
  expect_s3_class(e, "zuproc_status")
  expect_identical(e$result$status, 2L)
  expect_match(conditionMessage(e), "boom")
})

test_that("input reaches stdin, including more than a pipe buffer", {
  big <- strrep("x", 3e6)
  expect_identical(run("wc", "-c", input = big)$stdout, "3000000\n")
  expect_identical(run("cat", input = "a\nb\n")$stdout, "a\nb\n")
})

test_that("large output on both streams does not deadlock", {
  r <- run("sh", c("-c", "seq 1 200000; seq 1 200000 >&2"))
  expect_identical(r$stdout, r$stderr)
  expect_identical(length(strsplit(r$stdout, "\n")[[1]]), 200000L)
})

test_that("timeout sends TERM, then KILL after the grace period", {
  r <- run("sleep", "10", timeout = 0.2, check = FALSE)
  expect_true(r$timed_out)
  expect_identical(r$signal, 15L)
  expect_lt(r$elapsed, 2)
  r <- run("sh", c("-c", "trap '' TERM; sleep 10"), timeout = 0.2, grace = 0.2,
           check = FALSE)
  expect_identical(r$signal, 9L)
  expect_s3_class(tryCatch(run("sleep", "5", timeout = 0.1), error = identity),
                  "zuproc_timeout")
})

test_that("raw output, env, wd and stream merging", {
  expect_identical(run("printf", "\\001\\002", text = FALSE)$stdout, as.raw(1:2))
  expect_identical(run("sh", c("-c", "echo $ZP_X"), env = c(ZP_X = "1"))$stdout, "1\n")
  expect_identical(run("sh", c("-c", "echo ${HOME:-unset}"), clear_env = TRUE)$stdout, "unset\n")
  d <- normalizePath(tempdir())
  expect_identical(run("pwd", wd = d)$stdout, paste0(d, "\n"))
  expect_identical(run("sh", c("-c", "echo 1; echo 2 >&2"), stderr = "stdout")$stdout, "1\n2\n")
})

test_that("start failures name the step that failed", {
  expect_error(run("no-such-command-zuproc"), "not found")
  expect_error(run("true", wd = "/no/such/dir"), "changing directory")
  expect_s3_class(tryCatch(run("true", wd = "/no/such"), error = identity),
                  "zuproc_start")
})

test_that("which_cmd refuses relative PATH entries", {
  d <- tempfile(); dir.create(d)
  f <- file.path(d, "zuproc-dot-test"); writeLines("#!/bin/sh", f); Sys.chmod(f, "755")
  old <- setwd(d); on.exit(setwd(old))
  withr_path <- Sys.getenv("PATH"); on.exit(Sys.setenv(PATH = withr_path), add = TRUE)
  Sys.setenv(PATH = paste(".", withr_path, sep = ":"))
  expect_error(which_cmd("zuproc-dot-test"), "relative PATH entry")
  expect_identical(which_cmd("./zuproc-dot-test"), "./zuproc-dot-test")
})

test_that("pipelines connect stages fd to fd and fail like pipefail", {
  r <- pipeline(c("printf", "b\\na\\nc\\n"), c("sort"), c("tr", "a-z", "A-Z"))
  expect_identical(r$stdout, "A\nB\nC\n")
  expect_identical(r$status, c(0L, 0L, 0L))
  expect_identical(pipeline(c("cat"), c("wc", "-l"), input = "1\n2\n")$stdout, "2\n")
  e <- tryCatch(pipeline(c("false"), c("cat")), error = identity)
  expect_match(conditionMessage(e), "stage 1 of 2")
})
