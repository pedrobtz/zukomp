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

As of 2026-12-03, Stages 0 to 8 of
[`.agents/roadmap.md`](.agents/roadmap.md) are built:

- the handle: `archive_open()`, `archive_format()`, `archive_limits()` and
  the `zuarchive_error` conditions (Stage 1);
- ZIP read: `archive_list()`, `archive_read()`, `archive_stream()`, stored
  and DEFLATE, ZIP64, every limit (Stage 2);
- ZIP extract and write: `archive_extract()` with the path rules,
  `archive_write()` reproducible to the byte (Stage 3);
- Compound File read: the same three readers on versions 3 and 4, streams
  by path from the root entry (Stage 4). `archive_extract()` refuses a
  Compound File with `_format` (design §5);
- tar read and write: ustar, pax and GNU read by all four readers,
  `archive_write(format = "tar")`, `archive_extract(links = )` for ZIP and
  tar links (Stage 5);
- codecs from zukomp: a tar inside gzip, zstd or lz4, detected from the
  bytes and read by all four readers, and ZIP method 93 (Zstandard),
  through `zukomp_static_api()` (`src/core/zuar_codec.c`); bzip2, xz and
  compress stay `_format` (Stage 6);
- the C interface: `inst/include/zuarchive.h` (`zuar_archive_*()` and the
  `zuarchive_api_v1` table), `libzuarchive.a` installed under
  `lib${R_ARCH}`, and the `zuarchive_get_api` callable that
  `zuarchive-r.h` resolves (Stage 7, design §5 and §7);
- zuxlsx on zuarchive: a pull reader in the C interface
  (`zuar_archive_member_open()`, `zuar_member_read()`,
  `zuar_member_close()`, appended to `zuarchive_api_v1`), over a resumable
  ZIP member decoder that `zuar_zip_stream()` now loops over; zuxlsx's
  `zuarchive-backend` branch reads ZIP and Compound Files through it, and
  `revdep.yaml` checks that branch against this checkout (Stage 8, design
  §5).

Not built yet: Stages 9 to 12 (assurance, full CI, readiness, review),
which take it on to v0.1.0.

## Versions and dependents

`v0.1.0` issue: created by `pkg-roadmap`. Sibling packages that will depend
on this one before CRAN does: `zuxlsx` (links `libzuarchive.a` for ZIP and
CFB, pulling worksheet members through `zuar_member_read()`; its branch
`zuarchive-backend` and draft pull request stay open until zuarchive is
on CRAN, and `tools/revdep/consumers.txt` names that branch until then);
later `anydoc`, `zufmi`, `zuxbrl`, `zak` and
`dastash`. `zukomp` stops shipping the miniz archive APIs only after `zuxlsx`
has moved on CRAN.

## Commands

The shared commands, plus:

```sh
R CMD INSTALL . && Rscript tools/ci-run-tests.R      # the suite as CI runs it
ZUARCHIVE_TEST_SEED=<n> Rscript tools/ci-run-tests.R # replay a shuffled order
make -C ctest                                        # the R-free core's C tests
make -C ctest mutation                               # both C suites in one binary, as mutation.yaml builds it
sh tools/check-symbols.sh src/zuarchive.so src/*.o src/core/*.o  # exports, banned symbols
sh tools/check-symbols.sh --archive src/libzuarchive.a  # the archive's prefixes, no R
sh tools/check-linking.sh                            # a consumer links libzuarchive.a (every OS in CI)
Rscript tools/fixtures/make-fixtures.R               # rewrite tests/testthat/fixtures
```

`tools/ci-run-tests.R` runs the installed package's tests in its namespace,
shuffled, with the seed printed; `tests/testthat.R` shuffles the same way
under `R CMD check`. Test helpers therefore live in `helper-*.R`, never at
file scope between `test_that()` calls.

## Architecture

See [`.agents/design.md`](.agents/design.md) §4.

- `src/core/`: the R-free core (no R headers). It reports through
  `zuar_status` codes and never prints or exits. Each file's header
  comment says what it does and which specification sections it follows:
  - `zuar_core.c`: detection, limits, the handle struct, shared types;
  - `zuar_zip.c`: the ZIP reader (with `zuar_zipw.c`, the only files
    that include `miniz.h`);
  - `zuar_codec.c`: the forward-only decoded stream over zukomp's
    codecs (the only file that includes `zukomp.h`), which the tar
    reader reads gzip, zstd and lz4 through and the ZIP reader method
    93;
  - `zuar_zipw.c`: the ZIP writer;
  - `zuar_path.c`: the extraction path cleaner, link target resolution
    (`zuar_link_resolve()`) and the file system helpers;
  - `zuar_tar.c`: the tar reader, after Go's `archive/tar`;
  - `zuar_tarw.c`: the tar writer;
  - `zuar_cfb.c`: the Compound File reader, adapted from `zuxlsx`'s
    `cfb.c`, needing nothing from miniz;
  - `zuar_api.c`: the C interface over the three readers, its const table
    `zuarchive_static_api()` and `zuarchive_get_api()`.
