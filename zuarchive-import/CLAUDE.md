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
codecs in `zukomp` (`LinkingTo: zukomp`, no `Imports`) and exposes a C API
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

Only the shared commands so far.

## Architecture

To be written as stages land; see [`.agents/design.md`](.agents/design.md)
§4. The scaffold set up a C layer (`src/zuarchive.c`, registered through
`useDynLib(.registration = TRUE)`).

## Invariants that are easy to break

- **No `Imports`** (design D5). Linking consumers must never load the R
  package.
- **No vendored symbol exported.** miniz is compiled with hidden visibility,
  as in `zukomp/src/Makevars`; an exported `mz_` symbol from `zuarchive.so`
  or from a consumer linking the static archive clashes with `zukomp`.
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

Calls the shared r-actions workflows `r-cmd-check.yml`, `coverage.yml` and
`cran-release.yml`, plus the scaffold's own `pkgdown.yaml` for the site.

## Vendored native code

miniz (MIT), the copy `zukomp` already pins, for ZIP (design D1). Pinned
version, local patches and where the pin lives while both packages carry it
(design §12): to fill in when it is vendored.
