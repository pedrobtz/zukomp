# archive_limits(): the values and ranges of design section 6, refused at
# each boundary, and the values C receives (read back from the handle's C
# struct, not from the R list).

test_that("the defaults are those design section 6 records", {
  expect_identical(
    unclass(archive_limits()),
    list(
      max_entries = 1e6, max_member = 2^30, max_total = 2^32,
      max_ratio = 1000, max_name = 4096
    )
  )
  expect_s3_class(archive_limits(), "zuarchive_limits")
})

test_that("every limit refuses NA, NaN, zero-length, wrong type and length", {
  bad <- list(
    NA, NA_real_, NA_integer_, NaN, numeric(), integer(), NULL, "1", TRUE,
    list(1), c(1, 2), as.complex(1), factor(1), matrix(1)
  )
  for (arg in names(limit_args())) {
    for (value in bad) {
      args <- setNames(list(value), arg)
      if (is.null(value)) args <- setNames(list(NULL), arg)
      err <- expect_error(do.call(archive_limits, args), class = "zuarchive_error_limit")
      expect_identical(err$limit, arg)
      expect_s3_class(err, "zuarchive_error")
    }
  }
})

test_that("every limit refuses Inf, -Inf, negatives and zero", {
  for (arg in names(limit_args())) {
    for (value in list(Inf, -Inf, -1, -1L, 0, 0L)) {
      expect_error(do.call(archive_limits, setNames(list(value), arg)),
        class = "zuarchive_error_limit"
      )
    }
  }
})

test_that("every limit straddles its lower bound: 1 - eps, 1, 1 + step", {
  for (arg in names(limit_args())) {
    spec <- limit_args()[[arg]]
    below <- if (spec$whole) 0 else 1 - 2^-30
    above <- if (spec$whole) 2 else 1 + 2^-30
    expect_error(do.call(archive_limits, setNames(list(below), arg)),
      class = "zuarchive_error_limit"
    )
    expect_identical(do.call(archive_limits, setNames(list(1), arg))[[arg]], 1)
    expect_identical(do.call(archive_limits, setNames(list(above), arg))[[arg]], above)
  }
})

test_that("every limit straddles its upper bound: limit - 1, limit, limit + 1", {
  for (arg in names(limit_args())) {
    upper <- limit_args()[[arg]]$upper
    # Past 2^53 a double steps by 2, so 2^53 + 1 is 2^53 itself; the first
    # value above it is 2^53 + 2.
    step <- if (upper == 2^53) 2 else 1
    under <- do.call(archive_limits, setNames(list(upper - 1), arg))
    at <- do.call(archive_limits, setNames(list(upper), arg))
    expect_identical(under[[arg]], upper - 1)
    expect_identical(at[[arg]], upper)
    expect_error(do.call(archive_limits, setNames(list(upper + step), arg)),
      class = "zuarchive_error_limit"
    )
    # And C holds exactly what was given.
    expect_identical(limits_in_c(under)[[arg]], upper - 1)
    expect_identical(limits_in_c(at)[[arg]], upper)
  }
})

test_that("byte limits past .Machine$integer.max arrive in C unchanged", {
  big <- .Machine$integer.max + 1
  l <- archive_limits(max_member = big, max_total = big)
  expect_identical(limits_in_c(l)[["max_member"]], big)
  expect_identical(limits_in_c(l)[["max_total"]], big)
})

test_that("count limits refuse .Machine$integer.max + 1", {
  for (arg in c("max_entries", "max_ratio", "max_name")) {
    expect_error(
      do.call(archive_limits, setNames(list(.Machine$integer.max + 1), arg)),
      class = "zuarchive_error_limit"
    )
  }
})

test_that("whole-number limits refuse fractions; max_ratio accepts them", {
  for (arg in setdiff(names(limit_args()), "max_ratio")) {
    expect_error(do.call(archive_limits, setNames(list(1.5), arg)),
      class = "zuarchive_error_limit"
    )
  }
  expect_identical(archive_limits(max_ratio = 1.5)$max_ratio, 1.5)
  expect_identical(limits_in_c(archive_limits(max_ratio = 1.5))[["max_ratio"]], 1.5)
})

test_that("integer input is accepted and held as a double", {
  l <- archive_limits(max_entries = 5L, max_name = 7L)
  expect_identical(l$max_entries, 5)
  expect_identical(l$max_name, 7)
})

test_that("every default arrives in C as given", {
  expect_identical(as.list(limits_in_c(archive_limits())), unclass(archive_limits()))
})

test_that("the limits arrive the same in a hostile session", {
  withr::local_options(OutDec = ",", scipen = -5, digits = 3)
  withr::local_locale(c(LC_NUMERIC = "C"))
  l <- archive_limits(max_member = 123456789, max_ratio = 12.345678)
  expect_identical(limits_in_c(l)[["max_member"]], 123456789)
  expect_identical(limits_in_c(l)[["max_ratio"]], 12.345678)
  # The refusal still names the bound in plain digits.
  err <- expect_error(archive_limits(max_member = 2^54), class = "zuarchive_error_limit")
  expect_match(conditionMessage(err), "9007199254740992", fixed = TRUE)
})

test_that("limits print one per line, every digit shown in a hostile session", {
  expect_output(print(archive_limits()), "max_total +4294967296")
  withr::local_options(OutDec = ",", scipen = -5, digits = 3)
  expect_output(print(archive_limits(max_member = 123456789)), "max_member +123456789\n")
  expect_output(print(archive_limits(max_ratio = 12.345678)), "max_ratio +12,345678\n")
})
