# A Compound File writer for the tests ([MS-CFB] v20240423), after
# zuxlsx's helper-cfb.R (pedrobtz/zuxlsx@ffcb83d, MIT, same maintainer),
# extended to nested storages, names outside ASCII and modified times.
# Streams under 4096 bytes go in the mini stream, version 4's 4096-byte
# sectors are available, and a FAT too large for the header's 109 DIFAT
# entries continues into DIFAT sectors. Each storage's children are a
# balanced binary tree in [MS-CFB] 2.6.4's order (all black: no reader
# checks the colours).
#
# It builds the containers the reader is tested on, each shaped for one
# assertion, and tools/zuar/fixtures/make-fixtures.R writes the committed ones
# with it. Its output is checked by Python's olefile, the reference reader
# (test-cfb.R), never only by zuarchive.

# A storage with no streams, or one whose modified time is given.
cfb_storage <- function(mtime = NULL) {
  structure(list(mtime = mtime), class = "cfb_storage")
}

cfb_u16 <- function(x) as.raw(c(x %% 256, (x %/% 256) %% 256))

cfb_u32 <- function(x) {
  x <- as.numeric(x)
  as.raw(c(
    x %% 256,
    (x %/% 256) %% 256,
    (x %/% 65536) %% 256,
    (x %/% 16777216) %% 256
  ))
}

cfb_u32s <- function(xs) unlist(lapply(xs, cfb_u32), use.names = FALSE)

# A name as UTF-16LE code units' bytes, surrogate pairs included.
cfb_utf16 <- function(name) {
  cps <- utf8ToInt(name)
  units <- unlist(lapply(cps, function(cp) {
    if (cp < 0x10000) {
      return(cp)
    }
    cp <- cp - 0x10000
    c(0xD800 + cp %/% 1024, 0xDC00 + cp %% 1024)
  }))
  as.raw(as.vector(rbind(units %% 256, units %/% 256)))
}

# [MS-MTYP]/[MS-DTYP] FILETIME of a POSIXct of whole seconds: exact in a
# double (a multiple of 10^7 near 1.3e17 is a multiple of the ulp, 16).
cfb_filetime <- function(t) {
  if (is.null(t)) {
    return(raw(8))
  }
  ft <- (as.numeric(t) + 11644473600) * 1e7
  hi <- floor(ft / 2^32)
  c(cfb_u32(ft - hi * 2^32), cfb_u32(hi))
}

# 2.6.4: shorter names first, then by upper-cased code unit.
cfb_order <- function(names) {
  units <- lapply(names, function(n) {
    b <- cfb_utf16(n)
    u <- as.integer(b[c(TRUE, FALSE)]) + 256L * as.integer(b[c(FALSE, TRUE)])
    ifelse(u >= 97L & u <= 122L, u - 32L, u)
  })
  key <- vapply(units, function(u) {
    paste(sprintf("%04x", c(length(u), u)), collapse = "")
  }, "")
  order(key)
}

