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

Scaffolded 2026-12-02 with `create-pkg.sh`; no functionality yet. The
roadmap in [`.agents/roadmap.md`](.agents/roadmap.md) takes it to v0.1.0.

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
```

`tools/ci-run-tests.R` runs the installed package's tests in its namespace,
shuffled, with the seed printed; `tests/testthat.R` shuffles the same way
under `R CMD check`. Test helpers therefore live in `helper-*.R`, never at
file scope between `test_that()` calls.

## Architecture

To be written as stages land; see [`.agents/design.md`](.agents/design.md)
§4. The scaffold set up a C layer (`src/zuarchive.c`, registered through
`useDynLib(.registration = TRUE)`).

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

None yet: no conformance corpus, helpers or runtime figure. Design §7 plans
round trips against `utils`, `zip` and system tar, the Go and Info-ZIP
corpora, differential reads, and `zufuzz` harnesses.

## Continuous integration

Every caller is a call to a shared r-actions workflow (`@v1`; the
write-token callers pinned to the commit of `v1.48.1`):

- `R-CMD-check.yaml`: `r-cmd-check.yml`, quick on pull requests, full on
  the weekly schedule, on dispatch and under `full-ci`; the full profile
  adds a Windows R-devel runner to the shared four.
- `native-checks.yaml`: `valgrind.yml`, `lto.yml`, `rchk.yml`,
  `analyzers.yml`, `cran-special.yml`; `sanitizers.yml` (ASan and UBSan)
  joins in Stage 1 with the first real C (#25).
- `gctorture.yaml`: `gctorture.yml`, the wide step under a 10-minute budget
  on pull requests, step 20 daily and on dispatch; a red scheduled run
  keeps a `gctorture` issue open.
- `coverage.yaml`: `coverage.yml` with `native: true`, running
  `tools/ci-run-tests.R` over the instrumented install.
- `assurance.yaml`: `assurance.yml` with `ungated-jobs: fail`, holding
  `.agents/assurance.md` and the package's own workflows to the shared
  rules.
- `cran-release.yaml`: `cran-release.yml`.
- `pkgdown.yaml`: the scaffold's own site build.

The weekly slot is Saturday 15:00 UTC (R-CMD-check :07, native-checks :27,
coverage :47, assurance :57).
