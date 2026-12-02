# CLAUDE.md

<!-- markdownlint-disable-next-line MD013 -->
This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Shared conventions

<!-- r-skills: shared-rules -->

The portfolio's shared rules (`workflow`, `r-package`, `ci`, `native-code`,
`correctness`, `assurance`) come from the
[r-skills](https://github.com/pedrobtz/r-skills) plugin's `rules/`, loaded at
session start because of the marker above. Never copy them here. Where this
file and a shared rule disagree, this file wins for this package. Cloud
sessions do not load the plugin and run without them.

## What this is

The `zu*` family's container layer: it reads and writes ZIP and tar, and
reads Compound File Binary (OLE2), member by member, from a path or from
bytes in memory, treating every input as hostile and sanitising every member
path before it touches the file system. It sits one level above the byte
codecs in `zukomp` (`LinkingTo: zukomp` and its static `libzukomp.a`, no
`Imports`) and exposes a C API
and a static archive for packages such as `zuxlsx` that link it. It is not a
codec package, not libarchive (no RAR, 7z, ISO), not an Office reader, and
has no encrypted ZIP in 0.1.0.

The specification is [`.agents/design.md`](.agents/design.md), adopted from
RFC 0076. It outranks this file: `CLAUDE.md` orients, the design decides.

## Current state

Scaffolded 2026-12-02 with `create-pkg.sh`. Stage 1 (2026-12-02) added
the handle: `archive_open()`, `archive_format()`, `archive_limits()` and the
`zuarchive_error` conditions, with miniz linked from `libzukomp.a`. No
archive is read yet. The roadmap in
[`.agents/roadmap.md`](.agents/roadmap.md) takes it to v0.1.0.

## Versions and dependents

`v0.1.0` issue: created by `pkg-roadmap`. Sibling packages that will depend
on this one before CRAN does: `zuxlsx` (links `libzuarchive.a` for ZIP and
CFB, design §9 stage 7); later `anydoc`, `zufmi`, `zuxbrl`, `zak` and
`dastash`. `zukomp` stops shipping the miniz archive APIs only after `zuxlsx`
has moved on CRAN.

## Commands

The shared commands, plus:

```sh
R CMD INSTALL . && Rscript tools/ci-run-tests.R      # the suite as CI runs it
ZUARCHIVE_TEST_SEED=<n> Rscript tools/ci-run-tests.R # replay a shuffled order
make -C ctest                                        # the R-free core's C tests
sh tools/check-symbols.sh src/zuarchive.so src/*.o src/core/*.o  # exports, banned symbols
Rscript tools/fixtures/make-fixtures.R               # rewrite tests/testthat/fixtures
```

`tools/ci-run-tests.R` runs the installed package's tests in its namespace,
shuffled, with the seed printed; `tests/testthat.R` shuffles the same way
under `R CMD check`. Test helpers therefore live in `helper-*.R`, never at
file scope between `test_that()` calls.

## Architecture

See [`.agents/design.md`](.agents/design.md) §4.

- `src/core/`: the R-free core (no R headers): format detection, the
  limits struct, the handle struct, and the ZIP reader (`zuar_zip.c`,
  the only file that includes `miniz.h`). It reports through
  `zuar_status` codes and never prints or exits. `ctest/` builds it
  alone, against zukomp's installed `libzukomp.a`; `tools/fuzz/zip.c`
  builds the reader under libFuzzer.
- `src/zuarchive.c`: the `.Call` glue, registered with `.fixes = "C_"`
  (R calls `C_zuarchive_*`). It returns status codes; `R/conditions.R`
  raises every condition through `zuarchive_abort(kind, message, ...)`.
- The ZIP readers (`archive_list()`, `archive_read()`,
  `archive_stream()`) open the archive and close it within each call,
  holding the `zuar_zip` under `R_UnwindProtect()`, so a callback error,
  an interrupt or a failed allocation frees it. Never allocate R memory
  while a `zuar_zip` is open outside that protection.
- `configure` / `configure.win` resolve zukomp's `lib${R_ARCH}/libzukomp.a`
  into `src/Makevars(.win)` from `src/Makevars.in`.
- The handle is an external pointer (tag `zuarchive_handle`) owning a
  `zuar_handle`; a raw handle keeps its vector in the protected slot, a
  path handle reopens its path per use. Readers call the internal
  `handle_check(z)` first: it raises for a released, restored or changed
  handle and returns the format code.

## Invariants that are easy to break

- **No `Imports`** (design D5). Linking consumers must never load the R
  package.
- **One miniz, and none of it exported.** miniz and the codecs come from
  `zukomp`'s `libzukomp.a` (design D1, D6); never vendor a second copy.
  Build with the defines the archive was built with
  (`MINIZ_NO_ZLIB_COMPATIBLE_NAMES`), or the declarations will not match
  it. An exported `mz_` symbol from `zuarchive.so`, or from a consumer
  linking `libzuarchive.a`, can bind to another package's miniz.
- **Extraction never writes outside `exdir`.** `..`, absolute paths, drive
  letters, NUL bytes, backslash separators, and links pointing out are
  refused (design §6).
- **Every CFB sector number is checked before use**, the rule `cfb.c`
  brings from `zuxlsx`.
- **Reproducible writes.** The same inputs give the same bytes on every
  platform: no host-dependent extra fields, entries in the given order.

## Testing

Fixtures in `tests/testthat/fixtures/` come from
`tools/fixtures/make-fixtures.R`, and `PROVENANCE` says how each was made.
Helpers live in `helper-zuarchive.R` (`fixture()`, `read_bytes()`, the
specifications' `magic` numbers, `source_root()`). `test-abi.R` and
`test-ctest.R` need the source tree and are skipped on CRAN. Go's
`archive/zip` corpus lives in `fixtures/go/` (fetched by
`tools/fixtures/fetch-go-corpus.sh`, expectations in
`helper-gocorpus.R`), the hostile ZIPs in `fixtures/hostile/`;
`helper-zipbuild.R` writes ZIPs field by field for tests that need one
exact layout, and `test-zipbuild.R` checks it against `zip`.

## Continuous integration

Every caller is a call to a shared r-actions workflow (`@v1`; the
write-token callers pinned to the commit of `v1.48.1`):

- `R-CMD-check.yaml`: `r-cmd-check.yml`, quick on pull requests, full on
  the weekly schedule, on dispatch and under `full-ci`; the full profile
  adds a Windows R-devel runner to the shared four. It sets
  `NOT_CRAN=true`, so `test-abi.R`'s symbol checks run on its legs.
- `native-checks.yaml`: `sanitizers.yml` (UBSan; ASan containers under
  the full profile), `valgrind.yml`, `lto.yml`, `rchk.yml`,
  `analyzers.yml`, `cran-special.yml`.
- `gctorture.yaml`: `gctorture.yml`, the wide step under a 10-minute budget
  on pull requests, step 20 daily and on dispatch; a red scheduled run
  keeps a `gctorture` issue open.
- `coverage.yaml`: `coverage.yml` with `native: true`, running
  `tools/ci-run-tests.R` over the instrumented install.
- `assurance.yaml`: `assurance.yml` with `ungated-jobs: fail`, holding
  `.agents/assurance.md` and the package's own workflows to the shared
  rules.
- `fuzz.yaml`: `fuzz.yml` over `tools/fuzz/zip.c` and
  `src/core/zuar_zip.c`, miniz compiled in from `pedrobtz/zukomp@0.2.0`,
  with a `reach-floor`; 30 seconds on pull requests, longer under
  `full-ci`, 30 minutes weekly (Sunday 03:17 UTC).
- `alloc-failure.yaml`: `alloc-failure.yml` over
  `tools/alloc-exercise.R`, weekly (Sunday 04:37 UTC), on dispatch and on
  `full-ci` pull requests.
- `cran-release.yaml`: `cran-release.yml`.
- `pkgdown.yaml`: the scaffold's own site build.

The weekly slot is Saturday 15:00 UTC (R-CMD-check :07, native-checks :27,
coverage :47, assurance :57).
