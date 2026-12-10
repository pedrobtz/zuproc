#' List processes
#'
#' The whole process table in one C pass over `/proc`, as a data frame.
#' `start_ticks` with `pid` identifies a process uniquely; pass both to
#' [proc()] to attach without a pid-reuse race.
#' @param user Also resolve `uid` to a user name.
#' @return A data frame: `pid`, `ppid`, `pgid`, `name`, `state`, `uid`,
#'   `threads`, `cpu_user`, `cpu_system` (seconds), `rss`, `vms` (bytes),
#'   `started` (POSIXct), `start_ticks`, and `user` when requested.
#' @export
procs <- function(user = TRUE) ps_frame(.Call(zp_ps, NULL), user)

ps_frame <- function(cols, user) {
  df <- as.data.frame(cols, stringsAsFactors = FALSE)
  df$started <- .POSIXct(df$started)
  if (user && nrow(df)) {
    u <- unique(df$uid)
    df$user <- .Call(zp_usernames, as.integer(u))[match(df$uid, u)]
  }
  df
}

#' Everything known about one process
#'
#' One read of `/proc/<pid>/stat` plus `cmdline`, `exe` and `cwd`.
#' @param p A process handle.
#' @return A list.
#' @export
proc_info <- function(p) {
  pid <- proc_pid(p)
  row <- ps_frame(.Call(zp_ps, pid), TRUE)
  if (!nrow(row)) stop("process ", pid, " has exited", call. = FALSE)
  meta <- .Call(zp_meta, ptr_of(p))
  if (row$start_ticks != meta[[2]]) stop("process ", pid, " has exited", call. = FALSE)
  info <- as.list(row)
  info$cmdline <- .Call(zp_cmdline, pid)
  info$exe <- .Call(zp_exe, pid)
  info$cwd <- .Call(zp_cwd, pid)
  info
}

descendants <- function(pid, table, recursive) {
  kids <- table$pid[table$ppid == pid]
  if (!recursive) return(kids)
  out <- integer()
  while (length(kids)) {
    out <- c(out, kids)
    kids <- table$pid[table$ppid %in% kids & !table$pid %in% out]
  }
  out
}

#' Children of a process
#' @param p A process handle.
#' @param recursive Include grandchildren and below.
#' @return A list of handles, each bound to its process by pidfd.
#' @export
proc_children <- function(p, recursive = FALSE) {
  table <- .Call(zp_ps, NULL)
  pids <- descendants(proc_pid(p), table, recursive)
  ticks <- table$start_ticks[match(pids, table$pid)]
  out <- Map(function(pid, t) tryCatch(proc(pid, t), error = function(e) NULL),
             pids, ticks)
  Filter(Negate(is.null), unname(out))
}

#' Kill a process and everything it started
#'
#' Signals the descendants found through the parent links (each through its
#' own pidfd) and, when the process was spawned with `group = TRUE`, its
#' whole process group, which also catches daemonised grandchildren that
#' were re-parented to init. Then waits `grace` seconds and repeats with
#' `SIGKILL`.
#' @param p A process handle.
#' @param grace Seconds between `SIGTERM` and `SIGKILL`.
#' @return Invisibly, the pids that were signalled.
#' @export
proc_kill_tree <- function(p, grace = 2) {
  kids <- proc_children(p, recursive = TRUE)
  meta <- .Call(zp_meta, ptr_of(p))
  pgid <- as.integer(meta[[4]])
  all <- c(list(p), kids)
  sig <- function(s) {
    if (pgid > 0) .Call(zp_killpg, pgid, s)
    for (q in all) .Call(zp_signal, ptr_of(q), s)
  }
  if (grace > 0) {
    sig(15L)
    deadline <- Sys.time() + grace
    for (q in all) {
      left <- as.double(deadline - Sys.time(), units = "secs")
      if (left <= 0) break
      proc_wait(q, left)
    }
  }
  sig(9L)
  if (meta[[3]] == 1) proc_wait(p, 5)
  invisible(vapply(all, proc_pid, 1L))
}

