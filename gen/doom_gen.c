/* doom_gen.c - seeded random level generator for NanoTensor
 * Doom: Infinite. Pure C, no dependencies beyond libc.
 *
 * This is the batch command line front end over genlib.c,
 * which holds the generation core (PRNG, construction,
 * verification gate, palette tables) shared with the game
 * itself: the game calls gen_produce() to manufacture the
 * next level at run time, with the same stream discipline,
 * so a level produced in game is byte-identical to the same
 * (seed, index) produced here. See genlib.c and GEN.md.
 *
 * Every emitted level is guaranteed by construction AND by
 * proof (see genlib.c), and this tool adds the final check:
 * after writing, the file is re-read from disk and verified
 * again on the final bytes.
 *
 * Usage:
 *   doom_gen --seed N [--count K] [--outdir DIR]
 *            [--size WxH] [--max-tries T]
 *   --seed is required (decimal or 0x-prefixed). Without --size,
 *   each level's W and H are drawn from the stream in [10,16].
 *
 * Build: cc -O2 -std=gnu11 -o doom_gen doom_gen.c genlib.c
 * Direction by JD. Lab implementation, Dec 4, 2026. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include "genlib.h"

/* Verify a level file on disk, on its final bytes: extract the
 * grid the same way doom_verify does (the first maximal run of
 * >= 4 equal-length rows made only of grid symbols), then run
 * the same checks. Returns GEN_V_OK, or -1 on IO/parse failure,
 * or a GEN_V_ code. */
#define VF_MAXLINES 512
#define VF_MAXLINE  1024
static char vf_lines[VF_MAXLINES][VF_MAXLINE];

static int vf_is_sym(char c)
{
    return c == '#' || c == '.' || c == 'S' || c == 'X' || c == 'K' ||
           c == 'D' || c == 'E' || c == 'H' || c == 'A' || c == 'R' ||
           c == '*';
}

static int vf_row_len(const char *s)
{
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' ||
                     s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    if (n == 0) return -1;
    {
        int i;
        for (i = 0; i < n; i++) if (!vf_is_sym(s[i])) return -1;
    }
    return n;
}

static int verify_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    int nl = 0, i, best_start = -1, best_rows = 0, best_w = 0;
    char g[GEN_MAXCELLS];
    if (!f) return -1;
    while (nl < VF_MAXLINES && fgets(vf_lines[nl], VF_MAXLINE, f)) nl++;
    fclose(f);
    for (i = 0; i < nl; i++) {
        int w = vf_row_len(vf_lines[i]);
        int j;
        if (w < 4) continue;
        j = i;
        while (j < nl && vf_row_len(vf_lines[j]) == w) j++;
        if (j - i > best_rows) { best_rows = j - i; best_start = i; best_w = w; }
        i = j - 1;
    }
    if (best_start < 0 || best_rows < 4 || best_w > GEN_MAXDIM ||
        best_rows > GEN_MAXDIM)
        return -1;
    {
        int x, y;
        for (y = 0; y < best_rows; y++)
            for (x = 0; x < best_w; x++)
                g[y * best_w + x] = vf_lines[best_start + y][x];
    }
    return gen_verify_grid(g, best_w, best_rows, 1);
}

