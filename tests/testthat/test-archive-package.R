test_that("the shared object is loaded with the namespace", {
  # R's own table of loaded DLLs is the oracle: useDynLib() in NAMESPACE
  # loads src/ when the namespace loads, or nothing compiled is reachable.
  expect_true("zuarchive" %in% names(getLoadedDLLs()))
})

test_that("native symbols are reached only through registration", {
  # R_init_zuarchive() calls R_useDynamicSymbols(dll, FALSE); R records
  # that in the DLL's entry.
  dll <- getLoadedDLLs()[["zuarchive"]]
  expect_false(dll[["dynamicLookup"]])
})
