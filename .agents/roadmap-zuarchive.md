# zuarchive: roadmap

Status: draft 2026-12-02, revised the same day for design D1 and D6
(miniz and the codecs come from `libzukomp.a`). Implements
[design.md](design.md).
Target: v0.1.0, the first CRAN release.
Tracking: [v0.1.0 (#1)](https://github.com/pedrobtz/zuarchive/issues/1), with
one sub-issue per stage;
[CRAN-submission (#15)](https://github.com/pedrobtz/zuarchive/issues/15).

## Stages

<!-- markdownlint-disable MD013 -->
| Stage | Title | CI | Issue | Pull request | Done |
| --- | --- | --- | --- | --- | --- |
| 0 | [Package identity](#stage-0--package-identity) | quick | [#2](https://github.com/pedrobtz/zuarchive/issues/2) | [#24](https://github.com/pedrobtz/zuarchive/pull/24) | 2026-12-02 |
| 1 | [miniz and the archive handle](#stage-1--miniz-and-the-archive-handle) | full | [#3](https://github.com/pedrobtz/zuarchive/issues/3) | [#26](https://github.com/pedrobtz/zuarchive/pull/26) | 2026-12-02 |
| 2 | [ZIP read](#stage-2--zip-read) | full | [#4](https://github.com/pedrobtz/zuarchive/issues/4) | [#27](https://github.com/pedrobtz/zuarchive/pull/27) | 2026-12-02 |
| 3 | [ZIP extract and write](#stage-3--zip-extract-and-write) | quick | [#5](https://github.com/pedrobtz/zuarchive/issues/5) | [#29](https://github.com/pedrobtz/zuarchive/pull/29) | 2026-12-02 |
| 4 | [Compound File read](#stage-4--compound-file-read) | quick | [#6](https://github.com/pedrobtz/zuarchive/issues/6) | [#30](https://github.com/pedrobtz/zuarchive/pull/30) | 2026-12-02 |
| 5 | [tar read and write](#stage-5--tar-read-and-write) | full | [#7](https://github.com/pedrobtz/zuarchive/issues/7) | [#31](https://github.com/pedrobtz/zuarchive/pull/31) | 2026-12-02 |
| 6 | [Codecs from zukomp](#stage-6--codecs-from-zukomp) | quick | [#8](https://github.com/pedrobtz/zuarchive/issues/8) | [#32](https://github.com/pedrobtz/zuarchive/pull/32) | 2026-12-03 |
| 7 | [C API and static archive](#stage-7--c-api-and-static-archive) | full | [#9](https://github.com/pedrobtz/zuarchive/issues/9) | [#34](https://github.com/pedrobtz/zuarchive/pull/34) | 2026-12-03 |
| 8 | [zuxlsx on zuarchive](#stage-8--zuxlsx-on-zuarchive) | full | [#10](https://github.com/pedrobtz/zuarchive/issues/10) | [#36](https://github.com/pedrobtz/zuarchive/pull/36) | 2026-12-03 |
| 9 | [Assurance](#stage-9--assurance) | quick | [#11](https://github.com/pedrobtz/zuarchive/issues/11) | none: pushed to `main` (375f18d), see [#11](https://github.com/pedrobtz/zuarchive/issues/11) | 2026-12-03 |
| 10 | [Full CI](#stage-10--full-ci) | full | [#12](https://github.com/pedrobtz/zuarchive/issues/12) | [#45](https://github.com/pedrobtz/zuarchive/pull/45) | 2026-12-03 |
| 11 | [v0.1.0 readiness](#stage-11--v010-readiness) | full | [#13](https://github.com/pedrobtz/zuarchive/issues/13) | [#46](https://github.com/pedrobtz/zuarchive/pull/46) | 2026-12-03 |
| 12 | [Review](#stage-12--review) | full | [#14](https://github.com/pedrobtz/zuarchive/issues/14) | | |
<!-- markdownlint-enable MD013 -->

## Stage 0 — Package identity

**Issue.** [#2](https://github.com/pedrobtz/zuarchive/issues/2), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `quick`.

**Goal.** The package has its real identity, its CI economy and its
assurance file, so every later stage is written against a shuffled,
measured suite and a CI run under five minutes.

**Work.**

- `DESCRIPTION`: real Title, Description and `Authors@R` (`cre`, `aut`,
  `cph`); `Suggests: testthat (>= 3.2.0), withr, zip`; `Version:
  0.0.0.9000`. `LinkingTo: zukomp` waits for Stage 1.
- `.Rbuildignore` checked against the shared `r-package.md` list (already
  complete at scaffold).
- `R-CMD-check.yaml` calling `r-cmd-check.yml@v1` with the Windows R-devel
  runner row; `native-checks.yaml` (sanitizers, valgrind, lto, rchk,
  analyzers, cran-special) and `gctorture.yaml` from the r-actions examples;
  `assurance.yaml` with `ungated-jobs: fail`.
- `.agents/assurance.md` from `templates/assurance.md`, kinds `compiled`
  `untrusted-input` `spec` `lifecycle` `emits`; checks not yet wired are
  `gap #<issue>`, and Boundaries, Objects and Limits start with one `gap`
  row each, which the stages replace.
- Test runner: `tools/ci-run-tests.R`, shuffled, printing its seed, with
  coverage on, used by the CI callers.
- The `full-ci`, `ci:minimal` and `ci:docs` labels: already exist.
- `CLAUDE.md` from the template (done by `pkg-init`).

**Tests.**

- Runner: a deliberately order-dependent pair of tests fails under at
  least one seed, in a throwaway commit not merged, so the shuffle is
  seen to work.

**Exit criteria.**

- `R CMD check` passes on the quick profile, and the quick-profile pull
  request run finishes in under five minutes (record the time here).
- `assurance.yml` green on the pull request, with every unmet check a
  tracked `gap`.
- `DESCRIPTION` has no scaffold placeholder.

**Design.** [§9](design.md#9-roadmap) step 1.

**Done.** 2026-12-02.

- Quick-profile pull request run on [#24](https://github.com/pedrobtz/zuarchive/pull/24):
  every gated job under five minutes; the slowest is R CMD check on
  `clang23`, 192 s (Ubuntu R-release 126 s, coverage 99 s, lto 103 s,
  gctorture 84 s, rchk 66 s). The ubsan jobs measured 367–406 s, most of it
  installing dependencies into a cold R-devel cache: re-time them in
  Stage 1.
- Deviation (2026-12-02): the `sanitizers` job is not in
  `native-checks.yaml` yet. r-actions' "Install and verify instrumentation"
  step fails on the stub `src/zuarchive.c`, which has no operation UBSan
  instruments, so the .so references no `__ubsan*` symbol
  ([run](https://github.com/pedrobtz/zuarchive/actions/runs/46898964380)).
  Stage 1 adds it with the first real C, closing
  [#25](https://github.com/pedrobtz/zuarchive/issues/25); until then the
  sanitizers row is `gap #25`.
- Deviation (2026-12-02): r-actions' `r-cmd-check.yml` has no input for a
  custom test command, so `R CMD check` runs `tests/testthat.R`, which
  shuffles and prints its seed exactly as `tools/ci-run-tests.R` does
  (`ZUARCHIVE_TEST_SEED` replays either). `tools/ci-run-tests.R` itself is
  what `coverage.yaml` runs over the instrumented install (`native-run`),
  so it is the CI runner with coverage on.
- Shuffle seen to work: a throwaway order-dependent pair (not merged)
  passed under seeds 1–3 and 6 and failed under seeds 4, 5, 7 and 8, through
  both `tools/ci-run-tests.R` and `tests/testthat.R`.
- Gaps filed: required checks `sanitizers` #25, `alloc-failure` #17, `mutation` #18, `fuzz`
  #19, `fuzz-reach` #20; Boundaries #21, Objects #22, Limits #23.
- `src/zuarchive.c` gained `R_init_zuarchive()` registering an empty
  routine table with symbol search off, and `NAMESPACE` its
  `useDynLib()`: the scaffold's stub drew an `R CMD check` NOTE.

## Stage 1 — miniz and the archive handle

**Issue.** [#3](https://github.com/pedrobtz/zuarchive/issues/3), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `full — the first real compiled code, with an external pointer
and finalizer every reader builds on, and the first static link against
libzukomp.a on every platform: sanitizers, valgrind, rchk, the platform
legs, and a dispatched step-20 gctorture before merging.`

**Goal.** zuarchive links miniz from `zukomp`'s `libzukomp.a` with hidden
visibility, and `archive_open()` returns a handle over a path or a raw
vector whose format `archive_format()` names from the bytes.

**Work.**

- `LinkingTo: zukomp (>= 0.2.0)`, and the build finding `libzukomp.a` and
  its headers as `zuxlsx` does (`configure` and `src/Makevars.in`), with
  the defines the archive was built with (`MINIZ_NO_ZLIB_COMPATIBLE_NAMES`).
- The `sanitizers` job in `native-checks.yaml` (ASan and UBSan), closing
  [#25](https://github.com/pedrobtz/zuarchive/issues/25); the sanitizers
  row becomes `done`.
- `$(C_VISIBILITY)`; an `nm` check that `zuarchive.so` exports only
  `R_init_zuarchive`, and `nm -u` refusing
  `printf`/`abort`/`exit`/`stdout`/`stderr`/`rand` in zuarchive's own
  objects.
- A C core under `src/core/` that compiles without R headers, and
  `ctest/` building it into a test binary, so C tests, fuzzing and
  mutation are possible from here on.
- The handle (design §4): external pointer with finalizer, owning the raw
  vector it reads or the path it reopens; `archive_open()`,
  `archive_format()`, `archive_limits()` (values only), and the
  `zuarchive_error` condition classes of §6.
- `tests/testthat/fixtures/` with `tools/fixtures/make-fixtures.R` and a
  `PROVENANCE` file: every fixture says how it was made.

**Tests.**

- `archive_format()`: ZIP, tar (ustar and GNU magic), CFB, and `NA` for
  empty, short, and random bytes, compared with the magic numbers in the
  specifications, in `test-format.R`.
- `archive_open()` refusals: not a path or raw, missing file, unknown
  format each raise their named subclass, in `test-open.R`.
- Handle (an object): open from raw, drop every R reference to the raw
  vector, `gc()`, then use; a serialised and restored handle raises
  `zuarchive_error` instead of dereferencing NULL; path handle after the
  file is replaced, in `test-handle.R`.
- Symbols: the exported-symbol and `nm -u` checks, in
  `tools/check-symbols.sh`, run by `test-abi.R`.

**Exit criteria.**

- Every `**Tests.**` line exists, compares against its oracle and was seen
  to fail.
- `R CMD INSTALL` links `libzukomp.a` from the installed zukomp on the
  Linux, macOS and Windows legs.
- Full-profile run green on the pull request, and a dispatched step-20
  gctorture run green on its last commit.
- `.agents/assurance.md`: the handle's Objects row filled (sequences,
  fork, unwind, owner).

**Design.** [§4](design.md#4-architecture),
[§5](design.md#5-public-api-proposed) (`archive_open`, `archive_format`,
`archive_limits`), [§6](design.md#6-hostile-input) conditions,
[D1](design.md#10-decisions), [D5](design.md#10-decisions).

**Done.** 2026-12-02.

- Decisions written into the design: `archive_format()` detection rules
  and the handle's semantics (§5), the limits' units, ranges and
  defaults, and which subclass each argument refusal takes (§6),
  `Depends: R (>= 4.1)`.
- miniz is reached through one probe, `zuar_miniz_version()`
  (`src/zuar_miniz.c`): Stage 1 reads no ZIP, and without a call into the
  archive the linker would pull nothing from `libzukomp.a`. `test-abi.R`
  compares its answer with `MZ_VERSION` and runs it in a fresh R with
  zukomp not loaded. Stage 2 replaces it with the ZIP reader.
- `src/Makevars.in` also defines `MINIZ_NO_ARCHIVE_WRITING_APIS`, as
  `libzukomp.a` is built; Stage 3 drops it with pedrobtz/zukomp#174.
  (Dropped in Stage 3, 2026-12-02, here and in `ctest/Makefile`.)
- Deviation (2026-12-02): `tools/` is not installed, so `test-abi.R`
  finds `tools/check-symbols.sh` in the source tree, or under R CMD check
  in `<pkg>.Rcheck/00_pkg_src/zuarchive`. It is behind `skip_on_cran()`,
  and `R-CMD-check.yaml` passes `NOT_CRAN=true` (and
  `tools/ci-run-tests.R` sets it) so it runs on the Linux and macOS legs.
  Windows is skipped: R exports from a `.def` file there.
- The `sanitizers` job is back (#25). Re-timed on
  [#26](https://github.com/pedrobtz/zuarchive/pull/26)'s full run at
  `99e2c16`: ubsan (clang) 423 s, ubsan (gcc) 458 s, asan (clang-asan)
  433 s, asan (gcc-asan) 471 s, most of it installing dependencies on
  R-devel. Over five minutes, but the ubsan legs are the r-actions
  defaults and the asan containers run only in the full profile; nothing
  in the quick profile was tuned down.
- Deviation (2026-12-02): the fork test in `test-handle.R` is skipped
  under valgrind. Valgrind follows the forked child and reports, at its
  `mcexit()`, the stack of cli's thread (testthat's reporter) inherited
  from the parent as possibly lost; the memory is not zuarchive's. The
  test runs on every other Unix leg.
- The Get started chunks each carry `eval = FALSE`: R CMD check without
  built vignettes (the asan containers) runs the tangled code, which
  ignores the setup chunk's option.
- `ctest/` (`make -C ctest`) builds `src/core/` into `zuar_ctest`;
  `test-ctest.R` runs it from the source tree (devtools and the coverage
  job), since `ctest/` is not in the built package.

## Stage 2 — ZIP read

**Issue.** [#4](https://github.com/pedrobtz/zuarchive/issues/4), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `full — the first parser of untrusted input: ASan, valgrind and a
fuzz harness, with the correctness.md oracle tests as exit criteria.`

**Goal.** Any ZIP the corpus holds is listed and read member by member,
stored and DEFLATE, with ZIP64, CRC checked and every limit enforced, and
every hostile one refused with its class.

**Work.**

- `archive_list()`, `archive_read()` (raw and text), `archive_stream()`
  over miniz's reader.
- Limits of §6 enforced on the ZIP path; the central directory checked
  against the file size before anything is inflated.
- Encrypted members (ZipCrypto, WinZip AES) refused with
  `zuarchive_error_encrypted`.
- Corpus: Go `archive/zip` testdata (BSD-3, licence recorded), and hostile
  fixtures from `make-fixtures.R`: zip bomb, overlapping members,
  inflated entry count, bad CRC, truncated central directory.
- `fuzz.yaml` with `tools/fuzz/zip.c` on the R-free core, an oracle beyond
  no-crash (CRC of a read member matches; refusal is a coded error), and a
  `reach-floor`; `alloc-failure.yaml` with `tools/alloc-exercise.R`.

**Tests.**

- List and bytes: every member of every corpus file, compared with
  `zip::zip_list()` and `zip::unzip()` (differential, `zip` in
  `Suggests`), in `test-zip-read.R`.
- CRC: a member with one flipped byte raises `zuarchive_error_crc` and
  `archive_read()` returns nothing; `archive_stream()` reports which bytes
  the callback received before the error, in `test-zip-read.R`.
- Limits `max_entries`, `max_member`, `max_total`, `max_ratio`,
  `max_name`: each at `limit - 1`, `limit`, `limit + 1`, on stored and on
  DEFLATE members, in `test-limits.R`.
- Hostile corpus: each fixture raises its named subclass, in
  `test-hostile.R`.
- `archive_stream()` (a sequence): a callback that errors on the second
  chunk, then a fresh read of the same member gives the whole member, in
  `test-handle.R`.

**Exit criteria.**

- Every `**Tests.**` line exists, compares against its oracle and was seen
  to fail.
- Full-profile run green on the pull request; the fuzz harness runs in
  `fuzz.yaml` above its reach floor.
- `.agents/assurance.md`: ZIP read Boundaries row, the five Limits rows
  (ZIP path), and the `fuzz`, `fuzz-reach`, `alloc-failure` rows `done`.

**Design.** [§2](design.md#2-scope) ZIP read,
[§5](design.md#5-public-api-proposed), [§6](design.md#6-hostile-input),
[§7](design.md#7-testing-and-validation).

**Notes and deviations.**

- `src/zuar_miniz.c` is gone: the version probe moved into
  `src/core/zuar_zip.c`, the only file that includes `miniz.h`. ctest
  now links `libzukomp.a` too (`make -C ctest ZUKOMP=<zukomp's
  installed directory>`; by default it asks Rscript), so `make -C ctest`
  needs zukomp installed.
- The differential has listed exceptions, recorded in design §7:
  `comment-truncated.zip` (read, as `zip` does; Go refuses),
  `test-badbase.zip` and `test-baddirsz.zip` (refused, as `zip` does; Go
  repairs), `utf8-osx.zip` (UTF-8 name, as Go; `zip` reads code page
  437), and `dupdir.zip` and `zip-empty.zip` (names only: `zip::unzip()`
  cannot extract them). The Info-ZIP corpus design §7 mentions is not
  used (licence not established).
- The hostile corpus goes past the five the Work line lists: also an
  honest and a lying zip bomb, ZipCrypto, WinZip AES, zstd (method 93,
  `_format` until Stage 6), duplicate names, a NUL in a name, a cut
  DEFLATE stream, a broken local header and a header offset past the
  data.
- Deviation (2026-12-02): `alloc-failure.yaml` also runs on pull
  requests labelled `full-ci` (the r-actions example runs it on a
  schedule only). A new workflow cannot be dispatched before it is on
  the default branch, and a temporary `pull_request:` trigger on this
  pull request's first commit was lost to a GitHub Actions outage; a
  `full-ci` pull request is the stage that changes the C most, so the
  sweep runs where it matters, and weekly.
- Deviation (2026-12-02): `reach-floor: 70` was set from the seed
  corpus replayed locally through a coverage build (74% of
  `zuar_zip.c`'s lines; Apple's clang has no libFuzzer). Raise it to a
  little under what the scheduled runs report.
- `DESCRIPTION` names The Go Authors as copyright holder of the Go
  corpus, with `inst/COPYRIGHTS`.
- The Get started vignette stays `eval = FALSE`: its input is written by
  `archive_write()` (Stage 3). (Evaluated from Stage 3, 2026-12-02.)

## Stage 3 — ZIP extract and write

**Issue.** [#5](https://github.com/pedrobtz/zuarchive/issues/5), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `quick`.

**Prerequisite.** pedrobtz/zukomp#174 merged: the miniz ZIP writer in
`libzukomp.a` (design D1). Until it is on CRAN, `Remotes:
pedrobtz/zukomp`.

**Goal.** Extraction never writes outside `exdir`, and `archive_write()`
produces ZIPs that every reader accepts and that are byte-identical for the
same inputs.

**Work.**

- `archive_extract()` with the path rules of §6 and duplicate-name
  refusal.
- `archive_write()` for ZIP: stored and DEFLATE, ZIP64 when needed,
  entries in the given order, `mtime = "fixed"` or given mtimes, no host
  extra fields.
- Traversal corpus in `make-fixtures.R`: `..`, absolute, drive letter,
  NUL, backslash, duplicate names.
- The Get started article's ZIP chunks agree with the API as built.

**Tests.**

- Traversal: every corpus member is refused with `zuarchive_error_path`,
  and a listing of a fresh `exdir`'s parent before and after shows nothing
  written outside it, in `test-extract.R`.
- Write (emits): every written archive read back by `utils::unzip()`,
  `zip::unzip()` and, in CI, `unzip -t` and `bsdtar -tf`, with member
  bytes compared, in `test-zip-write.R`.
- Reproducible: two writes give identical bytes, and their SHA-256
  matches a committed golden value on every leg that runs, in
  `test-zip-write.R`.
- ZIP64: a member and an entry count past the 32-bit and 16-bit limits,
  at `limit - 1`, `limit`, `limit + 1`, read back by `zip::unzip()`, in
  `test-zip-write.R` (skipped on CRAN, for size).

**Exit criteria.**

- Every `**Tests.**` line exists, compares against its oracle and was seen
  to fail.
- `R CMD check` passes on the quick profile.
- `.agents/assurance.md`: ZIP write and extraction-path Boundaries rows.

**Design.** [§2](design.md#2-scope) ZIP write,
[§5](design.md#5-public-api-proposed) (`archive_extract`,
`archive_write`), [§6](design.md#6-hostile-input) paths.

**Done.** 2026-12-02.

- Decisions written into the design: `archive_extract()` and
  `archive_write()` (§5), the path rules (§6), the writer's source and
  its ZIP64 policy (D1).
- The writer is miniz's, from zukomp's development version
  (pedrobtz/zukomp#175): `Remotes: pedrobtz/zukomp`, and `configure`
  looks for the writer in `libzukomp.a`, as zukomp's version number does
  not tell the builds apart. Two miniz ZIP64 defects found reading its
  source are worked around in `src/core/zuar_zipw.c` (D1); an issue on
  zukomp is to follow.
- Deviation (2026-12-02): the `unzip -t` and `bsdtar -tf` oracles run
  where the tools are. They are required (a missing tool fails instead
  of skipping, `ZUARCHIVE_SYSTEM_TOOLS=required`) in the coverage job,
  which installs `unzip` and `libarchive-tools` first; Ubuntu runners
  have no bsdtar otherwise. macOS's `unzip` is built without Unicode
  support, so there it checks the ASCII-named members only; bsdtar
  checks them all.
- Deviation (2026-12-02): the 4 GiB ZIP64 size tests (`limit - 1`,
  `limit`, `limit + 1` at `0xFFFFFFFF`, a second member after each) run
  where R CMD check runs on CI (`R_ACTIONS_WORKFLOW=r-cmd-check`) or with
  `ZUARCHIVE_BIG_TESTS=true`, skipped on CRAN, on Windows (no sparse
  input) and under valgrind. The entry-count tests (65534 to 65536) run
  everywhere but CRAN.
- Deviation (2026-12-02): `zip::zip_list()` cuts names at 511 bytes and
  Info-ZIP's `unzip` at 4096, so the 65535-byte name is checked by
  bsdtar and by the test's own reading of the central directory.
- Fixed in this stage (2026-12-02), a Stage 2 defect found by
  `fuzz.yaml` on `main`'s full run
  ([46949075411](https://github.com/pedrobtz/zuarchive/actions/runs/46949075411)):
  `archive_stream()` handed a DEFLATE member smaller than `chunk_size`
  to the callback whole, before refusing its stream as `_malformed`. The
  four inputs are in `tests/testthat/fixtures/fuzz/` (seeds and
  regression tests), with a built case in `test-hostile.R`.
- Deviation (2026-12-02): GitHub Actions was down for the whole stage,
  so the pull request was verified locally only (macOS, arm64), as the
  maintainer directed; its body lists what ran and what could not
  (the Linux and Windows legs, valgrind, rchk). `main` is re-checked
  with a full run when Actions recovers.

## Stage 4 — Compound File read

**Issue.** [#6](https://github.com/pedrobtz/zuarchive/issues/6), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `quick`. The reader is `zuxlsx`'s `cfb.c`, already fuzzed and
sanitised there, moved with its harness; Stage 2 set the full-profile
baseline for the reader pattern, and `Full CI` runs the set again.

**Goal.** CFB versions 3 and 4 are listed and read by stream path through
the same handle, limits and conditions as ZIP.

**Work.**

- `src/core/cfb.c` from `zuxlsx`, with its rule that every sector number
  is checked before use; `archive_list()` and `archive_read()` on CFB.
- `zuxlsx`'s OLE2 fixtures (provenance recorded) and hostile ones: FAT
  loop, sector past end of file, mini-FAT chain cycle.
- `tools/fuzz/cfb.c` added to `fuzz.yaml`.

**Tests.**

- Streams: every stream's path and bytes compared with Python `olefile`
  run in CI over the same fixtures (reference implementation), in
  `test-cfb.R`.
- Hostile: each fixture raises its subclass, in `test-hostile.R`.
- Limits on the CFB path, at `limit ± 1`, in `test-limits.R`.

**Exit criteria.**

- Every `**Tests.**` line exists, compares against its oracle and was seen
  to fail.
- `R CMD check` passes on the quick profile; the CFB harness runs in
  `fuzz.yaml`.
- `.agents/assurance.md`: CFB Boundaries row; Limits rows name the CFB
  path.

**Design.** [§2](design.md#2-scope) CFB read, [D3](design.md#10-decisions).

**Done.** 2026-12-02.

- Decisions written into the design: the listing, names and matching of
  a Compound File (§5 `archive_list()`, `archive_read()`), the reader
  and where it checks (§6), the limits' units on CFB (§6), the olefile
  oracle's listed differences and the fuzz oracle (§7).
- Deviation (2026-12-02): `archive_extract()` on a Compound File is
  refused with `_format`, recorded in §5. Office files carry stream
  names with control characters (`\001CompObj`) that Windows cannot
  create and §6's path rules do not cover; how to map them is left for
  a later version. `archive_read()` and `archive_stream()` read every
  stream.
- Deviation (2026-12-02): the reader is `src/core/zuar_cfb.c`, not
  `src/core/cfb.c`, after the `zuar_` prefix of the other core files.
  It is adapted from `zuxlsx`'s `cfb.c` (ffcb83de) rather than moved
  unchanged: it reads a path through a `FILE *` as well as memory,
  builds whole paths, applies `archive_limits()`, and refuses a
  directory entry reached twice (zuxlsx skipped sibling cycles).
  `zuxlsx`'s harness was not moved: `tools/fuzz/cfb.c` is new, with the
  oracle of §7, as zuxlsx's checked only that nothing crashed.
- Deviation (2026-12-02): r-actions' `fuzz.yml` takes one harness per
  call, so the CFB harness is a second job of `fuzz.yaml`
  (`fuzz-cfb`, with its own report). Its `reach-floor` is 75%, set from
  a local replay (the seeds alone reach 80% of `zuar_cfb.c`'s lines),
  to be raised once CI has measured it.
- Deviation (2026-12-02): the hostile corpus has 21 Compound Files, not
  the three the work list named: every rule the reader enforces has
  one. `olefile` refuses 15 of them; the six it reads around are listed
  in §7. The fixtures are named `cfb-*.cfb` in `hostile/`, beside the
  ZIP ones, with names valid on Windows.
- Deviation (2026-12-02): the truncation test cuts the two trees at
  every length up to 1024, either side of every sector boundary, and at
  500 lengths drawn with a fixed seed, rather than at every length, to
  stay inside the gctorture job's time.
- Deviation (2026-12-02): `olefile` runs where Python has it; the
  coverage job installs `python3-olefile` from apt and requires it
  (`ZUARCHIVE_SYSTEM_TOOLS=required`), as Stage 3 does for `unzip` and
  `bsdtar`. Elsewhere the comparison is skipped with the reason.

## Stage 5 — tar read and write

**Issue.** [#7](https://github.com/pedrobtz/zuarchive/issues/7), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `full — a new own-C parser of untrusted input (ustar, pax, GNU
long names): ASan, valgrind and a fuzz harness.`

**Goal.** Uncompressed tar is read with pax and GNU long-name records, and
written as ustar with pax when a name needs it, with links refused unless
asked for.

**Work.**

- `src/core/tar.c`: ustar, pax extended and global headers, GNU `L`/`K`
  records; `archive_list()`, `archive_read()`, `archive_extract()`,
  `archive_write(format = "tar")`.
- Symlinks and hard links refused unless asked for, never pointing outside
  `exdir`.
- Go `archive/tar` testdata (BSD-3, licence recorded), and fixtures written
  by `utils::tar()`, GNU tar and bsdtar.
- `tools/fuzz/tar.c` added to `fuzz.yaml`.

**Tests.**

- Read: names, sizes, types and bytes compared with the Go testdata's
  expected values and with `utils::untar()` listing, in `test-tar.R`.
- Write (emits): read back by `utils::untar()`, GNU tar and bsdtar in CI;
  a 100-, 101- and 255-byte name straddles the ustar and pax cases, in
  `test-tar-write.R`.
- Links: a symlink pointing out of `exdir` is refused; one pointing inside
  is refused by default and written when allowed, in `test-extract.R`.
- Mid-input failure: a truncated member raises `_malformed` and
  `archive_read()` returns nothing, in `test-tar.R`.

**Exit criteria.**

- Every `**Tests.**` line exists, compares against its oracle and was seen
  to fail.
- Full-profile run green on the pull request; the tar harness runs in
  `fuzz.yaml`.
- `.agents/assurance.md`: tar read and tar write Boundaries rows; Limits
  rows name the tar path.

**Design.** [§2](design.md#2-scope) tar, [D2](design.md#10-decisions).

**Done.** 2026-12-02.

- Decisions written into the design: the tar listing, names, types and
  times (§5 `archive_list()`), reading (§5 `archive_read()`), links on
  extraction (§5 `archive_extract()`), the tar writer and `compression =
  NULL` (§5 `archive_write()`), the limits' units on tar (§6), the
  reader and where it checks (§6), the Go oracle's listed differences,
  the write oracle and the fuzz oracle (§7).
- Deviation (2026-12-02): two public API changes, decided by the
  maintainer: `archive_extract()` gains `links = FALSE`, applied to
  every format (with `links = TRUE` a ZIP symbolic link is written under
  the same rule as a tar one; hard links are copies); and
  `archive_write()`'s `compression` defaults to `NULL`, the format's
  own (DEFLATE for ZIP, none for tar), `"deflate"` with tar being
  `_format`.
- Deviation (2026-12-02): the reader and writer are
  `src/core/zuar_tar.c` and `src/core/zuar_tarw.c`, after the `zuar_`
  prefix of the other core files.
- Deviation (2026-12-02): a pax or GNU record with no member after it
  is `_malformed` where Go ends cleanly; global pax headers are checked
  but not listed or applied; sparse files are listed (method
  `"sparse"`, expanded size) but not read; devices, FIFOs and GNU's
  special types are listed as `"other"` and not read or extracted. All
  in §5 and §7.
- Deviation (2026-12-02): the hostile corpus has 16 tar archives
  (`hostile/tar-*`), one per rule the reader or the extractor enforces,
  not only links; each raises its subclass when listed, read and
  extracted with `links` both ways.
- Deviation (2026-12-02): `max_ratio` does not apply to tar (nothing is
  compressed); `test-limits.R` checks that the lowest value does not
  bind.
- Deviation (2026-12-02): the tar harness is a third job of
  `fuzz.yaml` (`fuzz-tar`, with its own report), built over
  `src/core/zuar_tar*.c` so the writer's header code is in its round
  trip. Its `reach-floor` is 70%, from a local replay (the seeds reach
  75% of the two files' lines: 82% of the reader, 48% of the writer,
  whose file handling an in-memory input never takes).
- Deviation (2026-12-02): Go's `pax-bad-hdr-large.tar.bz2` is not
  fetched: it is compressed, and its point (a pax record past 1 MiB) is
  tested with built archives at 1 MiB - 1, 1 MiB and 1 MiB + 1.
- Fix (2026-12-02): `fuzz-tar` found a pax `GNU.sparse.name` holding a
  NUL that replaced a member's name unchecked (`path` and `linkpath` had
  the check): now `_path`, with a test. It also found the reader lists an
  empty name, as Go does; the harness's oracle was wrong there, the
  extractor refuses such a member with `_path`, now tested.
- Fix (2026-12-03), the full-profile run on 1b6e7a4:
  - Windows, links: the symbolic links were made; the test's
    `read_bytes()` read them as empty because `file.size()` on Windows is
    the link's own size, 0. The helper now reads to the end of the file.
    The test takes its branch from R's own `file.symlink()`: working
    links with the privilege, `_path` naming the member without it. A
    directory link is removed with `cmd /c rmdir`, which R's `unlink()`
    cannot do on Windows.
  - Windows, `unzip -p`: Rtools' `unzip.exe` exits 11 naming a non-ASCII
    member. That oracle alone is skipped there for those names, with the
    reason; `zip::unzip()` and bsdtar read them on Windows, and Linux
    keeps `unzip -p`.
  - Windows, the 65535-byte name: `system2(stdout = TRUE)` split bsdtar's
    one long line into several. Listings are now read from a file
    (`tool_lines()`), so bsdtar stays the oracle on Windows, for the ZIP
    test too.
  - Windows, `utils::untar()` copies a symbolic link instead of making
    one: the link check on its extraction runs off Windows only.
  - valgrind: the one report (a block possibly lost) was libdeflate's,
    allocated by `memCompress()` in the tests' `deflate_raw()`. The tests
    now take raw DEFLATE from zuarchive's own writer; `memCompress()` is
    not called by any test.
  - gctorture wide step: step 500 ran past the 10-minute budget in
    `zip-write` (527 s at Stage 4; about 700 s now). The caller's
    `quick-step` is 800 (cost about 1/step); step 20 is unchanged.
  - gctorture step 20: the dispatched run on 0a0cece was cancelled at
    the 240-minute job limit inside `zip-write`, with no failure in the
    14 files before it (`zip-read` 3744 s, `cfb` 2009 s, `limits`
    1991 s). At about 500 times the plain suite's time it needs some
    4 h 25 min. `timeout-minutes` is now 360, the hosted runner's
    maximum, and step 20 has a 345-minute test budget, so outgrowing it
    is a red check, not a cancelled one. No test is skipped under it.
  - 2026-12-03, by the maintainer's decision: the scheduled and
    dispatched gctorture runs use step 100 instead of 20. The first
    step-100 run took 59 minutes for the whole job, green (run
    47050672562); the job has 150 minutes and the tests 135, leaving
    room for Stage 7's tests. The step-20 run on f58b8d5 was cancelled
    unfinished.

## Stage 6 — Codecs from zukomp

**Issue.** [#8](https://github.com/pedrobtz/zuarchive/issues/8), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `quick`.

**Prerequisite.** pedrobtz/zukomp#173 merged: the codecs in
`libzukomp.a` behind the static `zukomp_api_v1` table (design D6). Until
it is on CRAN, `Remotes: pedrobtz/zukomp`.

**Goal.** tar wrapped in gzip, zstd or lz4, and ZIP members with method 93
(zstd), are read through `zukomp`, detected from the bytes.

**Work.**

- The codecs through `zukomp_static_api()` (or the accessor #173 names).
- Outer compression detected by magic number; `archive_format()` names the
  container inside it.
- zstd ZIP members on read.

**Tests.**

- Outer compression: the Stage 5 fixtures compressed by system `gzip`,
  `zstd` and `lz4` read to the same members as the plain tar, in
  `test-codecs.R`.
- Method 93: a ZIP written by `7z` or `zip` with zstd, compared with its
  stored twin, in `test-codecs.R`.
- Limits: `max_ratio` and `max_total` at `limit ± 1` counted in
  decompressed bytes through the outer codec, in `test-limits.R`.

**Exit criteria.**

- Every `**Tests.**` line exists, compares against its oracle and was seen
  to fail.
- `R CMD check` passes on the quick profile.
- `.agents/assurance.md`: Limits rows say which bytes they count under
  outer compression.

**Design.** [§2](design.md#2-scope), [§3](design.md#3-position-in-the-zu-family).

**Deviations.**

- 2026-12-03: the method 93 fixture is not written by `7z` or `zip`: no
  tool on the machine writes method 93 (Info-ZIP zip 3.0 has no zstd,
  7-Zip was not installed). `codecs/zstd.zip` is built by
  `helper-zipbuild.R` around the frames the system's `zstd` wrote for each
  member, beside its stored twin, and the test decodes each payload with
  `zstd -d` as well (design §7).
- 2026-12-03: the fuzz workflow pins zukomp to the commit that merged
  pedrobtz/zukomp#177 (0f7e19c) rather than a tag, and compiles its
  codecs from source (`src/archive/*.c`) into the ZIP and tar harnesses,
  as it already compiled miniz; move it to the release tag once zukomp
  tags one.

## Stage 7 — C API and static archive

**Issue.** [#9](https://github.com/pedrobtz/zuarchive/issues/9), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `full — how the package builds and installs changes on every
platform (a static archive installed by install.libs.R, a public header),
and Stage 8 builds on it: every platform leg.`

**Goal.** Other packages reach the readers through `R_RegisterCCallable`
and `inst/include/zuarchive.h`, or link `inst/lib/libzuarchive.a` with no
`Imports`.

**Work.**

- `inst/include/zuarchive.h` (standalone C99), the callables of §5, and
  `cfb_stream()`.
- `libzuarchive.a` built in `Makevars` and installed by
  `src/install.libs.R`, as `zukomp` does.
- `tools/check-linking.sh` with a fixture package that links the archive
  and has no `Imports`, run from `tools/ci/platform.sh` under
  `platforms.yaml`.

**Tests.**

- Header: compiles alone as C99 with `-Wall -pedantic`, in
  `test-abi.R`.
- Linking: the fixture package reads a ZIP and a CFB member and gets the
  same bytes as `archive_read()`, on each OS leg, in
  `tools/check-linking.sh`.
- Symbols: no `mz_` or other vendored symbol exported from `zuarchive.so`
  or from the fixture's shared object, in `tools/check-symbols.sh`.

**Exit criteria.**

- Every `**Tests.**` line exists, compares against its oracle and was seen
  to fail.
- Full-profile run green on the pull request, including the platform
  legs.

**Design.** [§5](design.md#5-public-api-proposed) C API,
[§7](design.md#7-testing-and-validation) linking.

**Done (2026-12-03).** As written, with two additions recorded here: the
linking test runs on Ubuntu as well, as a third `platforms.yaml` job
rather than in R CMD check or coverage (each OS links the archives its
own way; an Ubuntu runner is cheap); and the C interface is also tested
from R through the registered table against `archive_list()` and
`archive_read()` over every fixture (`test-capi.R`). The interface's
shape, ownership and the two-archive link are decided in design §5 and
§7.

The first full run (5e289c9) found three things, fixed in the pull
request:

- The R-devel ASan container's `zstd` will not start ("incorrect library
  version"). Stage 6, which ran quick and so without that container,
  had not seen it. `system_tool()` now probes `gzip`, `zstd` and `lz4`
  with a round trip, and skips a tool that fails it unless
  `ZUARCHIVE_SYSTEM_TOOLS=required`, which the coverage job sets.
- On Windows, `check-symbols.sh --unprefixed` read CRLF lines, so ASan's
  three exact names did not match. The filter strips the CR, and
  `test-abi.R` feeds it CRLF on every OS.
- The gctorture wide step at 800 ran past its 10-minute budget, since
  `test-capi.R` added 109 s. `quick-step` is now 1200.

## Stage 8 — zuxlsx on zuarchive

**Issue.** [#10](https://github.com/pedrobtz/zuarchive/issues/10), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `full — a resumable decoder of untrusted input and a new
C-interface object: sanitizers, valgrind, fuzz, platform legs.` Changed
from `quick` on 2026-12-03, when the stage grew by the pull reader: the
ZIP member decoder became state that outlives a call, and a C consumer
holds a new object across calls (design §5, 2026-12-03).

**Goal.** A `zuxlsx` branch links `libzuarchive.a` for ZIP and CFB and
passes its own suite, proving the C API on its first real consumer.

**Work.**

- A `zuxlsx` branch that drops `cfb.c` and takes ZIP and CFB from
  `libzuarchive.a`, with a pull request there left open until zuarchive is
  on CRAN.
- A `revdep.yaml` caller in zuarchive that checks that branch.
- *Added 2026-12-03 (maintainer):* a pull reader in the C interface,
  `zuar_archive_member_open()`, `zuar_member_read()` and
  `zuar_member_close()`, appended to `zuarchive_api_v1`. zuxlsx's xlsxio
  suspends Expat after each row and pulls the next bytes when asked, which
  the push stream cannot serve (design §5). The ZIP member decoder
  (stored, DEFLATE, Zstandard) becomes resumable state and
  `zuar_zip_stream()` a loop over it; tar is read by position, a Compound
  File stream whole at open and then in pieces.

**Tests.**

- Consumer: `zuxlsx`'s whole suite on that branch, against this
  repository's head, in `revdep.yaml`.
- Pull equals read: every member of every fixture, pulled in pieces of 1,
  7, 4096, 65536 bytes and whole, gives `archive_read()`'s bytes, every
  piece but the last full, or `archive_read()`'s refusal class, in
  `test-pull.R`; the same over ZIP, tar, compressed tar and Compound File
  members with no R, in `ctest/test_capi.c`.
- Delivered before a refusal: a bad CRC-32 (every byte, then
  `ZUAR_E_CRC`), a DEFLATE stream cut short and a damaged Zstandard
  payload hand over by pulling what `zuar_archive_stream()` hands its sink
  at the same chunk, in `test-pull.R` and `ctest/test_capi.c`.
- A DEFLATE member larger than tinfl's 32 KiB window, at pieces that
  cross it and do not divide it, against the bytes written, in
  `test-pull.R` and `ctest/test_capi.c` (`zip-window.zip`).
- Limits through the pull path at limit − 1, limit and limit + 1:
  `max_member` for every format (`test-capi.R`), `max_ratio` and
  `max_total` (`test-pull.R`), `max_member` from C (`ctest/test_capi.c`).
- Lifecycle, in `ctest/test_capi.c`: read after the end, read after
  close, close twice, two members of one archive open at once and
  interleaved with `zuar_archive_read()`, members of two archives, the
  archive closed while a member is open, a refused open leaving `NULL`,
  the table's three new entries.
- Fuzz: `tools/fuzz/zip.c`'s oracle adds that the pull reader, at piece
  sizes from the input, agrees with the push stream (status, a prefix of
  its bytes, all of them on success, short pieces only at the end).

**Exit criteria.**

- `revdep.yaml` green against the `zuxlsx` branch.
- Every `**Tests.**` line exists, compares against its oracle and was seen
  to fail.
- Full-profile run green on the pull request.

**Design.** [§3](design.md#3-position-in-the-zu-family),
[§5](design.md#5-public-api-proposed) the pull reader,
[§11](design.md#11-acceptance-criteria-for-v010) criterion 4.

**Done (2026-12-03).** As written, with the pull reader the maintainer
chose when zuxlsx's xlsxio could not be served by the push stream. zuxlsx's
branch is `zuarchive-backend`, with a draft pull request
([zuxlsx#133](https://github.com/pedrobtz/zuxlsx/pull/133)) that stays
open until zuarchive is on CRAN. Recorded:

- The gctorture wide step went from 1200 to 1600: `test-pull.R` takes
  about twice `test-capi.R`'s time under gctorture (154 s against 81 s
  locally at 1200), and Stage 7's last run already took 392 s of the
  10-minute budget. No test is skipped under gctorture.
- The first full run (ef44941) found two fuzz inputs, both kept in
  `fixtures/fuzz/`. `zstd-cut-*.zip`: the pull reader decoded method 93
  in the caller's pieces, so a damaged member handed over more in pieces
  of 7 than unchunked; it now decodes 32 KiB windows, as the push stream
  did (the reader was wrong; `test-pull.R` holds every refused member's
  chunkings to one another). `zstd-window-*.tar.zst`: two empty zstd
  frames, one claiming a 40 MiB window; the reader, like `zstd -d`, reads
  an empty tar, and `tools/fuzz/tar.c`'s own decoder refused it because
  zukomp's `max_output` lowers the window ceiling to 8 MiB (the oracle was
  wrong; it now decodes with no `max_output` and bounds the output
  itself, as the reader does; `test-codecs.R`).
- `revdep.yaml` runs on pull requests that touch what a consumer compiles
  or links, weekly (Saturday 15:17 UTC) and on dispatch, and honours the
  CI labels.
- zuarchive keeps comparing names byte for byte; zuxlsx resolves OPC part
  names and Compound File stream names case-insensitively itself, over
  `zuar_archive_entry_at()`. One behaviour of zuxlsx changes: a Compound
  File whose root sibling ids loop, which zuxlsx's `cfb.c` read around, is
  malformed in zuarchive ([MS-CFB] 2.6.4 requires a red-black tree), and
  zuarchive's check was not loosened.
- Paths (the maintainer's choice, design §5): `zuar_archive_open_path()`
  takes UTF-8 on every system and opens it with `_wfopen()` on Windows, as
  miniz did, so zuxlsx keeps opening workbooks whose path is outside the
  code page under R 4.1; an ill-formed UTF-8 path is `ZUAR_E_ARG`. Every
  open, create and directory call in the core follows the same rule
  (`src/core/zuar_fs.h`), and the R glue passes UTF-8 on Windows. Tested
  by a Greek and CJK path through `archive_open()`, `archive_write()`,
  `archive_extract()` and the C interface (`test-open.R`) and by ctest's
  UTF-8 path tests; only a Windows leg running R before 4.2 shows the
  difference `_wfopen()` makes.

## Stage 9 — Assurance

**Issue.** [#11](https://github.com/pedrobtz/zuarchive/issues/11), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `quick`.

**Goal.** Every check the declared kinds require is wired, every row of
`.agents/assurance.md` is filled, and the gaps that remain are known.

**Work.**

- `mutation.yaml` on a schedule over `ctest/`.
- Read the mutation survivors, the fuzz-reach gap lists and the native
  coverage gaps; file the ones that show a missing oracle as issues.

**Done (2026-12-03).** `mutation.yaml` mutates all nine files of
`src/core/` against one binary running both C suites (`make -C ctest
mutation`): 2143 mutants in about seven minutes. The native coverage and
fuzz-reach lists, read against the C suite's own coverage, gave four
missing oracles, each fixed here with its test (#37, #38, #39, #40). The
I/O failure paths (#41), the writers' interrupt tick (#42) and the
mutation survivors' triage (#43) are under "After 0.1.0". #28, a macOS
crash under allocation failure, is in zukomp's miniz
([pedrobtz/zukomp#180](https://github.com/pedrobtz/zukomp/issues/180)).
Deviation: the stage planned no new tests; the four small gaps got theirs
here rather than issues of their own.

**Tests.**

- None new by design: each survivor or gap that needs a test becomes an
  issue, fixed here or moved under "After 0.1.0" with a reason.

**Exit criteria.**

- `assurance.yml` green.
- Every remaining `gap #<issue>` closed or moved under "After 0.1.0" with
  a reason.

**Design.** [§7](design.md#7-testing-and-validation).

## Stage 10 — Full CI

**Issue.** [#12](https://github.com/pedrobtz/zuarchive/issues/12), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `full` (always).

**Goal.** The full r-actions profile is green on the default branch's code.

**Work.**

- Run the full profile (`full-ci`) and fix what it finds: valgrind, ASan,
  every platform leg, `nosuggests`, `nold`, cran-special.
- Dispatch gctorture at step 100 on the branch and fix what it finds, with
  any open `gctorture` issue.

**Done (2026-12-03).** The full set dispatched on `main` (375f18d) found
one failure: valgrind was cancelled at its 60-minute limit inside the
test step (run 47116660690; 44 minutes at Stage 7, 47 at Stage 8). The
cost was not the C: profiled locally, 98% of `test-pull.R`'s time was
testthat's own per-expectation work (waldo's comparison set-up, a
temporary directory and a locale change per expectation), and five
loops of differential tests made 12,000 of the suite's 18,000
expectations. Those loops (`test-pull.R`, `test-capi.R`, `test-cfb.R`'s
size classes, `test-zip-read.R`'s truncations) now gather a record per
member, piece size or cut and compare them in one expectation per
fixture, member or stream: the same comparisons, every one of them
seen failing with the record that differs named, and the suite's
expectations down to about 6,000 and its local time by half. Nothing
is skipped under valgrind that was not before, and valgrind keeps its
60-minute limit: its check step took 34 minutes on #45 (fe1125f). Step-100 gctorture on the same commit was green
(run 47116686370) but took 113 of its job's 150 minutes; the same
per-expectation cost was most of that time, so it gains as much.

The roadmap's `nosuggests` and `nold` had never run: both are off by
default in `r-cmd-check.yml`, so the full profile skipped them. They are
on now, and `tests/testthat.R` skips the suite when testthat or withr is
missing, as CRAN's NOSUGGESTS flavor needs.

**Tests.**

- Each fix carries the test that would have caught it.

**Exit criteria.**

- A full-profile run green on the pull request, a dispatched one green on
  the merge commit, and a dispatched step-100 gctorture run green on the
  pull request's last commit.

**Design.** [§11](design.md#11-acceptance-criteria-for-v010).

## Stage 11 — v0.1.0 readiness

**Issue.** [#13](https://github.com/pedrobtz/zuarchive/issues/13), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `full` (always).

**Goal.** The package is versioned and documented for submission.

**Work.**

- `Version: 0.1.0` and the matching `NEWS.md` heading.
- `cran-comments.md` listing the r-actions CI legs as test environments.
- No `Remotes`; `LinkingTo: zukomp (>= <the CRAN release carrying
  zukomp#173 and #174>)`.
- The Get started vignette evaluated, with its output (`pkg-docs`).
- `urlchecker::url_check()` and `spelling::spell_check_package()` clean.

**Deviation (2026-12-03).** `Remotes: pedrobtz/zukomp` stays, and
`LinkingTo: zukomp (>= 0.2.0)` is not raised. The CRAN release carrying
zukomp#173 and #174 does not exist yet: CRAN has zukomp 0.2.0, without
`zukomp_static_api()` or the ZIP writer in `libzukomp.a`, and zukomp's
next release, v0.3.0 (pedrobtz/zukomp#171), is unreleased. Before the
CRAN submission, once zukomp 0.3.0 is on CRAN, `DESCRIPTION` changes to
`LinkingTo: zukomp (>= 0.3.0)` with no `Remotes`; the
[CRAN-submission issue](https://github.com/pedrobtz/zuarchive/issues/15)
carries the step. Until then `configure` refuses a `libzukomp.a` without
the ZIP writer or `zukomp_static_api()` with a message saying how to get
one that has them, so an older zukomp fails at install with that message,
not at link or load time.

**Tests.**

- The vignette's calls run and their output agrees with the prose around
  them.

**Exit criteria.**

- A full-profile r-actions run green on the merge commit.

**Design.** [§11](design.md#11-acceptance-criteria-for-v010).

## Stage 12 — Review

**Issue.** [#14](https://github.com/pedrobtz/zuarchive/issues/14), sub-issue of
[v0.1.0](https://github.com/pedrobtz/zuarchive/issues/1).

**CI.** `full` (always).

**Goal.** The release candidate is reviewed twice, and only the submission
is left.

**Work.**

1. **Critical review**: `pkg-critical-review` (code, tests, style). Its
   blocking and required findings become sub-issues of this stage's issue,
   fixed together in one pull request that closes each of them.
2. **CRAN review**: `pkg-cran-review`, after those fixes, every FAIL and
   WARN resolved.

**Tests.**

- Each finding's fix carries the test that would have caught it.

**Exit criteria.**

- Every blocking and required review issue closed, the `pkg-cran-review`
  table clean, `NEWS.md` reflecting any user-visible fix, and a
  full-profile run green on the default branch, whose head becomes the
  release commit. The review skills close this stage's issue.

**Design.** [§11](design.md#11-acceptance-criteria-for-v010).

## After 0.1.0

- [§2](design.md#2-scope) "Later": CFB write, encrypted ZIP read, tar
  sparse files. Not needed by any 0.1.0 consumer.
- [§3](design.md#3-position-in-the-zu-family): `zuxlsx` released on
  zuarchive. Waits on zuarchive being on CRAN.
- [§1.3](design.md#13-the-admission-test): `anydoc`, `zufmi`, `zuxbrl`,
  `zak` and `dastash` as consumers. Their own roadmaps.
- [§7](design.md#7-testing-and-validation), from Stage 9:
  - [#41](https://github.com/pedrobtz/zuarchive/issues/41), read and write
    failures of the C library injected on the path routes. Needs a
    fault-injection harness; the paths already return an error class
    whatever the cause.
  - [#42](https://github.com/pedrobtz/zuarchive/issues/42), interrupting
    a long write. Needs a seam into the writers' tick; the unwind it
    would test is the one `archive_stream()`'s callbacks exercise.
  - [#43](https://github.com/pedrobtz/zuarchive/issues/43), the C suite's
    mutation survivors judged against the R suite's oracles. A C replay
    of the fixtures' expectations, so the report reads; the behaviour is
    checked by the R suite already.
  - [#28](https://github.com/pedrobtz/zuarchive/issues/28), miniz's
    `mktime()` crashing on macOS when an allocation inside it fails. The
    call is in `libzukomp.a`; fixed there
    ([pedrobtz/zukomp#180](https://github.com/pedrobtz/zukomp/issues/180)),
    zuarchive takes it by raising `LinkingTo: zukomp (>= …)`.

## Prerequisites in other repositories

- [pedrobtz/zukomp#174](https://github.com/pedrobtz/zukomp/issues/174),
  the miniz ZIP writer in `libzukomp.a`, blocks Stage 3
  ([D1](design.md#10-decisions)).
- [pedrobtz/zukomp#173](https://github.com/pedrobtz/zukomp/issues/173),
  the codecs in `libzukomp.a`, blocks Stage 6
  ([D6](design.md#10-decisions)).
- A zukomp release on CRAN carrying both blocks the CRAN submission:
  `Remotes` is dropped and `LinkingTo: zukomp (>= 0.3.0)` raised once
  zukomp 0.3.0 (pedrobtz/zukomp#171) is on CRAN, as a step of the
  [CRAN-submission issue](https://github.com/pedrobtz/zuarchive/issues/15)
  (moved from Stage 11, 2026-12-03; see its deviation).
