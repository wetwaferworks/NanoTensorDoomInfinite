/* genlib.h - seeded random level generation for NanoTensor
 * Doom: Infinite, as a callable library.
 *
 * This is the generation core of doom_gen.c, extracted so the
 * game itself can manufacture the next level at run time with
 * exactly the same stream discipline, construction guarantee
 * and verification gate as the batch tool. See GEN.md and the
 * header comment in genlib.c for the full design.
 *
 * Determinism: splitmix64, pure uint64 arithmetic. Level index
 * i of a seed depends only on (seed, i). */
#ifndef GENLIB_H
#define GENLIB_H

#include <stdint.h>
#include <stddef.h>

#define GEN_MAXDIM 16
#define GEN_MAXCELLS (GEN_MAXDIM * GEN_MAXDIM)
#define GEN_DEF_TRIES 1000

/* ---------------- PRNG: splitmix64 ---------------- */

typedef struct { uint64_t s; } gen_rng_t;

uint64_t gen_rng_next(gen_rng_t *r);
/* uniform in [0, n), n >= 1, rejection sampled (deterministic) */
uint32_t gen_rand_below(gen_rng_t *r, uint32_t n);

/* ---------------- verifier (mirrors doom_verify.c) ----------
 * Returns GEN_V_OK on PASS, or a nonzero code naming the
 * failure. strict != 0 adds the generator's load-bearing rule:
 * the exit must NOT be reachable with doors closed. */
enum {
    GEN_V_OK = 0, GEN_V_NO_START, GEN_V_MULTI_START, GEN_V_NO_EXIT,
    GEN_V_MULTI_EXIT, GEN_V_NO_KEY, GEN_V_NO_DOOR,
    GEN_V_KEY_LOCKED_AWAY, GEN_V_EXIT_UNREACHABLE,
    GEN_V_DOOR_NOT_LOADBEARING
};

int gen_verify_grid(const char *g, int W, int H, int strict);
const char *gen_verify_name(int v);

/* ---------------- layout families (Phase D) -----------------
 * Every level belongs to one layout family, drawn per level
 * from the level's own stream. All families honour the same
 * invariants: key reachable with doors locked, exit reachable
 * with doors open, exit NOT reachable with doors locked (the
 * door is load-bearing). */
enum {
    GEN_FAM_SPINE = 0, /* one wall spine, door is its only gap */
    GEN_FAM_LOOP  = 1, /* ring corridor around a central core */
    GEN_FAM_ROOMS = 2  /* rooms joined by corridors */
};
#define GEN_NFAM 3

const char *gen_family_name(int f);

/* ---------------- one produced level ---------------- */

typedef struct {
    char text[4096]; /* header + grid, NUL terminated */
    int len;         /* strlen of text */
    int w, h;        /* final grid dimensions (after any transpose) */
    int attempts;    /* generation attempts consumed (1 = first try) */
    int family;      /* GEN_FAM_ code of the layout family */
    int secrets;     /* secret nooks attached (0 or 1, Phase D) */
    char wall[16];   /* palette names as written in the header */
    char door[16];
    char enemy[16];
} gen_level_t;

/* Produce the level for (seed, index), with the exact stream
 * discipline of the doom_gen batch tool: the per-level stream
 * depends only on (seed, index). fw and fh fix the grid size
 * when both are in [10, GEN_MAXDIM]; pass 0 for both to draw
 * the size from the stream. max_tries bounds generation
 * attempts. Returns GEN_V_OK on success (out is filled and the
 * grid has passed the strict internal verification), otherwise
 * a GEN_V_ code and out is not usable. */
int gen_produce(uint64_t seed, int index, int fw, int fh,
                int max_tries, gen_level_t *out);

/* ---------------- difficulty scaling (the menu round) ------
 * The dealt dressing counts scale: enemies by the density
 * scale, health/ammo/armor by the pickup scale. The scales
 * are process-global generation parameters, set by the game
 * before producing a level (game.c sets them per level, with
 * the difficulty ramp applied); tools that never call this
 * run at 1.0 forever. Scaling consumes NO stream: the counts
 * are drawn exactly as always and then scaled by rounding
 * (half up), so at 1.0 the produced bytes are the shipped
 * generator's, unchanged, and at any other scale the layout,
 * the palette and the placement order are the same level
 * wearing more or fewer teeth. Entities never block a cell
 * for the verifier, so scaling cannot change a verdict. */
void gen_set_scales(double density_scale, double pickup_scale);

#endif