# `entries`: a named list, the names paths below the root ("a/b/s"), each
# a raw vector (a stream) or cfb_storage(). Storages on the way are made.
cfb_build <- function(entries, version = 3L, root_name = "Root Entry",
                      root_mtime = NULL) {
  ss <- if (version == 3L) 512L else 4096L
  per <- ss %/% 4L
  ENDOFCHAIN <- 0xFFFFFFFE
  FREESECT <- 0xFFFFFFFF
  NOSTREAM <- 0xFFFFFFFF
  pad <- function(bytes, to) c(bytes, raw((-length(bytes)) %% to))

  # The tree: node 1 is the root (id 0), the rest in the order made.
  nodes <- list(list(
    name = root_name, parent = 0L, type = 5L, data = NULL,
    mtime = root_mtime, path = ""
  ))
  find <- function(path) {
    which(vapply(nodes, function(n) identical(n$path, path), NA))
  }
  for (p in names(entries)) {
    parts <- strsplit(p, "/", fixed = TRUE)[[1]]
    parent <- 1L
    for (k in seq_along(parts)) {
      path <- paste(parts[seq_len(k)], collapse = "/")
      at <- find(path)
      last <- k == length(parts)
      if (length(at) == 0L) {
        stream <- last && !inherits(entries[[p]], "cfb_storage")
        nodes[[length(nodes) + 1L]] <- list(
          name = parts[k], parent = parent,
          type = if (stream) 2L else 1L,
          data = if (stream) entries[[p]] else NULL,
          mtime = if (last && !stream) entries[[p]]$mtime else NULL,
          path = path
        )
        at <- length(nodes)
      }
      parent <- at
    }
  }
  n <- length(nodes)
  sizes <- vapply(nodes, function(x) as.numeric(length(x$data)), 0)
  streams <- vapply(nodes, function(x) x$type == 2L, NA)
  small <- streams & sizes > 0 & sizes < 4096

  # The mini stream and its mini-FAT.
  mini <- raw(0)
  minifat <- numeric(0)
  start <- rep(ENDOFCHAIN, n)
  for (i in which(small)) {
    k <- ceiling(sizes[i] / 64)
    first <- length(mini) / 64
    start[i] <- first
    minifat <- c(
      minifat,
      if (k > 1) first + seq_len(k - 1) else numeric(0),
      ENDOFCHAIN
    )
    mini <- c(mini, pad(nodes[[i]]$data, 64))
  }

  # Regular-sector payloads, in the order they are laid out.
  payloads <- list(
    mini = mini,
    minifat = if (length(minifat)) pad(cfb_u32s(minifat), ss) else raw(0),
    dir = raw(ceiling(n * 128 / ss) * ss)
  )
  big <- which(streams & sizes >= 4096)
  for (i in big) payloads[[paste0("s", i)]] <- nodes[[i]]$data
  n_of <- vapply(payloads, function(p) ceiling(length(p) / ss), 0)

  # Enough FAT for every sector, its own and the DIFAT's included.
  data_n <- sum(n_of)
  n_fat <- 1
  repeat {
    n_difat <- if (n_fat > 109) ceiling((n_fat - 109) / (per - 1)) else 0
    if (n_fat * per >= data_n + n_fat + n_difat) break
    n_fat <- n_fat + 1
  }
  fat_secs <- seq_len(n_fat) - 1
  difat_secs <- n_fat + seq_len(n_difat) - 1
  first <- n_fat + n_difat + c(0, cumsum(n_of))[seq_along(n_of)]
  names(first) <- names(payloads)
  fat <- rep(FREESECT, n_fat * per)
  fat[fat_secs + 1] <- 0xFFFFFFFD # FATSECT
  fat[difat_secs + 1] <- 0xFFFFFFFC # DIFSECT
  for (nm in names(payloads)) {
    if (n_of[[nm]] == 0) next
    secs <- first[[nm]] + seq_len(n_of[[nm]]) - 1
    fat[secs + 1] <- c(secs[-1], ENDOFCHAIN)
  }
  chain_start <- function(nm) if (n_of[[nm]] > 0) first[[nm]] else ENDOFCHAIN
  for (i in big) start[i] <- chain_start(paste0("s", i))
  start[1] <- chain_start("mini")
  sizes[1] <- length(mini)

  # Each storage's children as a balanced tree: left, right, child ids.
  left <- right <- child <- rep(NOSTREAM, n)
  balance <- function(ids) {
    if (length(ids) == 0L) {
      return(NOSTREAM)
    }
    mid <- (length(ids) + 1L) %/% 2L
    root <- ids[mid]
    left[root] <<- balance(ids[seq_len(mid - 1L)])
    right[root] <<- balance(ids[-seq_len(mid)])
    root - 1L
  }
  for (s in seq_len(n)) {
    kids <- which(vapply(nodes, function(x) x$parent == s, NA))
    if (length(kids)) {
      kids <- kids[cfb_order(vapply(nodes[kids], `[[`, "", "name"))]
      child[s] <- balance(kids)
    }
  }

  entry <- function(i) {
    x <- nodes[[i]]
    name <- c(cfb_utf16(x$name), raw(2))
    size <- sizes[i]
    hi <- floor(size / 2^32)
    c(
      name, raw(64 - length(name)), cfb_u16(length(name)),
      as.raw(x$type), as.raw(1), cfb_u32(left[i]), cfb_u32(right[i]),
      cfb_u32(child[i]), raw(16), cfb_u32(0), raw(8),
      cfb_filetime(x$mtime), cfb_u32(start[i]),
      cfb_u32(size - hi * 2^32), cfb_u32(if (version == 3L) 0 else hi)
    )
  }
  dir <- unlist(lapply(seq_len(n), entry), use.names = FALSE)
  # Unused entries: empty, ids NOSTREAM.
  unused <- c(raw(64), raw(2), raw(2), cfb_u32s(rep(NOSTREAM, 3)), raw(48))
  while (length(dir) < length(payloads$dir)) dir <- c(dir, unused)
  payloads$dir <- dir

  difat <- c(fat_secs, rep(FREESECT, max(0, 109 - n_fat)))
  header <- c(
    as.raw(c(0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1)), raw(16),
    cfb_u16(0x3E), cfb_u16(version), cfb_u16(0xFFFE),
    cfb_u16(if (version == 3L) 9 else 12), cfb_u16(6), raw(6),
    cfb_u32(if (version == 3L) 0 else n_of[["dir"]]),
    cfb_u32(n_fat), cfb_u32(first[["dir"]]), cfb_u32(0), cfb_u32(4096),
    cfb_u32(chain_start("minifat")), cfb_u32(n_of[["minifat"]]),
    cfb_u32(if (n_difat) difat_secs[1] else ENDOFCHAIN), cfb_u32(n_difat),
    cfb_u32s(difat[1:109])
  )
  header <- c(header, raw(ss - length(header)))

  rest <- if (n_fat > 109) fat_secs[-(1:109)] else numeric(0)
  difat_bytes <- raw(0)
  for (k in seq_len(n_difat)) {
    take <- rest[seq_len(min(per - 1, length(rest)))]
    rest <- rest[-seq_along(take)]
    slots <- c(
      take, rep(FREESECT, per - 1 - length(take)),
      if (k < n_difat) difat_secs[k + 1] else ENDOFCHAIN
    )
    difat_bytes <- c(difat_bytes, cfb_u32s(slots))
  }

  body <- unlist(
    lapply(names(payloads), function(nm) pad(payloads[[nm]], ss)),
    use.names = FALSE
  )
  out <- c(header, cfb_u32s(fat), difat_bytes, body)
  stopifnot(length(out) == ss * (n_fat + n_difat + data_n + 1))
  out
}