- `inst/include/zuarchive.h`: the public C99 header, which also defines
  `zuar_status`, `zuar_format`, `zuar_entry_type` and `zuar_sink` for the
  core (`zuar_core.h` includes it by a relative path);
  `inst/include/zuarchive-r.h` adds `zuarchive_api()` through
  `R_GetCCallable()`. `src/Makevars.in` archives the core's objects (not
  `zuarchive.o`, not zukomp's) into `libzuarchive.a`, and
  `src/install.libs.R` installs it to `lib${R_ARCH}`; a consumer links it
  and then `libzukomp.a` (design §7). `tools/zuarchivelink/` is such a
  consumer, driven by `tools/check-linking.sh` (and
  `tools/check-linking.R`, its byte comparison with `archive_read()`),
  which `tools/ci/platform.sh` runs on macOS, Windows and Ubuntu under
  `platforms.yaml`. `C_zuarchive_capi_*` in `src/zuarchive.c` are test
  probes driving the registered table (`test-capi.R`).
- `ctest/` builds the core alone, against zukomp's installed
  `libzukomp.a`; `ctest/test_capi.c` includes `zuarchive.h` alone and
  tests the C interface's refusals and lifecycle. `tools/fuzz/zip.c`, `cfb.c` and `tar.c` build the three
  readers under libFuzzer; each harness's oracle is in its header. The
  ZIP and tar harnesses compile zukomp's codecs from its source
  (`src/archive/*.c`) at the commit `fuzz.yaml` pins.
- `src/zuarchive.c`: the `.Call` glue, registered with `.fixes = "C_"`
  (R calls `C_zuarchive_*`). It returns status codes; `R/conditions.R`
  raises every condition through `zuarchive_abort(kind, message, ...)`,
  and `abort_status()` words them per format.
- The readers (`archive_list()`, `archive_read()`, `archive_stream()`)
  open the archive and close it within each call, holding the `zuar_zip`,
  `zuar_cfb` or `zuar_tar` in one `zip_call` under `R_UnwindProtect()`, so a
  callback error, an interrupt or a failed allocation frees it. Never
  allocate R memory while either is open outside that protection.
  `reader_handle()` in `R/read.R` says which formats each reader
  takes.
- `configure` / `configure.win` resolve zukomp's `lib${R_ARCH}/libzukomp.a`
  into `src/Makevars(.win)` from `src/Makevars.in`, and check the archive
  carries the ZIP writer and `zukomp_static_api()`.
- The handle is an external pointer (tag `zuarchive_handle`) owning a
  `zuar_handle`; a raw handle keeps its vector in the protected slot, a
  path handle reopens its path per use. Readers call the internal
  `handle_check(z)` first: it raises for a released, restored or changed
  handle and returns the format code.

## Invariants that are easy to break

- **Only `zuar_` and `zuarchive_` globals in `libzuarchive.a`**, none
  needing R, and every core object compiled with `$(C_VISIBILITY)`, so a
  consumer's shared object exports none of them
  (`tools/check-symbols.sh --archive`, `--package`).
- **No `Imports`** (design D5). Linking consumers must never load the R
  package.
- **One miniz, and none of it exported.** miniz and the codecs come from
  `zukomp`'s `libzukomp.a` (design D1, D6); never vendor a second copy.
  Build with the defines the archive was built with
  (`MINIZ_NO_ZLIB_COMPATIBLE_NAMES`), or the declarations will not match
  it. An exported `mz_` symbol from `zuarchive.so`, or from a consumer
  linking `libzuarchive.a`, can bind to another package's miniz.
- **One path rule in the core** (`src/core/zuar_fs.h`, design §5): open,
  create, make and remove through `zuar_fopen()` and `zuar_path.c`'s
  helpers, never `fopen()` or `mkdir()` directly. On Windows a path is
  UTF-8 and goes through the wide functions; elsewhere the bytes go
  unchanged. The R glue passes paths through `core_path()`.
- **Extraction never writes outside `exdir`.** `..`, absolute paths, drive
  letters, NUL bytes, backslash separators, and links pointing out are
  refused (design §6).
- **Every CFB sector number is checked before use**, the rule `cfb.c`
  brings from `zuxlsx`, and a stream's whole chain before its first byte
  is handed over (`delivered` stays 0 on `_malformed`).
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

