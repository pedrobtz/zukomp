# Assurance

How this package meets the shared `assurance.md` rules. CI checks this
file (r-actions `assurance.yml`), so keep the headings and table
columns as they are.

- **Statuses:** a cell is a fact, `gap #<issue>` or `n/a: <reason>`.
- **Kinds:** delete the ones that do not apply.
- **Tables:** delete a table only when no kind requires it. Delete the
  example rows.

## Kinds

`compiled` `untrusted-input` `spec` `lifecycle` `emits`

## Required checks

`Where` names the workflow file under `.github/workflows/` that runs the
check. Add `(own)` when that workflow is the package's own rather than a
call to r-actions.

| Check         | Status  | Where              |
| ------------- | ------- | ------------------ |
| sanitizers    | done    | native-checks.yaml |
| valgrind      | done    | native-checks.yaml |
| rchk          | done    | native-checks.yaml |
| gctorture     | done    | gctorture.yaml     |
| analyzers     | done    | native-checks.yaml |
| alloc-failure | gap #17 |                    |
| mutation      | gap #18 |                    |
| fuzz          | gap #19 |                    |
| fuzz-reach    | gap #20 |                    |

## Boundaries

One row per boundary the package crosses. An oracle knows the answer:

- a conformance suite or test vectors;
- a reference implementation;
- a round trip;
- equivalent inputs compared;
- the bytes the other side received.

"No crash" is not an oracle.

<!-- markdownlint-disable MD013 -->
| Boundary                         | Oracle                                                                  | Carried by |
| -------------------------------- | ----------------------------------------------------------------------- | ---------- |
| Format detection (magic numbers) | the magic numbers as APPNOTE.TXT 4.3.7/4.3.16, POSIX ustar, GNU tar and [MS-CFB] 2.2 state them; files from reference writers (`zip::zip()`, `utils::tar()`, system GNU tar or bsdtar); path and raw routes compared | test-format.R |
| ZIP, tar and Compound File (all) | reference readers and writers (`zip`, `utils`, system tar), round trips | gap #21    |
<!-- markdownlint-enable MD013 -->

## Objects

One row per object that outlives the call that made it. "Sequences" is
the test of its out-of-order use (abort then read, use after end, use
after free). The guard columns name the test, or say why the guard
cannot apply.

<!-- markdownlint-disable MD013 -->
| Object         | Sequences | Fork    | Unwind  | Owner   |
| -------------- | --------- | ------- | ------- | ------- |
| archive handle | test-handle.R: raw vector dropped then `gc()`; caller's vector changed after open; `serialize()` and `saveRDS()` round trips raise `zuarchive_error`; foreign pointer with the class; release then use; release twice then `gc()`; path file replaced (same and other format), emptied, deleted and restored; forced format; working directory changed | test-handle.R "a forked child uses the handle": no descriptor, lock or PID is held between calls, so a child has a private copy of plain memory | no R allocation while C holds `malloc` memory or a `FILE*`: the pointer and its finalizer exist before the handle (`zuarchive_open()`), `zuar_read_head()` opens and closes within the call, and conditions are raised in R after C returns; valgrind leak check in native-checks.yaml | the external pointer owns the `zuar_handle` and frees it in an idempotent finalizer (`onexit = TRUE`); R owns the raw vector, kept alive by the pointer's protected slot; the handle owns its copy of the path |
<!-- markdownlint-enable MD013 -->

## Limits

One row per limit the package enforces. "Straddled by" is the test of
`limit - 1`, `limit` and `limit + 1` on every path that reaches it.

| Limit                    | Unit                 | Straddled by |
| ------------------------ | -------------------- | ------------ |
| Format detection window  | bytes read from the start of a file (512) and needed for each magic number (ustar 263, GNU 265) | test-format.R: "a path and its bytes give the same answer" (511, 512, 513), "a tar magic number cut short" (262/263/264, 264/265/266) |
| `archive_limits()` (all) | per limit, design §6 | gap #23      |
