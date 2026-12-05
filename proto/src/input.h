/* input.h - the tick-indexed input record: the ONLY input the
   simulation ever consumes (P3, Dec 4, 2026).
 *
 * Before this module, each interactive front end kept its own
   private latch of doubles, and the mouse path lived entirely
   outside any record: a human session could not be replayed.
   Now every front end (Win32, X11, the headless drivers) feeds
   one shared latch, and every tick consumes one tick_input_t:
 *
 *   - the key-derived fields (fwd, strafe, turn, speed) are
 *     stored QUANTIZED, in milli-units (1000 = 1.0). The key
 *     states a sampler can produce are already discrete (a key
 *     is down or it is not; speed is walk 3.2 or run 5.4), and
 *     1000 milli-units represent every one of them exactly:
 *     3200/1000.0 is the same double as the literal 3.2, so the
 *     quantization changes no arithmetic.
 *   - the mouse fields are the raw counts themselves (already
 *     integers): the counts a tick consumed, drained from the
 *     latch by that tick and by no other.
 *   - fire is 0 or 1.
 *
 * The latch discipline is the Timing Handshake pattern the
 * front ends already used: input is sampled at the BEGINNING
 * of the main loop and again at the END of it; a sample
 * replaces the key fields and adds any raw mouse counts the OS
 * delivered since the last sample; a tick consumes the latch
 * exactly as it stands at the tick boundary, in the order
 * fire, mouse, keyboard turn, move (the headless scripted
 * driver's order).
 *
 * RECORD AND REPLAY: a session's consumed ticks can be written
 * to a text record (input_record_*) and replayed through the
 * headless driver (--replay), which feeds the records back
 * through input_apply_tick one tick at a time. Because the sim
 * sees nothing but tick_input_t, the replay is the session:
 * the P3 proof (--inputtest) drives a synthetic live session
 * through the sampler and latch, records it, replays it, and
 * the two event logs are byte-identical.
 *
 * Record format (text, one line per tick):
 *   # NanoTensor Doom: Infinite input record v1
 *   # rate 256
 *   seed 1337            (or: level <path>)
 *   <tick> <fwd_m> <strafe_m> <turn_m> <speed_m> <fire> <mdx> <mdy>
 * Tick indices are sequential from 0; the reader stops at end
 * of file. Comment lines start with #. */
#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>
#include <stdio.h>
#include "game.h"

typedef struct {
    int32_t fwd_m;    /* milli-units: -1000, 0, 1000 */
    int32_t strafe_m; /* milli-units */
    int32_t turn_m;   /* milli-units */
    int32_t speed_m;  /* milli-units: 3200 walk, 5400 run */
    int32_t fire;     /* 0 or 1 */
    int32_t mdx;      /* raw mouse counts consumed by this tick */
    int32_t mdy;
} tick_input_t;

/* Radians per raw mouse count, yaw and pitch (presentation
   constants of the mouse look, shared so every path converts
   counts the same way). */
#define INPUT_MOUSE_SENS 0.0025
#define INPUT_PITCH_LIMIT 1.35 /* radians, either way */

int32_t input_quantize(double v);   /* v -> milli-units */
double  input_unquantize(int32_t m);

/* The latch: key fields from the latest sample, mouse counts
   accumulated across samples until a tick drains them. */
typedef struct {
    tick_input_t cur;
} input_latch_t;

void input_latch_reset(input_latch_t *l);

/* One sample: keys (only its key fields are read) replaces the
   latch's key fields; acc_dx/acc_dy are the raw mouse counts
   delivered since the previous sample and are added to the
   latch's pending mouse counts. */
void input_latch_sample(input_latch_t *l, const tick_input_t *keys,
                        long acc_dx, long acc_dy);

/* Consume one tick's effective input: the latch as it stands,
   with its pending mouse counts drained (the returned record
   carries them; the latch's are zeroed, so no count is ever
   applied by two ticks). */
tick_input_t input_latch_consume(input_latch_t *l);

/* Apply one tick of effective input to the game: fire first,
   then the mouse (yaw, and pitch, which is presentation only),
   then the keyboard turn, then the move through game_tick.
   This is the exact body every front end used to inline. */
void input_apply_tick(game_t *g, const tick_input_t *in);

/* --- the record --- */

/* Write the record header. seed_mode != 0 writes "seed <n>",
   otherwise "level <path>". Returns 0 on success. */
int input_record_header(FILE *fp, int seed_mode, uint64_t seed,
                        const char *level_path);
/* The header with a difficulty: at a non-STANDARD difficulty
   the four parameters ride in a "# difficulty ..." comment
   line (see input.c), so the run replays under its own
   settings; at STANDARD the output is the shipped header,
   byte for byte. */
int input_record_header_d(FILE *fp, int seed_mode, uint64_t seed,
                          const char *level_path,
                          const difficulty_t *diff);
int input_record_tick(FILE *fp, long tick, const tick_input_t *in);

/* Read the header of a record opened for reading: fills
   *seed_mode (1 = seed, 0 = level), *seed, and level_path
   (cap bytes). Returns 0 on success. */
int input_record_read_header(FILE *fp, int *seed_mode, uint64_t *seed,
                             char *level_path, int cap);
/* The header read with its difficulty: *diff receives the
   record's parameters, or the STANDARD defaults when the
   record carries none. */
int input_record_read_header_d(FILE *fp, int *seed_mode,
                               uint64_t *seed, char *level_path,
                               int cap, difficulty_t *diff);
/* Read one tick line. Returns 1 on a record, 0 at end of file,
   -1 on a malformed line. */
int input_record_read_tick(FILE *fp, long *tick, tick_input_t *in);

#endif