# ---- reading what was built, for tests that damage one field ----------

cfb_le32 <- function(bytes, at) {
  sum(as.numeric(bytes[at + 1:4]) * c(1, 256, 65536, 16777216))
}

# Writes a little-endian 32-bit value at a 0-based offset.
cfb_put32 <- function(bytes, at, x) {
  bytes[at + 1:4] <- cfb_u32(x)
  bytes
}

cfb_sector_size <- function(bytes) {
  if (bytes[0x1F] == as.raw(12)) 4096 else 512
}

# 0-based offset of sector s.
cfb_sector_at <- function(bytes, s) (s + 1) * cfb_sector_size(bytes)

# 0-based offset of FAT entry s (the FAT's first sector holds entries
# 0 .. per - 1, which covers every file built here without a DIFAT).
cfb_fat_at <- function(bytes, s) {
  per <- cfb_sector_size(bytes) / 4
  fat <- cfb_le32(bytes, 0x4C + (s %/% per) * 4)
  cfb_sector_at(bytes, fat) + (s %% per) * 4
}

# 0-based offset of the directory entry with this name: the first whose
# UTF-16LE name field it is (names must be unique in the file for that to
# mean anything).
cfb_entry_at <- function(bytes, name) {
  needle <- c(cfb_utf16(name), raw(2))
  n <- length(needle)
  starts <- which(bytes == needle[1])
  starts <- starts[(starts - 1) %% 128 == 0]
  hit <- starts[vapply(starts, function(i) {
    i + n - 1 <= length(bytes) && identical(bytes[i:(i + n - 1)], needle) &&
      cfb_le32(bytes, i - 1 + 0x40) %% 65536 == n
  }, NA)]
  if (length(hit) == 0L) stop("no directory entry named ", name)
  hit[1] - 1
}

# Directory entry id of the entry at a 0-based offset.
cfb_entry_id <- function(bytes, at) {
  dir <- cfb_sector_at(bytes, cfb_le32(bytes, 0x30))
  (at - dir) / 128
}

# 0-based offset of mini-FAT entry m (its first sector).
cfb_minifat_at <- function(bytes, m) {
  cfb_sector_at(bytes, cfb_le32(bytes, 0x3C)) + m * 4
}