Compound Files: `helper-cfbbuild.R` writes them (`cfb_build()`, versions
3 and 4, nested storages, mini stream, DIFAT) and has the field
accessors the hostile fixtures and tests use; `helper-cfb.R` holds the
olefile oracle (`olefile_read()`, through `olefile-dump.py`), the hostile
cases table and `expect_cfb_limit()`. `fixtures/cfb/` has the two trees
and `zuxlsx`'s OLE2 files. The olefile comparison runs where
`ZUARCHIVE_PYTHON` or `python3` imports olefile and is skipped otherwise;
`ZUARCHIVE_SYSTEM_TOOLS=required` turns the skip into a failure, as for
`unzip` and `bsdtar` in `test-zip-write.R`.

## Continuous integration

Every caller is a call to a shared r-actions workflow (`@v1`; the
write-token callers pinned to the commit of `v1.48.1`):

- `R-CMD-check.yaml`: `r-cmd-check.yml`, quick on pull requests, full on
  the weekly schedule, on dispatch and under `full-ci`; the full profile
  adds a Windows R-devel runner to the shared four, and the `nosuggests`
  and `nold` jobs (CRAN's NOSUGGESTS and NOLD flavors; `tests/testthat.R`
  skips the suite without testthat and withr). It sets
  `NOT_CRAN=true`, so `test-abi.R`'s symbol checks run on its legs.
- `native-checks.yaml`: `sanitizers.yml` (UBSan; ASan containers under
  the full profile), `valgrind.yml`, `lto.yml`, `rchk.yml`,
  `analyzers.yml`, `cran-special.yml`.
- `gctorture.yaml`: `gctorture.yml`, the wide step under a 10-minute budget
  on pull requests, step 100 daily and on dispatch (step 20 needs over
  four hours); a red scheduled run
  keeps a `gctorture` issue open.
- `coverage.yaml`: `coverage.yml` with `native: true`, running
  `tools/ci-run-tests.R` over the instrumented install. It installs
  `unzip`, `libarchive-tools` and `python3-olefile` and sets
  `ZUARCHIVE_SYSTEM_TOOLS=required`, so it is the job where every
  external oracle must run.
- `assurance.yaml`: `assurance.yml` with `ungated-jobs: fail`, holding
  `.agents/assurance.md` and the package's own workflows to the shared
  rules.
- `fuzz.yaml`: three `fuzz.yml` jobs, one per harness (r-actions takes
  one per call): `tools/fuzz/zip.c` over `src/core/zuar_zip.c`, miniz
  compiled in from `pedrobtz/zukomp@0.2.0`; `fuzz-cfb`,
  `tools/fuzz/cfb.c` over `src/core/zuar_cfb.c`; and `fuzz-tar`,
  `tools/fuzz/tar.c` over `src/core/zuar_tar*.c`. Each has a
  `reach-floor` and its own report job; 30 seconds on pull requests,
  longer under `full-ci`, 30 minutes weekly (Sunday 03:17 UTC). The seed
  corpus is `tests/testthat/fixtures/`.
- `alloc-failure.yaml`: `alloc-failure.yml` over
  `tools/alloc-exercise.R`, weekly (Sunday 04:37 UTC), on dispatch and on
  `full-ci` pull requests.
- `platforms.yaml`: `platforms.yml`, one job each on macOS, Windows and
  Ubuntu running `tools/ci/platform.sh` (today `tools/check-linking.sh`,
  the C interface's linking test, and on Ubuntu both ctest suites under
  ASan and UBSan), at both profiles.
- `revdep.yaml`: `revdep.yml`, building each consumer in
  `tools/revdep/consumers.txt` (today zuxlsx's `zuarchive-backend`) against
  this checkout and running its suite; on pull requests that touch what a
  consumer compiles or links (`inst/include/`, `src/core/`, the build,
  `DESCRIPTION`), honouring the CI labels, weekly (Saturday 15:17 UTC) and
  on dispatch.
- `mutation.yaml`: `mutation.yml` (Mull) over all of `src/core/`, against
  `ctest/mutation-build/zuar_mutation` (`make -C ctest mutation`, both C
  suites in one binary, `ctest/mutation_main.c`), zukomp installed from
  source at fuzz.yaml's commit; weekly, on dispatch, and on pull requests
  that touch `ctest/Makefile`, `ctest/mutation_main.c` or the workflow.
  About 2100 mutants in under ten minutes. Reported, never gated: the
  survivors are read, and the R suite is the oracle for most of them
  (#43).
- `cran-release.yaml`: `cran-release.yml`.
- `pkgdown.yaml`: the scaffold's own site build.

The weekly slot is Saturday 15:00 UTC (R-CMD-check :07, mutation :12,
native-checks :27, revdep :17, platforms :37, coverage :47, assurance :57).