#' Resource limits that apply to a process
#'
#' Reads the process's cgroup and walks up its hierarchy, taking the
#' tightest limit at each level, so the answer is right inside containers
#' and Kubernetes pods, where the host's CPU and memory totals are not.
#' Supports cgroup v2 and the v1 `memory`, `cpu` and `pids` controllers.
#' @param p A process handle; defaults to this R session.
#' @return A list: `version`, `path`, `memory_max`, `memory_current`
#'   (bytes), `cpu_max` (cores, `Inf` when unlimited), `cpus_allowed`
#'   (affinity), `pids_max`.
#' @export
proc_cgroup <- function(p = proc_self()) {
  pid <- proc_pid(p)
  lines <- readLines(sprintf("/proc/%d/cgroup", pid), warn = FALSE)
  parts <- regmatches(lines, regexec("^([0-9]+):([^:]*):(.*)$", lines))
  parts <- do.call(rbind, lapply(parts, function(x) x[2:4]))
  mounts <- cgroup_mounts()

  rd <- function(f) {
    if (!file.exists(f)) return(NA_character_)
    x <- tryCatch(readLines(f, n = 1L, warn = FALSE), error = function(e) character())
    if (length(x)) x else NA_character_
  }
  num <- function(x, unlimited = "max") {
    if (is.na(x)) return(NA_real_)
    if (x == unlimited) return(Inf)
    v <- suppressWarnings(as.numeric(x))
    if (!is.na(v) && v >= 2^62) Inf else v
  }
  # tightest value of f(dir) from the cgroup's directory up to the mount root
  walk <- function(root, rel, f) {
    best <- NA_real_
    rel <- sub("/$", "", rel)
    repeat {
      d <- file.path(root, sub("^/", "", rel))
      v <- f(d)
      if (!is.na(v)) best <- if (is.na(best)) v else min(best, v)
      if (rel == "" || rel == "/") break
      rel <- dirname(rel)
      if (rel == ".") rel <- ""
    }
    best
  }
  locate <- function(controller) {
    if (is.null(controller)) {
      m <- mounts[mounts$type == "cgroup2", ]
      path <- parts[parts[, 1] == "0" & parts[, 2] == "", 3]
    } else {
      m <- mounts[mounts$type == "cgroup" &
                    vapply(strsplit(mounts$options, ","), function(o) controller %in% o, NA), ]
      path <- parts[vapply(strsplit(parts[, 2], ","), function(o) controller %in% o, NA), 3]
    }
    if (!nrow(m) || !length(path)) return(NULL)
    root <- m$root[[1]]
    rel <- if (root != "/" && startsWith(path[[1]], root)) substring(path[[1]], nchar(root) + 1L) else path[[1]]
    if (!dir.exists(file.path(m$mountpoint[[1]], sub("^/", "", rel)))) rel <- ""
    list(mount = m$mountpoint[[1]], rel = rel, path = path[[1]])
  }

  cpus <- expand_cpu_list(sub(".*:\\s*", "", grep("^Cpus_allowed_list",
    readLines(sprintf("/proc/%d/status", pid)), value = TRUE)))

  v2 <- locate(NULL)
  mem <- locate("memory")
  if (!is.null(v2) && file.exists(file.path(v2$mount, "cgroup.controllers")) &&
      (is.null(mem))) {
    cpu_f <- function(d) {
      x <- rd(file.path(d, "cpu.max"))
      if (is.na(x)) return(NA_real_)
      q <- strsplit(x, " ")[[1]]
      if (q[[1]] == "max") Inf else as.numeric(q[[1]]) / as.numeric(q[[2]])
    }
    return(list(
      version = 2L, path = v2$path,
      memory_max = walk(v2$mount, v2$rel, function(d) num(rd(file.path(d, "memory.max")))),
      memory_current = num(rd(file.path(v2$mount, sub("^/", "", v2$rel), "memory.current"))),
      cpu_max = min(walk(v2$mount, v2$rel, cpu_f), Inf, na.rm = TRUE),
      cpus_allowed = cpus,
      pids_max = walk(v2$mount, v2$rel, function(d) num(rd(file.path(d, "pids.max"))))
    ))
  }
  cpu <- locate("cpu"); pids <- locate("pids")
  cpu_f <- function(d) {
    q <- num(rd(file.path(d, "cpu.cfs_quota_us")), "-1")
    per <- num(rd(file.path(d, "cpu.cfs_period_us")))
    if (is.na(q) || is.na(per)) NA_real_ else if (is.infinite(q)) Inf else q / per
  }
  list(
    version = 1L, path = if (!is.null(mem)) mem$path else NA_character_,
    memory_max = if (is.null(mem)) NA_real_ else
      walk(mem$mount, mem$rel, function(d) num(rd(file.path(d, "memory.limit_in_bytes")))),
    memory_current = if (is.null(mem)) NA_real_ else
      num(rd(file.path(mem$mount, sub("^/", "", mem$rel), "memory.usage_in_bytes"))),
    cpu_max = if (is.null(cpu)) Inf else min(walk(cpu$mount, cpu$rel, cpu_f), Inf, na.rm = TRUE),
    cpus_allowed = cpus,
    pids_max = if (is.null(pids)) NA_real_ else
      walk(pids$mount, pids$rel, function(d) num(rd(file.path(d, "pids.max"))))
  )
}

expand_cpu_list <- function(s) {
  n <- 0L
  for (r in strsplit(s, ",")[[1]]) {
    b <- as.integer(strsplit(r, "-")[[1]])
    n <- n + if (length(b) == 2L) b[[2]] - b[[1]] + 1L else 1L
  }
  n
}

cgroup_mounts <- function() {
  x <- readLines("/proc/self/mountinfo", warn = FALSE)
  rows <- lapply(strsplit(x, " "), function(f) {
    sep <- match("-", f)
    data.frame(root = f[[4]], mountpoint = f[[5]], type = f[[sep + 1L]],
               options = f[[sep + 3L]])
  })
  m <- do.call(rbind, rows)
  m[m$type %in% c("cgroup", "cgroup2"), ]
}
