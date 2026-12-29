test_that("the shared object is loaded with the namespace", {
  # R's own table of loaded DLLs is the oracle: useDynLib() in NAMESPACE
  # loads src/ when the namespace loads, or nothing compiled is reachable.
  expect_true("zukomp" %in% names(getLoadedDLLs()))
})

test_that("native symbols are reached only through registration", {
  # R_init_zukomp() calls R_useDynamicSymbols(dll, FALSE); R records
  # that in the DLL's entry.
  dll <- getLoadedDLLs()[["zukomp"]]
  expect_false(dll[["dynamicLookup"]])
})

test_that("the archive layer's entry points are registered beside zukomp's, each name once", {
  # One shared object and one R_init_zukomp since #208: init.c's table holds
  # zukomp's zukomp_* entry points and the archive layer's C_zuarchive_*,
  # the twenty zuarchive registered. R's own table of the DLL's routines is
  # the oracle; a name registered twice would leave one entry unreachable.
  calls <- names(getDLLRegisteredRoutines("zukomp")$.Call)
  expect_identical(anyDuplicated(calls), 0L)
  expect_true(all(grepl("^(zukomp_|C_zuarchive_)", calls)), info = paste(calls, collapse = " "))
  expect_identical(sum(startsWith(calls, "C_zuarchive_")), 20L)
})