static int write_file(const char *path, const char *buf, int len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    if (len > 0 && fwrite(buf, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        return -1;
    }
    if (fclose(f) != 0) return -1;
    return 0;
}

/* ---------------- main ---------------- */

static void usage(const char *argv0)
{
    fprintf(stderr,
        "usage: %s --seed N [--count K] [--outdir DIR]\n"
        "          [--size WxH] [--max-tries T]\n", argv0);
}

/* Strict whole-string integer parse: 0 ok, -1 on any junk. */
static int parse_u64(const char *s, uint64_t *out)
{
    char *end = NULL;
    unsigned long long v;
    if (!s || !*s) return -1;
    v = strtoull(s, &end, 0);
    if (end == s || *end != 0) return -1;
    *out = (uint64_t)v;
    return 0;
}

static int parse_pos(const char *s, int *out)
{
    uint64_t v;
    if (parse_u64(s, &v) != 0 || v < 1 || v > 1000000) return -1;
    *out = (int)v;
    return 0;
}

int main(int argc, char **argv)
{
    uint64_t seed = 0;
    int have_seed = 0, count = 1, max_tries = GEN_DEF_TRIES;
    int fixed_size = 0, fw = 0, fh = 0;
    const char *outdir = "levels";
    int i, produced = 0;
    long total_attempts = 0;
    int size_counts[GEN_MAXDIM + 1][GEN_MAXDIM + 1];
    int fam_counts[GEN_NFAM];
    int secret_levels = 0;

    memset(size_counts, 0, sizeof size_counts);
    memset(fam_counts, 0, sizeof fam_counts);

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            if (parse_u64(argv[++i], &seed) != 0) {
                fprintf(stderr, "doom_gen: bad --seed value\n");
                return 2;
            }
            have_seed = 1;
        } else if (strcmp(argv[i], "--count") == 0 && i + 1 < argc) {
            if (parse_pos(argv[++i], &count) != 0) {
                fprintf(stderr, "doom_gen: bad --count value\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--outdir") == 0 && i + 1 < argc) {
            outdir = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            const char *s = argv[++i];
            char *end = NULL, *end2 = NULL;
            long w = strtol(s, &end, 10);
            long h = 0;
            if (end && *end == 'x') h = strtol(end + 1, &end2, 10);
            if (!end2 || *end2 != 0 ||
                w < 10 || w > GEN_MAXDIM || h < 10 || h > GEN_MAXDIM) {
                fprintf(stderr, "doom_gen: --size must be WxH with both in [10,%d]\n",
                        GEN_MAXDIM);
                return 2;
            }
            fixed_size = 1; fw = (int)w; fh = (int)h;
        } else if (strcmp(argv[i], "--max-tries") == 0 && i + 1 < argc) {
            if (parse_pos(argv[++i], &max_tries) != 0) {
                fprintf(stderr, "doom_gen: bad --max-tries value\n");
                return 2;
            }
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (!have_seed) { usage(argv[0]); return 2; }
    if (count < 1) { fprintf(stderr, "doom_gen: --count must be >= 1\n"); return 2; }
    if (max_tries < 1) { fprintf(stderr, "doom_gen: --max-tries must be >= 1\n"); return 2; }

    if (mkdir(outdir, 0777) != 0) {
        /* fine if it already exists; write errors will surface */
    }

    for (i = 0; i < count; i++) {
        gen_level_t gl;
        int verdict;
        char path[1024];

        verdict = gen_produce(seed, i, fixed_size ? fw : 0,
                              fixed_size ? fh : 0, max_tries, &gl);
        total_attempts += gl.attempts;
        if (verdict != GEN_V_OK) {
            fprintf(stderr,
                "doom_gen: level %d failed after %d attempts (last verdict %s); "
                "batch aborted, %d levels already written\n",
                i, gl.attempts, gen_verify_name(verdict), produced);
            return 1;
        }

        if (snprintf(path, sizeof path, "%s/gen_s%llu_i%03d_%dx%d.txt",
                     outdir, (unsigned long long)seed, i, gl.w, gl.h) >= (int)sizeof path) {
            fprintf(stderr, "doom_gen: path too long\n");
            return 1;
        }
        if (write_file(path, gl.text, gl.len) != 0) {
            fprintf(stderr, "doom_gen: cannot write %s\n", path);
            return 1;
        }
        /* proof on the final bytes */
        {
            int fv = verify_file(path);
            if (fv != GEN_V_OK) {
                fprintf(stderr,
                    "doom_gen: POST-WRITE VERIFICATION FAILED for %s (%s); "
                    "removing it\n", path, fv < 0 ? "PARSE/IO" : gen_verify_name(fv));
                remove(path);
                return 1;
            }
        }
        size_counts[gl.w][gl.h]++;
        fam_counts[gl.family]++;
        if (gl.secrets > 0) secret_levels++;
        produced++;
        printf("level %d: %s (%dx%d, %s%s, %d attempt%s)\n",
               i, path, gl.w, gl.h, gen_family_name(gl.family),
               gl.secrets > 0 ? ", secret" : "", gl.attempts,
               gl.attempts == 1 ? "" : "s");
    }

    printf("batch report\n");
    printf("  seed: %llu\n", (unsigned long long)seed);
    printf("  requested: %d\n", count);
    printf("  produced: %d\n", produced);
    printf("  total attempts: %ld (discards: %ld)\n",
           total_attempts, total_attempts - produced);
    printf("  sizes:");
    {
        int w, h, any = 0;
        for (w = 10; w <= GEN_MAXDIM; w++)
            for (h = 10; h <= GEN_MAXDIM; h++)
                if (size_counts[w][h]) {
                    printf(" %dx%d:%d", w, h, size_counts[w][h]);
                    any = 1;
                }
        if (!any) printf(" none");
        printf("\n");
    }
    printf("  families:");
    {
        int f;
        for (f = 0; f < GEN_NFAM; f++)
            printf(" %s:%d", gen_family_name(f), fam_counts[f]);
        printf("\n");
    }
    printf("  levels with a secret nook: %d\n", secret_levels);
    return 0;
}
