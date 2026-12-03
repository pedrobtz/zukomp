/* The mutation build's one test binary (make -C ctest mutation; roadmap
 * Stage 9, .github/workflows/mutation.yaml). test_core.c and test_capi.c
 * are compiled with their main() renamed, and this runs both, so Mull
 * judges each mutant of src/core/ against the whole C suite at once: with
 * two binaries, a mutant one of them never reaches would be reported as
 * surviving there even when the other kills it.
 *
 * Mull runs mutants side by side, and both suites write files of fixed
 * names (zuar-ctest.bin, zuar_ctest_root, ctest-*.zip) into TMPDIR and the
 * working directory. Each run therefore gets a directory of its own, made
 * here, as its TMPDIR and working directory, so two mutants never meet in
 * one file. The fixtures are found by the absolute path the Makefile gives
 * test_capi.c (ZUAR_FIXTURES). POSIX only: Mull runs on Linux. Exit status
 * 0 when every check of both suites passes. */
#define _POSIX_C_SOURCE 200809L
/* macOS declares mkdtemp() under strict POSIX only with this. */
#define _DARWIN_C_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int zuar_test_core_main(void);
int zuar_test_capi_main(void);

int main(void)
{
    const char *base = getenv("TMPDIR");
    char dir[4096];
    int core, capi;

    if (base == NULL || base[0] == '\0') {
        base = "/tmp";
    }
    if (snprintf(dir, sizeof dir, "%s/zuar-mutation-XXXXXX", base) >=
            (int)sizeof dir ||
        mkdtemp(dir) == NULL || setenv("TMPDIR", dir, 1) != 0 ||
        chdir(dir) != 0) {
        fprintf(stderr, "zuar_mutation: cannot set up a private directory\n");
        return 2;
    }
    core = zuar_test_core_main();
    capi = zuar_test_capi_main();
    /* Removed when the suites left it empty, as they do when they pass; a
     * mutant may leave anything in it, and the runner is thrown away. */
    if (chdir("/") == 0) {
        rmdir(dir);
    }
    return core == 0 && capi == 0 ? 0 : 1;
}
