# The AFL fork-server shape (bash: dash refuses descriptors above 9): the
# child reads control words on 198 and writes status words on 199, as in
# zufuzz's mock-afl fixture.

echo_server <- function() {
  # copies 4-byte words from 198 to 199 until 198 is closed
  spawn("bash", c("-c", "while w=$(head -c 4 <&198) && [ -n \"$w\" ]; do printf %s \"$w\" >&199; done"),
        extra_fds = c("198" = "read", "199" = "write"))
}

test_that("extra pipes land on the requested descriptor numbers", {
  p <- echo_server()
  expect_identical(proc_write(p, "ping", stream = 198), 4)
  got <- proc_read(p, 199, timeout = 5, n = 4)
  expect_identical(as.character(got), "ping")
  expect_identical(proc_write(p, as.raw(c(1, 2, 3, 4)), stream = "198"), 4)
  expect_identical(as.raw(proc_read(p, "199", timeout = 5, n = 4, text = FALSE)),
                   as.raw(1:4))
  proc_close(p, 198)                   # the child sees end of file and stops
  expect_true(proc_wait(p, 5))
  expect_identical(proc_status(p)$exit_code, 0L)
  last <- proc_read(p, 199, timeout = 1)
  expect_true(attr(last, "eof"))
})

test_that("poll watches an extra descriptor", {
  p <- echo_server()
  on.exit(proc_kill(p, grace = 0))
  r <- proc_poll(p, timeout = 0.1, streams = 199)
  expect_false(r[["199"]])
  proc_write(p, "abcd", stream = 198)
  r <- proc_poll(p, timeout = 5, streams = c("stdout", 199))
  expect_true(r[["199"]])
  expect_identical(as.character(proc_read(p, 199, n = 4)), "abcd")
})

test_that("only the requested descriptors reach the child", {
  p <- spawn("sh", c("-c", "ls /proc/self/fd"), extra_fds = c("7" = "write", "3" = "read"))
  out <- proc_read_all(p)
  fds <- sort(as.integer(strsplit(trimws(out), "\\s+")[[1]]))
  # 0-2, the two extras, and the fd ls itself uses to read the directory
  expect_true(all(c(0L, 1L, 2L, 3L, 7L) %in% fds))
  expect_lte(length(fds), 6L)
  proc_wait(p)
})

test_that("writing to a child that closed its end gives NA, not a signal", {
  p <- spawn("bash", c("-c", "exec 198<&-; sleep 0.2"), extra_fds = c("198" = "read"))
  Sys.sleep(0.1)
  expect_true(is.na(proc_write(p, "x", stream = 198)))
  proc_wait(p)
})

test_that("bad extra_fds specs are refused before anything starts", {
  expect_error(spawn("true", extra_fds = c("2" = "read")), "3 or more")
  expect_error(spawn("true", extra_fds = c("9" = "both")), "\"read\"")
  expect_error(spawn("true", extra_fds = c("9" = "read", "9" = "write")), "distinct")
  p <- spawn("true")
  expect_error(proc_read(p, 198), "no stream 198")
  expect_error(proc_write(p, "x", stream = "stdout"), "does not read")
  proc_wait(p)
})
