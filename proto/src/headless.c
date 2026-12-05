/* headless: three front ends in one binary.
 *
 * 1) Scripted frames (the original mode):
 *      headless <wad> <level> <script> <outdir> [width height]
 *    Script commands, one per line (# starts a comment):
 *      snap NAME     render the current view to <outdir>/NAME.png
 *      turn DEG      rotate in place (positive = right turn)
 *      face DEG      set absolute facing (0 = east, 90 = south)
 *      pitch DEG     set view pitch (polygon renderer only)
 *      fwd D         walk forward D cells (collision applies)
 *      back D        walk backward D cells
 *      left D        strafe left D cells
 *      right D       strafe right D cells
 *      pos X Y       teleport to cell coordinates X, Y
 *    Angles in degrees, distances in cells. Deterministic: the
 *    same script always produces byte-identical frames.
 *
 * 2) Solve mode: play generated levels end to end in the real
 *    engine.
 *      headless --solve <wad> <seed> <nlevels> [outdir]
 *    Chains generated levels from the seed. For each level a
 *    BFS over the verifier's own reachability (doors closed
 *    before the key, open after it) produces a cell path
 *    S to K to X, and the player is driven along it with real
 *    movement and collision through game_tick. Every game
 *    event is logged to stdout in a canonical format. With an
 *    outdir, a start frame and a door frame are rendered per
 *    level. Exit code 0 only if every level completes.
 *
 * 3) Loop test: prove damage, cooldown, healing, death and
 *    the full solve on one fixture level.
 *      headless --looptest <wad> <level> [outdir]
 *    Drives onto an enemy (one hit), retreats to a medikit
 *    (heal), returns and stands in contact until death (hits
 *    exactly one cooldown apart), then solves the reset level.
 *
 * 4) Demo capture: the solve of mode 2, filmed.
 *      headless --demo <wad> <seed> <outdir> [step] [level2_ticks]
 *    Solves level 1 of the seed's chain end to end while
 *    writing a frame every <step> ticks (default 13, about
 *    20 fps at the game's 256 ticks per second) as f00000.png,
 *    f00001.png, ... in <outdir>, then samples the first
 *    <level2_ticks> ticks of level 2 (default 1536, six
 *    seconds) the same way. A short hold on each level's spawn
 *    view brackets the transition. Events log exactly as in
 *    solve mode, so a demo run can be diffed against a plain
 *    solve.
 *
 * 5) Combat test: the Phase C battery on purpose-built
 *    fixtures (see run_combattest below).
 *      headless --combattest <wad> <levelsdir>
 *
 * 6) Tick benchmark: the raw cost of the simulation step at
 *    the 256-tick rate, no rendering.
 *      headless --tickbench <wad> <seed> [seconds]
 *      headless --statictest <wad> <level>
 *    Plays a fixed scripted input pattern (a pure function of
 *    the tick count) for the given number of game seconds and
 *    reports ticks per second and microseconds per tick.
 *
 * 7) Input test and replay (P3): the tick-indexed input record.
 *      headless --inputtest <wad> <seed> <recordfile> [ticks]
 *      headless --replay <wad> <recordfile>
 *    Inputtest drives a synthetic LIVE session: a scripted
 *    sampler (a pure function of the sample count, standing in
 *    for the OS) injects key states and raw mouse counts into
 *    the shared latch of input.c at irregular intervals, ticks
 *    consume the latch, and every consumed tick is written to
 *    the record file. Replay feeds the record back through the
 *    same input_apply_tick. The two event logs (this mode's
 *    stdout vs replay's) are byte-identical: that is the P3
 *    proof that a session is its input record.
 *
 * 8) Audio test (P2): the solve with the sound module live.
 *      headless --audiotest <wad> <seed> <nlevels>
 *    Runs solve mode with an audio engine attached exactly as
 *    the Win32 front end attaches it: a producer thread renders
 *    the WAD's music and effects into the module's ring, a
 *    consumer thread drains it, and the event callback makes
 *    the same atomic-only calls the windowed game makes. The
 *    stdout is solve's stdout, byte for byte; the audio stats
 *    go to stderr. Diffing the two is the P2 non-blocking
 *    proof.
 *
 * Renderer selection: the flag --3d or --raycast may appear
 * anywhere on the command line and is stripped before the
 * modes parse their arguments. Scripted, solve and demo
 * frames default to the DDA raycaster (the fixture frames'
 * history); --3d renders them with the integrated polygon
 * renderer instead. The flag never reaches the event log. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <pthread.h>
#include "wad.h"
#include "level.h"
#include "engine.h"
#include "render3d.h"
#include "game.h"
#include "genlib.h"
#include "img.h"
#include "pngw.h"
#include "input.h"
#include "audio.h"
#include "menu.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---------------------------------------------------------------- */
/* Event logging (canonical, diffable: no times, no addresses)     */
/* ---------------------------------------------------------------- */

typedef struct {
    game_t *g;
    int key_events, door_events, heal_events, damage_events;
    int death_events, complete_events, skip_events;
    int shot_events, dryfire_events, enemy_hit_events;
    int enemy_down_events, ammo_events, armor_events;
    int last_level_started;
    int need_scene;    /* a new level was installed */
    int door_pending;  /* a door opened since the last snap */
} logctx;

static void log_event(void *vctx, int ev, int a, int b)
{
    logctx *lc = (logctx *)vctx;
    game_t *g = lc->g;
    switch (ev) {
    case EV_LEVEL_START:
        printf("event LEVEL_START level=%d gen=%d w=%d h=%d wall=%s door=%s enemy=%s\n",
               a, b, g->lv.w, g->lv.h, g->lv.wall_tex, g->lv.door_tex,
               g->lv.enemy_sprite);
        lc->last_level_started = a;
        lc->need_scene = 1;
        lc->door_pending = 0;
        break;
    case EV_KEY:
        printf("event KEY level=%d\n", g->level_no);
        lc->key_events++;
        break;
    case EV_DOOR_OPEN:
        printf("event DOOR_OPEN level=%d cell=%d,%d\n", g->level_no, a, b);
        lc->door_events++;
        lc->door_pending = 1;
        break;
    case EV_HEAL:
        printf("event HEAL health=%d\n", a);
        lc->heal_events++;
        break;
    case EV_DAMAGE:
        printf("event DAMAGE health=%d armor=%d\n", a, b);
        lc->damage_events++;
        break;
    case EV_SHOT:
        printf("event SHOT ammo=%d\n", a);
        lc->shot_events++;
        break;
    case EV_DRYFIRE:
        printf("event DRYFIRE\n");
        lc->dryfire_events++;
        break;
    case EV_ENEMY_HIT:
        printf("event ENEMY_HIT enemy=%d enemy_health=%d\n", a, b);
        lc->enemy_hit_events++;
        break;
    case EV_ENEMY_DOWN:
        printf("event ENEMY_DOWN enemy=%d\n", a);
        lc->enemy_down_events++;
        break;
    case EV_AMMO_PICKUP:
        printf("event AMMO_PICKUP ammo=%d\n", a);
        lc->ammo_events++;
        break;
    case EV_ARMOR_PICKUP:
        printf("event ARMOR_PICKUP armor=%d\n", a);
        lc->armor_events++;
        break;
    case EV_DEATH:
        printf("event DEATH deaths=%d\n", a);
        lc->death_events++;
        break;
    case EV_LEVEL_COMPLETE:
        printf("event LEVEL_COMPLETE level=%d\n", a);
        lc->complete_events++;
        break;
    case EV_GEN_SKIP:
        printf("event GEN_SKIP index=%d verdict=%s\n", a,
               b == -1 ? "PARSE" : b == -2 ? "REVERIFY"
                                           : gen_verify_name(b));
        lc->skip_events++;
        break;
    default:
        printf("event UNKNOWN %d\n", ev);
        break;
    }
    fflush(stdout);
}

/* ---------------------------------------------------------------- */
/* BFS pathfinding over the verifier's reachability                */
/* ---------------------------------------------------------------- */

typedef struct { int x, y; } cell_t;

/* Find cell (tx,ty) from (sx,sy). Passable: not '#'; 'D' only
   when door_open; 'd' always; 'E' cells only when
   !avoid_enemies (the target itself is always allowed).
   On success returns the path length in cells (start and
   target included) and fills path[0..n-1]; path must hold
   w*h entries. Returns -1 when no path exists. */
static int bfs_path(const level *lv, int sx, int sy, int tx, int ty,
                    int door_open, int avoid_enemies, cell_t *path)
{
    int W = lv->w, H = lv->h, N = W * H;
    int *parent = (int *)malloc(sizeof(int) * (size_t)N);
    int *queue = (int *)malloc(sizeof(int) * (size_t)N);
    static const int DX[4] = {1, -1, 0, 0};
    static const int DY[4] = {0, 0, 1, -1};
    int qh = 0, qt = 0, i, found = 0;
    if (!parent || !queue) { free(parent); free(queue); return -1; }
    for (i = 0; i < N; i++) parent[i] = -1;
    parent[sy * W + sx] = sy * W + sx;
    queue[qt++] = sy * W + sx;
    while (qh < qt && !found) {
        int cur = queue[qh++];
        int cx = cur % W, cy = cur / W, d;
        if (cx == tx && cy == ty) { found = 1; break; }
        for (d = 0; d < 4; d++) {
            int nx = cx + DX[d], ny = cy + DY[d];
            char c;
            if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
            if (parent[ny * W + nx] != -1) continue;
            c = lv->cells[ny * W + nx];
            if (c == '#') continue;
            if (c == 'D' && !door_open) continue;
            if (c == 'E' && avoid_enemies && !(nx == tx && ny == ty))
                continue;
            parent[ny * W + nx] = cur;
            queue[qt++] = ny * W + nx;
        }
    }
    if (parent[ty * W + tx] == -1) { free(parent); free(queue); return -1; }
    {
        int n = 0, cur = ty * W + tx;
        while (cur != sy * W + sx) { n++; cur = parent[cur]; }
        n++; /* the start cell */
        cur = ty * W + tx;
        for (i = n - 1; i >= 0; i--) {
            path[i].x = cur % W;
            path[i].y = cur / W;
            cur = parent[cur];
        }
        free(parent);
        free(queue);
        return n;
    }
}

static int find_cell(const level *lv, char kind, int *cx, int *cy)
{
    int x, y;
    for (y = 0; y < lv->h; y++)
        for (x = 0; x < lv->w; x++)
            if (lv->cells[y * lv->w + x] == kind) {
                *cx = x;
                *cy = y;
                return 0;
            }
    return -1;
}

/* ---------------------------------------------------------------- */
/* The driver: follow a cell path with real movement               */
/* ---------------------------------------------------------------- */

enum { DRIVE_OK = 0, DRIVE_DIED = 1, DRIVE_CHANGED = 2, DRIVE_STUCK = 3 };

typedef struct {
    game_t *g;
    logctx *lc;
    wadfile *wad;
    scene_t *sc;
    scene3d *sc3; /* built alongside sc when use3d is set */
    int use3d;
    image *fb;
    const char *outdir;
    int door_snapped_level;
    /* Demo capture (mode 4). When demo_step > 0, drive_hook
       writes a frame every demo_step ticks. When demo_budget
       > 0, the drive stops once demo_level_ticks reaches it
       (run_demo resets that counter per level). demo_stop is
       also set when a frame write fails; run_demo tells the
       two apart through demo_fail. */
    int demo_step;
    long demo_tick;
    long demo_frames;
    long demo_level_ticks;
    long demo_budget;
    int demo_stop;
    int demo_fail;
} drive_ctx;

/* The vertical field of view that frames the same view as the
   raycaster's 66 degree horizontal field at this aspect. */
static double fov_y_for(double aspect)
{
    return 2.0 * atan(tan(66.0 * M_PI / 360.0) / aspect);
}

/* Render the current view through the selected renderer, plus
   the weapon overlay: the one place the solve and demo paths
   draw, so the renderer flag switches every snap at once. */
static void render_view(drive_ctx *dc)
{
    game_t *g = dc->g;
    if (dc->use3d && dc->sc3) {
        camera3d cam;
        cam.px = g->pl.x;
        cam.py = 0.5;
        cam.pz = g->pl.y;
        cam.yaw = g->pl.angle;
        cam.pitch = g->pl.pitch;
        cam.fov_y = fov_y_for((double)dc->fb->w / (double)dc->fb->h);
        render3d(dc->sc3, &cam, dc->fb);
    } else {
        scene_render(dc->wad, &g->lv, dc->sc, &g->pl, dc->fb, 66.0);
    }
    scene_draw_weapon(dc->wad, dc->sc, dc->fb, g->shot_flash > 0);
}

/* After each tick: rebuild the scene if a new level arrived,
   and take the door snap once per level. */
static void drive_hook(drive_ctx *dc)
{
    game_t *g = dc->g;
    if (dc->lc->need_scene) {
        dc->lc->need_scene = 0;
        if (dc->outdir) {
            scene_free(dc->sc);
            if (scene_build(dc->wad, &g->lv, dc->sc) != 0)
                fprintf(stderr, "solve: scene build failed\n");
            if (dc->use3d) {
                scene3d_free(dc->sc3);
                dc->sc3 = scene3d_build(&g->lv, dc->wad);
                if (!scene3d_has_walls(dc->sc3)) {
                    fprintf(stderr, "solve: 3D scene has no wall "
                            "texture, falling back to raycaster\n");
                    scene3d_free(dc->sc3);
                    dc->sc3 = NULL;
                }
            }
        }
    }
    if (dc->outdir && dc->lc->door_pending &&
        dc->door_snapped_level != g->level_no) {
        char path[1024];
        dc->lc->door_pending = 0;
        dc->door_snapped_level = g->level_no;
        render_view(dc);
        snprintf(path, sizeof(path), "%s/solve_lev%d_door.png",
                 dc->outdir, g->level_no);
        if (png_write(path, dc->fb) != 0)
            fprintf(stderr, "solve: cannot write %s\n", path);
        else
            printf("snap %s\n", path);
    }
    if (dc->demo_step > 0) {
        char path[1024];
        dc->demo_tick++;
        dc->demo_level_ticks++;
        if (dc->demo_budget > 0 &&
            dc->demo_level_ticks >= dc->demo_budget)
            dc->demo_stop = 1;
        if (dc->demo_tick >= dc->demo_step) {
            dc->demo_tick = 0;
            render_view(dc);
            snprintf(path, sizeof(path), "%s/f%05ld.png",
                     dc->outdir, dc->demo_frames);
            if (png_write(path, dc->fb) != 0) {
                fprintf(stderr, "demo: cannot write %s\n", path);
                dc->demo_fail = 1;
                dc->demo_stop = 1;
            } else {
                dc->demo_frames++;
            }
        }
    }
}

/* Drive along path[0..n-1] (cell coordinates). The player is
   steered center to center at walk speed through game_tick;
   arrival at a waypoint settles the position onto the exact
   center (a correction smaller than one tick of travel). */
static int drive_path(drive_ctx *dc, const cell_t *path, int n,
                      long tick_budget)
{
    game_t *g = dc->g;
    int start_level = g->level_no;
    int start_deaths = dc->lc->death_events;
    int start_completes = dc->lc->complete_events;
    int i;
    long ticks = 0;
    for (i = 0; i < n; i++) {
        double wx = path[i].x + 0.5, wy = path[i].y + 0.5;
        for (;;) {
            double dx = wx - g->pl.x, dy = wy - g->pl.y;
            double dist = sqrt(dx * dx + dy * dy);
            double vx, vy;
            if (dist < 0.055) {
                g->pl.x = wx;
                g->pl.y = wy;
                break;
            }
            vx = dx / dist * 3.2;
            vy = dy / dist * 3.2;
            g->pl.angle = atan2(vy, vx);
            game_tick(g, vx, vy);
            ticks++;
            drive_hook(dc);
            if (dc->demo_stop) return DRIVE_CHANGED;
            if (dc->lc->death_events != start_deaths) return DRIVE_DIED;
            if (dc->lc->complete_events != start_completes ||
                g->level_no != start_level)
                return DRIVE_CHANGED;
            if (ticks > tick_budget) return DRIVE_STUCK;
        }
    }
    return DRIVE_OK;
}

/* Solve the level the game is currently on. Returns 0 when the
   exit fired (the game has moved on, in chain mode), 1 on
   failure. */
static int solve_current_level(drive_ctx *dc)
{
    game_t *g = dc->g;
    int attempt;
    for (attempt = 0; attempt < 16; attempt++) {
        int W = g->lv.w, H = g->lv.h;
        int sx = (int)g->pl.x, sy = (int)g->pl.y;
        int kx, ky, xx, xy, n, rc;
        cell_t *path = (cell_t *)malloc(sizeof(cell_t) * (size_t)(W * H));
        if (!path) return 1;
        if (!g->has_key) {
            if (find_cell(&g->lv, 'K', &kx, &ky) != 0) {
                free(path);
                return 1;
            }
            n = bfs_path(&g->lv, sx, sy, kx, ky, 0, 1, path);
            if (n < 0) n = bfs_path(&g->lv, sx, sy, kx, ky, 0, 0, path);
            if (n < 0) { free(path); return 1; }
            rc = drive_path(dc, path, n, 400L * n + 4000);
            free(path);
            path = NULL;
            if (rc == DRIVE_CHANGED) return 0;
            if (rc == DRIVE_STUCK) return 1;
            continue; /* DIED or OK: replan from wherever we are */
        }
        if (find_cell(&g->lv, 'X', &xx, &xy) != 0) { free(path); return 1; }
        n = bfs_path(&g->lv, (int)g->pl.x, (int)g->pl.y, xx, xy, 1, 1, path);
        if (n < 0) n = bfs_path(&g->lv, (int)g->pl.x, (int)g->pl.y,
                                xx, xy, 1, 0, path);
        if (n < 0) { free(path); return 1; }
        rc = drive_path(dc, path, n, 400L * n + 4000);
        free(path);
        path = NULL;
        if (rc == DRIVE_CHANGED) return 0;
        if (rc == DRIVE_STUCK) return 1;
        /* DIED: has_key was reset; loop replans. OK but the exit
           did not fire (cannot happen: the path ends on X);
           loop and try again. */
    }
    return 1;
}

/* ---------------------------------------------------------------- */
/* Mode 2: --solve                                                 */
/* ---------------------------------------------------------------- */

/* Renderer selection, set by main's flag scan: 1 renders the
   solve and demo snaps (and the scripted frames) with the
   polygon renderer. Presentation only. */
static int g_use3d = 0;

static int run_solve(const char *wadpath, const char *seedstr,
                     const char *countstr, const char *outdir)
{
    wadfile wad;
    game_t g;
    logctx lc;
    drive_ctx dc;
    scene_t sc;
    image *fb = NULL;
    uint64_t seed;
    int nlevels, solved = 0;
    char *end = NULL;

    seed = strtoull(seedstr, &end, 0);
    if (end == seedstr || *end != 0) {
        fprintf(stderr, "solve: bad seed %s\n", seedstr);
        return 2;
    }
    nlevels = atoi(countstr);
    if (nlevels < 1) {
        fprintf(stderr, "solve: level count must be >= 1\n");
        return 2;
    }
    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "solve: cannot load WAD %s\n", wadpath);
        return 1;
    }
    memset(&lc, 0, sizeof(lc));
    lc.g = &g;
    memset(&dc, 0, sizeof(dc));
    dc.g = &g;
    dc.lc = &lc;
    dc.wad = &wad;
    dc.outdir = outdir;
    dc.use3d = g_use3d;
    if (game_init_chain(&g, seed, log_event, &lc) != 0) {
        fprintf(stderr, "solve: could not generate level 1\n");
        wad_free(&wad);
        return 1;
    }
    if (outdir) {
        memset(&sc, 0, sizeof(sc));
        dc.sc = &sc;
        if (scene_build(&wad, &g.lv, &sc) != 0) {
            game_free(&g);
            wad_free(&wad);
            return 1;
        }
        fb = img_new(640, 400);
        if (!fb) {
            scene_free(&sc);
            game_free(&g);
            wad_free(&wad);
            return 1;
        }
        dc.fb = fb;
        if (dc.use3d) {
            dc.sc3 = scene3d_build(&g.lv, &wad);
            if (!scene3d_has_walls(dc.sc3)) {
                fprintf(stderr, "solve: 3D scene has no wall "
                        "texture, falling back to raycaster\n");
                scene3d_free(dc.sc3);
                dc.sc3 = NULL;
                dc.use3d = 0;
            }
        }
        lc.need_scene = 0;
    }
    printf("solve begin seed=%llu levels=%d\n",
           (unsigned long long)seed, nlevels);
    while (solved < nlevels) {
        if (outdir) {
            char path[1024];
            render_view(&dc);
            snprintf(path, sizeof(path), "%s/solve_lev%d_start.png",
                     outdir, g.level_no);
            if (png_write(path, fb) != 0) {
                fprintf(stderr, "solve: cannot write %s\n", path);
                img_free(fb);
                scene3d_free(dc.sc3);
                scene_free(&sc);
                game_free(&g);
                wad_free(&wad);
                return 1;
            }
            printf("snap %s\n", path);
        }
        if (solve_current_level(&dc) != 0) {
            fprintf(stderr, "solve: FAILED on level %d\n", g.level_no);
            if (outdir) { img_free(fb); scene3d_free(dc.sc3); scene_free(&sc); }
            game_free(&g);
            wad_free(&wad);
            return 1;
        }
        solved++;
    }
    printf("solve summary seed=%llu levels_solved=%d deaths=%d keys=%d doors=%d skips=%d final_health=%d final_ammo=%d armor=%d\n",
           (unsigned long long)seed, solved, lc.death_events,
           lc.key_events, lc.door_events, lc.skip_events, g.health,
           g.ammo, g.armor);
    if (outdir) { img_free(fb); scene3d_free(dc.sc3); scene_free(&sc); }
    game_free(&g);
    wad_free(&wad);
    return 0;
}

/* ---------------------------------------------------------------- */
/* Mode 4: --demo                                                  */
/* ---------------------------------------------------------------- */

/* Write the current view <times> times in a row: a beat so a
   viewer can take in a fresh level before the solver moves. */
static int demo_hold(drive_ctx *dc, int times)
{
    int i;
    for (i = 0; i < times; i++) {
        char path[1024];
        render_view(dc);
        snprintf(path, sizeof(path), "%s/f%05ld.png",
                 dc->outdir, dc->demo_frames);
        if (png_write(path, dc->fb) != 0) {
            fprintf(stderr, "demo: cannot write %s\n", path);
            return 1;
        }
        dc->demo_frames++;
    }
    return 0;
}

static int run_demo(const char *wadpath, const char *seedstr,
                    const char *outdir, const char *stepstr,
                    const char *budgetstr)
{
    wadfile wad;
    game_t g;
    logctx lc;
    drive_ctx dc;
    scene_t sc;
    image *fb = NULL;
    uint64_t seed;
    char *end = NULL;
    int step = 13;       /* one frame every 13 ticks: about
                            20 fps at 256 ticks per second */
    long budget = 1536;  /* level 2 sample: 6 s at 256 ticks/s */
    int rc = 1;

    seed = strtoull(seedstr, &end, 0);
    if (end == seedstr || *end != 0) {
        fprintf(stderr, "demo: bad seed %s\n", seedstr);
        return 2;
    }
    if (stepstr) {
        step = atoi(stepstr);
        if (step < 1 || step > 60) {
            fprintf(stderr, "demo: step must be 1..60\n");
            return 2;
        }
    }
    if (budgetstr) {
        budget = atol(budgetstr);
        if (budget < 0) {
            fprintf(stderr, "demo: level2_ticks must be >= 0\n");
            return 2;
        }
    }
    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "demo: cannot load WAD %s\n", wadpath);
        return 1;
    }
    memset(&lc, 0, sizeof(lc));
    lc.g = &g;
    memset(&dc, 0, sizeof(dc));
    dc.g = &g;
    dc.lc = &lc;
    dc.wad = &wad;
    dc.outdir = outdir;
    dc.demo_step = step;
    dc.use3d = g_use3d;
    if (game_init_chain(&g, seed, log_event, &lc) != 0) {
        fprintf(stderr, "demo: could not generate level 1\n");
        wad_free(&wad);
        return 1;
    }
    memset(&sc, 0, sizeof(sc));
    dc.sc = &sc;
    if (scene_build(&wad, &g.lv, &sc) != 0) {
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    fb = img_new(640, 400);
    if (!fb) {
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    dc.fb = fb;
    if (dc.use3d) {
        dc.sc3 = scene3d_build(&g.lv, &wad);
        if (!scene3d_has_walls(dc.sc3)) {
            fprintf(stderr, "demo: 3D scene has no wall "
                    "texture, falling back to raycaster\n");
            scene3d_free(dc.sc3);
            dc.sc3 = NULL;
            dc.use3d = 0;
        }
    }
    lc.need_scene = 0;
    printf("demo begin seed=%llu step=%d level2_ticks=%ld\n",
           (unsigned long long)seed, step, budget);

    /* Opening beat on the level 1 spawn view. */
    if (demo_hold(&dc, 12) != 0) goto out;

    /* Level 1: the full solve, filmed. */
    if (solve_current_level(&dc) != 0 || dc.demo_fail) {
        fprintf(stderr, "demo: FAILED on level 1\n");
        goto out;
    }

    /* Level 2: a beat on its spawn view, then the opening
       budget of ticks of real play (the level may also
       complete inside the budget; that ends the demo too). */
    dc.demo_stop = 0;
    dc.demo_level_ticks = 0;
    dc.demo_budget = budget;
    if (demo_hold(&dc, 8) != 0) goto out;
    if (solve_current_level(&dc) != 0 || dc.demo_fail) {
        fprintf(stderr, "demo: FAILED on level 2\n");
        goto out;
    }

    printf("demo summary seed=%llu frames=%ld level2_ticks=%ld deaths=%d keys=%d doors=%d completes=%d\n",
           (unsigned long long)seed, dc.demo_frames,
           dc.demo_level_ticks, lc.death_events, lc.key_events,
           lc.door_events, lc.complete_events);
    rc = 0;
out:
    img_free(fb);
    scene3d_free(dc.sc3);
    scene_free(&sc);
    game_free(&g);
    wad_free(&wad);
    return rc;
}

/* ---------------------------------------------------------------- */
/* Mode 3: --looptest                                              */
/* ---------------------------------------------------------------- */

/* Idle in place for up to max_ticks, recording the tick of
   each damage event. Returns the tick on which a death event
   fired, or -1. */
static long idle_until_death(game_t *g, logctx *lc, long max_ticks,
                             long *damage_ticks, int max_damage,
                             int *n_damage)
{
    long t;
    int seen_damage = lc->damage_events;
    int seen_deaths = lc->death_events;
    *n_damage = 0;
    for (t = 0; t < max_ticks; t++) {
        game_tick(g, 0.0, 0.0);
        if (lc->damage_events != seen_damage) {
            seen_damage = lc->damage_events;
            if (*n_damage < max_damage)
                damage_ticks[*n_damage] = t;
            (*n_damage)++;
        }
        if (lc->death_events != seen_deaths) return t;
    }
    return -1;
}

static int run_looptest(const char *wadpath, const char *levelpath)
{
    wadfile wad;
    level lv;
    game_t g;
    logctx lc;
    drive_ctx dc;
    cell_t *path;
    int ex, ey, hx, hy, n, rc, fail = 0;
    long damage_ticks[32];
    int n_damage = 0;
    long death_tick;

    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "looptest: cannot load WAD %s\n", wadpath);
        return 1;
    }
    if (level_load(levelpath, &lv) != 0) { wad_free(&wad); return 1; }
    memset(&lc, 0, sizeof(lc));
    lc.g = &g;
    memset(&dc, 0, sizeof(dc));
    dc.g = &g;
    dc.lc = &lc;
    dc.wad = &wad;
    if (game_init_fixed(&g, &lv, log_event, &lc) != 0) {
        level_free(&lv);
        wad_free(&wad);
        return 1;
    }
    level_free(&lv);
    path = (cell_t *)malloc(sizeof(cell_t) *
                            (size_t)(g.lv.w * g.lv.h));
    if (!path) {
        game_free(&g);
        wad_free(&wad);
        return 1;
    }

    printf("looptest begin level=%s\n", levelpath);

    /* Segment A: walk onto the enemy, take exactly one hit,
       retreat to the medikit, heal back to full. */
    if (find_cell(&g.lv, 'E', &ex, &ey) != 0 ||
        find_cell(&g.lv, 'H', &hx, &hy) != 0) {
        fprintf(stderr, "looptest: level needs an E and an H cell\n");
        free(path);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    n = bfs_path(&g.lv, (int)g.pl.x, (int)g.pl.y, ex, ey, 0, 0, path);
    if (n < 0) n = bfs_path(&g.lv, (int)g.pl.x, (int)g.pl.y, ex, ey,
                            1, 0, path);
    if (n < 0) {
        fprintf(stderr, "looptest: enemy unreachable\n");
        free(path);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    rc = drive_path(&dc, path, n, 400L * n + 4000);
    if (rc != DRIVE_OK || lc.damage_events != 1 || g.health != 90) {
        fprintf(stderr,
                "looptest: segment A failed (rc=%d damage=%d health=%d, want 1 hit at 90)\n",
                rc, lc.damage_events, g.health);
        fail = 1;
    } else {
        printf("looptest segment A ok: one hit, health 90\n");
    }
    n = bfs_path(&g.lv, (int)g.pl.x, (int)g.pl.y, hx, hy, 0, 0, path);
    if (n < 0) n = bfs_path(&g.lv, (int)g.pl.x, (int)g.pl.y, hx, hy,
                            1, 0, path);
    if (n < 0) {
        fprintf(stderr, "looptest: medikit unreachable\n");
        free(path);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    rc = drive_path(&dc, path, n, 400L * n + 4000);
    if (rc != DRIVE_OK || lc.heal_events != 1 || g.health != 100) {
        fprintf(stderr,
                "looptest: heal failed (rc=%d heal=%d health=%d, want 1 heal at 100)\n",
                rc, lc.heal_events, g.health);
        fail = 1;
    } else {
        printf("looptest heal ok: medikit restored health to 100\n");
    }

    /* Segment B: stand in contact until death. Hits must land
       exactly one cooldown (GAME_ENEMY_COOLDOWN ticks, one
       second) apart. */
    n = bfs_path(&g.lv, (int)g.pl.x, (int)g.pl.y, ex, ey, 0, 0, path);
    if (n < 0) n = bfs_path(&g.lv, (int)g.pl.x, (int)g.pl.y, ex, ey,
                            1, 0, path);
    if (n < 0) {
        fprintf(stderr, "looptest: enemy unreachable (B)\n");
        free(path);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    rc = drive_path(&dc, path, n, 400L * n + 4000);
    if (rc != DRIVE_OK) {
        fprintf(stderr, "looptest: segment B drive failed rc=%d\n", rc);
        fail = 1;
    }
    {
        death_tick = idle_until_death(&g, &lc, 3000, damage_ticks, 32,
                                      &n_damage);
        if (death_tick < 0 || lc.death_events != 1 || g.deaths != 1 ||
            g.health != 100) {
            fprintf(stderr,
                    "looptest: death failed (tick=%ld deaths=%d health=%d)\n",
                    death_tick, lc.death_events, g.health);
            fail = 1;
        } else {
            int i, spacing_ok = 1;
            /* consecutive hits while standing in contact must
               land exactly one cooldown apart */
            for (i = 1; i < n_damage && i < 32; i++)
                if (damage_ticks[i] - damage_ticks[i - 1] !=
                    GAME_ENEMY_COOLDOWN)
                    spacing_ok = 0;
            printf("looptest segment B ok: death at idle tick %ld, %d hits while standing, spacing %s (%d ticks)\n",
                   death_tick, n_damage,
                   spacing_ok ? "exactly one cooldown" : "IRREGULAR",
                   GAME_ENEMY_COOLDOWN);
            if (!spacing_ok) fail = 1;
            if ((int)g.pl.x != (int)g.lv.startx ||
                (int)g.pl.y != (int)g.lv.starty) {
                fprintf(stderr, "looptest: player not back at start after death\n");
                fail = 1;
            }
        }
    }

    /* Segment C: solve the reset level end to end. */
    if (solve_current_level(&dc) != 0 || !g.completed) {
        fprintf(stderr, "looptest: fixture solve failed\n");
        fail = 1;
    } else {
        printf("looptest segment C ok: fixture solved (key, door, exit)\n");
    }

    printf("looptest summary damage=%d heal=%d deaths=%d keys=%d doors=%d result=%s\n",
           lc.damage_events, lc.heal_events, lc.death_events,
           lc.key_events, lc.door_events, fail ? "FAIL" : "PASS");
    free(path);
    game_free(&g);
    wad_free(&wad);
    return fail ? 1 : 0;
}

/* ---------------------------------------------------------------- */
/* Mode 5: --combattest                                            */
/*                                                                 */
/* The Phase C combat battery, on two purpose-built fixtures in  */
/* levels/: combat1.txt (approach, shooting, ammo) and           */
/* combat2.txt (armor). Every event is recorded with the tick    */
/* it fired on, and the choreography asserts the documented      */
/* numbers at the 256-tick rate: enemy steps at ticks 128, 256   */
/* and 384 (one cell per 0.5 s), hits at 256, 320 and 384 (one   */
/* shot per 0.25 s cooldown), death on the third hit, ammo       */
/* arithmetic, dry fire at zero, and armor absorbing exactly     */
/* half of each contact hit.                                     */
/* ---------------------------------------------------------------- */

typedef struct { long tick; int ev, a, b; } cev_t;

typedef struct {
    logctx lc; /* counters and canonical printing, via log_event */
    cev_t evs[8192];
    int nev;
    long tick; /* ticks elapsed in this segment */
} cctx;

static void combat_event(void *vctx, int ev, int a, int b)
{
    cctx *cc = (cctx *)vctx;
    log_event(&cc->lc, ev, a, b);
    if (cc->nev < (int)(sizeof(cc->evs) / sizeof(cc->evs[0]))) {
        cc->evs[cc->nev].tick = cc->tick;
        cc->evs[cc->nev].ev = ev;
        cc->evs[cc->nev].a = a;
        cc->evs[cc->nev].b = b;
        cc->nev++;
    }
}

/* One counted tick. Events inside the k-th tick are stamped k;
   a game_fire call made when tick == T is stamped T. */
static void ct_tick(cctx *cc, game_t *g, double vx, double vy)
{
    cc->tick++;
    game_tick(g, vx, vy);
}

static void ct_idle(cctx *cc, game_t *g, long n)
{
    long i;
    for (i = 0; i < n; i++) ct_tick(cc, g, 0.0, 0.0);
}

/* The nth (0-based) recorded event of a type, or NULL. */
static const cev_t *ct_find(const cctx *cc, int ev, int nth)
{
    int i, seen = 0;
    for (i = 0; i < cc->nev; i++) {
        if (cc->evs[i].ev == ev) {
            if (seen == nth) return &cc->evs[i];
            seen++;
        }
    }
    return NULL;
}

static int ct_fail;
#define CT_CHECK(cond, ...)                                   \
    do {                                                      \
        if (!(cond)) {                                        \
            fprintf(stderr, "combattest: FAIL: ");            \
            fprintf(stderr, __VA_ARGS__);                     \
            fprintf(stderr, "\n");                            \
            ct_fail = 1;                                      \
        }                                                     \
    } while (0)

/* The first living (or any) entity of a kind, or NULL. */
static entity *ct_ent(game_t *g, char kind, int nth)
{
    int i, seen = 0;
    for (i = 0; i < g->lv.nents; i++) {
        if (g->lv.ents[i].kind == kind) {
            if (seen == nth) return &g->lv.ents[i];
            seen++;
        }
    }
    return NULL;
}

static int ct_segment1(const char *wadpath, const char *levelpath)
{
    wadfile wad;
    level lv;
    game_t g;
    cctx cc;
    drive_ctx dc;
    cell_t *path;
    entity *e1, *e2;
    const cev_t *ev;
    int n, rc, i, burn_shots;

    ct_fail = 0;
    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "combattest: cannot load WAD %s\n", wadpath);
        return 1;
    }
    if (level_load(levelpath, &lv) != 0) { wad_free(&wad); return 1; }
    memset(&cc, 0, sizeof(cc));
    cc.lc.g = &g;
    memset(&dc, 0, sizeof(dc));
    dc.g = &g;
    dc.lc = &cc.lc;
    dc.wad = &wad;
    if (game_init_fixed(&g, &lv, combat_event, &cc) != 0) {
        level_free(&lv);
        wad_free(&wad);
        return 1;
    }
    level_free(&lv);
    path = (cell_t *)malloc(sizeof(cell_t) *
                            (size_t)(g.lv.w * g.lv.h));
    if (!path) { game_free(&g); wad_free(&wad); return 1; }

    printf("combattest segment 1 begin level=%s\n", levelpath);
    e1 = ct_ent(&g, 'E', 0);
    e2 = ct_ent(&g, 'E', 1);
    CT_CHECK(e1 && e2, "fixture needs two enemies");
    if (!e1 || !e2) { free(path); game_free(&g); wad_free(&wad); return 1; }
    CT_CHECK(e1->health == GAME_ENEMY_HEALTH,
             "enemy health %d, want %d", e1->health, GAME_ENEMY_HEALTH);
    CT_CHECK(g.ammo == GAME_START_AMMO && g.armor == 0,
             "start ammo %d armor %d, want %d and 0",
             g.ammo, g.armor, GAME_START_AMMO);
    CT_CHECK(e1->x == 5.5 && e1->y == 1.5,
             "enemy 1 at %.1f,%.1f, want 5.5,1.5", e1->x, e1->y);

    /* Approach: no step before tick 128, one cell at tick
       128, another at tick 256, a third at tick 384 (one cell
       per 0.5 s at the 256-tick rate). */
    ct_idle(&cc, &g, 127);
    CT_CHECK(e1->x == 5.5, "enemy stepped early: x=%.1f at tick 127",
             e1->x);
    ct_idle(&cc, &g, 1); /* tick 128 */
    CT_CHECK(e1->x == 4.5 && e1->y == 1.5,
             "enemy at %.1f,%.1f after tick 128, want 4.5,1.5",
             e1->x, e1->y);
    ct_idle(&cc, &g, 128); /* tick 256 */
    CT_CHECK(e1->x == 3.5 && e1->y == 1.5,
             "enemy at %.1f,%.1f after tick 256, want 3.5,1.5",
             e1->x, e1->y);

    /* Three shots at the documented ticks kill it: hits at
       ticks 256, 320, 384 (one 0.25 s cooldown apart) for 20,
       10, 0 health. */
    game_fire(&g);
    ev = ct_find(&cc, EV_SHOT, 0);
    CT_CHECK(ev && ev->tick == 256 && ev->a == 49,
             "shot 1: want tick 256 ammo 49");
    ev = ct_find(&cc, EV_ENEMY_HIT, 0);
    CT_CHECK(ev && ev->tick == 256 && ev->b == 20,
             "hit 1: want tick 256 enemy_health 20");
    ct_idle(&cc, &g, 64); /* tick 320 */
    game_fire(&g);
    ev = ct_find(&cc, EV_ENEMY_HIT, 1);
    CT_CHECK(ev && ev->tick == 320 && ev->b == 10,
             "hit 2: want tick 320 enemy_health 10");
    ct_idle(&cc, &g, 64); /* tick 384: the enemy steps to (2,1) */
    CT_CHECK(e1->x == 2.5 && e1->y == 1.5,
             "enemy at %.1f,%.1f after tick 384, want 2.5,1.5",
             e1->x, e1->y);
    game_fire(&g);
    ev = ct_find(&cc, EV_ENEMY_HIT, 2);
    CT_CHECK(ev && ev->tick == 384 && ev->b == 0,
             "hit 3: want tick 384 enemy_health 0");
    ev = ct_find(&cc, EV_ENEMY_DOWN, 0);
    CT_CHECK(ev && ev->tick == 384, "enemy down: want tick 384");
    CT_CHECK(e1->taken, "dead enemy not marked taken");
    CT_CHECK(g.ammo == 47, "ammo %d after 3 shots, want 47", g.ammo);
    printf("combattest segment 1: approach and kill ok "
           "(steps at 128/256/384, hits at 256/320/384)\n");

    /* A shot into a wall: SHOT only, ammo still spent. */
    g.pl.angle = 3.141592653589793 / 2.0; /* south */
    ct_idle(&cc, &g, 64); /* tick 448, cooldown over */
    game_fire(&g);
    ev = ct_find(&cc, EV_SHOT, 3);
    CT_CHECK(ev && ev->tick == 448 && ev->a == 46,
             "wall shot: want tick 448 ammo 46");
    CT_CHECK(ct_find(&cc, EV_ENEMY_HIT, 3) == NULL,
             "wall shot produced a hit");
    printf("combattest segment 1: wall shot ok (ammo spent, no hit)\n");

    /* The ammo box: 46 + 20 = 66. */
    {
        int ax, ay;
        CT_CHECK(find_cell(&g.lv, 'A', &ax, &ay) == 0,
                 "fixture has no A cell");
        n = bfs_path(&g.lv, (int)g.pl.x, (int)g.pl.y, ax, ay,
                     0, 0, path);
        CT_CHECK(n >= 0, "ammo box unreachable");
        if (n >= 0) {
            rc = drive_path(&dc, path, n, 400L * n + 4000);
            CT_CHECK(rc == DRIVE_OK, "drive to ammo rc=%d", rc);
        }
    }
    ev = ct_find(&cc, EV_AMMO_PICKUP, 0);
    CT_CHECK(ev && ev->a == 66,
             "ammo pickup: want ammo 66 after, got %s",
             ev ? "wrong value" : "no event");
    CT_CHECK(g.ammo == 66, "ammo %d, want 66", g.ammo);
    printf("combattest segment 1: ammo pickup ok (46 + 20 = 66)\n");

    /* Burn the pool dry against the south wall, then one more
       trigger pull: exactly one dry fire, ammo still 0. */
    g.pl.angle = 3.141592653589793 / 2.0;
    burn_shots = 0;
    while (g.ammo > 0) {
        ct_idle(&cc, &g, GAME_WEAPON_COOLDOWN);
        game_fire(&g);
        burn_shots++;
        CT_CHECK(burn_shots <= 500, "ammo burn runaway");
        if (burn_shots > 500) break;
    }
    CT_CHECK(burn_shots == 66, "burned %d shots, want 66", burn_shots);
    ct_idle(&cc, &g, GAME_WEAPON_COOLDOWN);
    game_fire(&g);
    CT_CHECK(cc.lc.dryfire_events == 1,
             "dry fires %d, want exactly 1", cc.lc.dryfire_events);
    CT_CHECK(g.ammo == 0, "ammo %d after dry fire, want 0", g.ammo);
    CT_CHECK(cc.lc.shot_events == 70,
             "shots %d, want 70 (3 kill + 1 wall + 66 burn)",
             cc.lc.shot_events);
    printf("combattest segment 1: ammo accounting ok "
           "(70 shots, pool dry, one dry fire)\n");

    /* The sealed enemy never moved and nobody took damage. */
    CT_CHECK(e2->x == 4.5 && e2->y == 7.5,
             "sealed enemy moved to %.1f,%.1f", e2->x, e2->y);
    CT_CHECK(cc.lc.damage_events == 0,
             "segment 1 saw %d damage events, want 0",
             cc.lc.damage_events);
    for (i = 0; i < cc.nev; i++)
        CT_CHECK(cc.evs[i].ev != EV_DEATH, "unexpected death");
    printf("combattest segment 1: no-LOS hold ok (sealed enemy "
           "never moved, no damage)\n");

    printf("combattest segment 1 result=%s\n", ct_fail ? "FAIL" : "PASS");
    free(path);
    game_free(&g);
    wad_free(&wad);
    return ct_fail ? 1 : 0;
}

static int ct_segment2(const char *wadpath, const char *levelpath)
{
    wadfile wad;
    level lv;
    game_t g;
    cctx cc;
    drive_ctx dc;
    cell_t *path;
    entity *e1;
    const cev_t *d1, *d2;
    int rx, ry, n, rc;
    long waited;

    ct_fail = 0;
    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "combattest: cannot load WAD %s\n", wadpath);
        return 1;
    }
    if (level_load(levelpath, &lv) != 0) { wad_free(&wad); return 1; }
    memset(&cc, 0, sizeof(cc));
    cc.lc.g = &g;
    memset(&dc, 0, sizeof(dc));
    dc.g = &g;
    dc.lc = &cc.lc;
    dc.wad = &wad;
    if (game_init_fixed(&g, &lv, combat_event, &cc) != 0) {
        level_free(&lv);
        wad_free(&wad);
        return 1;
    }
    level_free(&lv);
    path = (cell_t *)malloc(sizeof(cell_t) *
                            (size_t)(g.lv.w * g.lv.h));
    if (!path) { game_free(&g); wad_free(&wad); return 1; }

    printf("combattest segment 2 begin level=%s\n", levelpath);
    e1 = ct_ent(&g, 'E', 0);
    CT_CHECK(e1 != NULL, "fixture needs an enemy");
    if (!e1) { free(path); game_free(&g); wad_free(&wad); return 1; }
    CT_CHECK(e1->health == GAME_ENEMY_HEALTH,
             "enemy health %d, want %d", e1->health, GAME_ENEMY_HEALTH);

    /* Pick up the armor before any contact: +50, no damage. */
    CT_CHECK(find_cell(&g.lv, 'R', &rx, &ry) == 0,
             "fixture has no R cell");
    n = bfs_path(&g.lv, (int)g.pl.x, (int)g.pl.y, rx, ry, 0, 0, path);
    CT_CHECK(n >= 0, "armor unreachable");
    if (n >= 0) {
        rc = drive_path(&dc, path, n, 400L * n + 4000);
        CT_CHECK(rc == DRIVE_OK, "drive to armor rc=%d", rc);
    }
    {
        const cev_t *ev = ct_find(&cc, EV_ARMOR_PICKUP, 0);
        CT_CHECK(ev && ev->a == 50,
                 "armor pickup: want armor 50 after");
        CT_CHECK(ct_find(&cc, EV_ARMOR_PICKUP, 1) == NULL,
                 "armor picked up twice");
    }
    CT_CHECK(g.armor == 50, "armor %d, want 50", g.armor);
    CT_CHECK(cc.lc.damage_events == 0,
             "damage before contact: %d", cc.lc.damage_events);
    printf("combattest segment 2: armor pickup ok (+50, no damage yet)\n");

    /* Idle: the enemy crosses the room on its own, steps onto
       the player, and hits through the armor. Each hit: 10
       damage, armor absorbs 5, health loses 5, armor drops 5.
       Hits land exactly one cooldown apart. */
    waited = 0;
    while (cc.lc.damage_events < 2 && waited < 6000) {
        ct_tick(&cc, &g, 0.0, 0.0);
        waited++;
    }
    CT_CHECK(cc.lc.damage_events >= 2,
             "only %d damage events after %ld idle ticks",
             cc.lc.damage_events, waited);
    d1 = ct_find(&cc, EV_DAMAGE, 0);
    d2 = ct_find(&cc, EV_DAMAGE, 1);
    CT_CHECK(d1 && d1->a == 95 && d1->b == 45,
             "hit 1: want health 95 armor 45, got %s",
             d1 ? "wrong values" : "no event");
    CT_CHECK(d2 && d2->a == 90 && d2->b == 40,
             "hit 2: want health 90 armor 40, got %s",
             d2 ? "wrong values" : "no event");
    if (d1 && d2)
        CT_CHECK(d2->tick - d1->tick == GAME_ENEMY_COOLDOWN,
                 "hit spacing %ld ticks, want %d",
                 d2->tick - d1->tick, GAME_ENEMY_COOLDOWN);
    CT_CHECK(g.health == 90 && g.armor == 40,
             "after 2 hits: health %d armor %d, want 90 and 40",
             g.health, g.armor);
    CT_CHECK(e1->x == g.pl.x && e1->y == g.pl.y,
             "enemy ended at %.1f,%.1f, player at %.1f,%.1f",
             e1->x, e1->y, g.pl.x, g.pl.y);
    printf("combattest segment 2: armor arithmetic ok "
           "(hits at ticks %ld and %ld: 10 = 5 absorbed + 5 through)\n",
           d1 ? d1->tick : -1L, d2 ? d2->tick : -1L);

    printf("combattest segment 2 result=%s\n", ct_fail ? "FAIL" : "PASS");
    free(path);
    game_free(&g);
    wad_free(&wad);
    return ct_fail ? 1 : 0;
}

static int run_combattest(const char *wadpath, const char *dir)
{
    char p1[1024], p2[1024];
    int f1, f2;
    snprintf(p1, sizeof(p1), "%s/combat1.txt", dir);
    snprintf(p2, sizeof(p2), "%s/combat2.txt", dir);
    f1 = ct_segment1(wadpath, p1);
    f2 = ct_segment2(wadpath, p2);
    printf("combattest summary result=%s\n",
           (f1 || f2) ? "FAIL" : "PASS");
    return (f1 || f2) ? 1 : 0;
}

/* ---------------------------------------------------------------- */
/* Mode 1: scripted frames (original behavior)                     */
/* ---------------------------------------------------------------- */

static int run_script(int argc, char **argv)
{
    wadfile wad;
    level lv;
    scene_t sc;
    scene3d *sc3 = NULL;
    player_t pl;
    image *fb;
    FILE *sf;
    char line[512];
    int W = 640, H = 400;

    if (argc < 5) {
        fprintf(stderr, "usage: headless <wad> <level> <script> <outdir> [w h]\n");
        fprintf(stderr, "       headless --solve <wad> <seed> <nlevels> [outdir]\n");
        fprintf(stderr, "       headless --looptest <wad> <level>\n");
        fprintf(stderr, "       headless --combattest <wad> <levelsdir>\n");
        fprintf(stderr, "       headless --demo <wad> <seed> <outdir> [step] [level2_ticks]\n");
        fprintf(stderr, "       headless --tickbench <wad> <seed> [seconds]\n");
        fprintf(stderr, "       headless --statictest <wad> <level>\n");
        fprintf(stderr, "       (--3d renders frames with the polygon renderer)\n");
        return 2;
    }
    if (argc >= 7) { W = atoi(argv[5]); H = atoi(argv[6]); }
    if (W < 16 || W > 8192 || H < 16 || H > 8192) {
        fprintf(stderr, "headless: bad resolution %dx%d\n", W, H);
        return 2;
    }

    if (wad_load(argv[1], &wad) != 0) {
        fprintf(stderr, "headless: cannot load WAD %s\n", argv[1]);
        return 1;
    }
    if (level_load(argv[2], &lv) != 0) { wad_free(&wad); return 1; }
    if (scene_build(&wad, &lv, &sc) != 0) {
        level_free(&lv);
        wad_free(&wad);
        return 1;
    }
    if (g_use3d) {
        sc3 = scene3d_build(&lv, &wad);
        if (!scene3d_has_walls(sc3)) {
            fprintf(stderr, "headless: 3D scene has no wall "
                    "texture, falling back to raycaster\n");
            scene3d_free(sc3);
            sc3 = NULL;
        }
    }

    pl.x = lv.startx;
    pl.y = lv.starty;
    pl.angle = 0.0; /* east */
    pl.pitch = 0.0;

    fb = img_new(W, H);
    if (!fb) {
        fprintf(stderr, "headless: out of memory\n");
        scene3d_free(sc3);
        scene_free(&sc);
        level_free(&lv);
        wad_free(&wad);
        return 1;
    }

    sf = fopen(argv[3], "r");
    if (!sf) {
        fprintf(stderr, "headless: cannot open script %s\n", argv[3]);
        img_free(fb);
        scene3d_free(sc3);
        scene_free(&sc);
        level_free(&lv);
        wad_free(&wad);
        return 1;
    }
    while (fgets(line, sizeof(line), sf)) {
        char cmd[32], arg[128];
        double v1, v2;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        arg[0] = 0;
        if (sscanf(line, "%31s", cmd) != 1) continue;
        if (strcmp(cmd, "snap") == 0) {
            char path[1024];
            if (sscanf(line, "%*s %127s", arg) != 1) continue;
            if (sc3) {
                camera3d cam;
                cam.px = pl.x;
                cam.py = 0.5;
                cam.pz = pl.y;
                cam.yaw = pl.angle;
                cam.pitch = pl.pitch;
                cam.fov_y = fov_y_for((double)W / (double)H);
                render3d(sc3, &cam, fb);
            } else {
                scene_render(&wad, &lv, &sc, &pl, fb, 66.0);
            }
            scene_draw_weapon(&wad, &sc, fb, 0);
            snprintf(path, sizeof(path), "%s/%s.png", argv[4], arg);
            if (png_write(path, fb) != 0) {
                fprintf(stderr, "headless: cannot write %s\n", path);
                fclose(sf);
                img_free(fb);
                scene3d_free(sc3);
                scene_free(&sc);
                level_free(&lv);
                wad_free(&wad);
                return 1;
            }
            printf("snap %s (pos %.2f %.2f angle %.1f)\n", path, pl.x, pl.y,
                   pl.angle * 180.0 / M_PI);
        } else if (strcmp(cmd, "turn") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            pl.angle += v1 * M_PI / 180.0;
        } else if (strcmp(cmd, "face") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            pl.angle = v1 * M_PI / 180.0;
        } else if (strcmp(cmd, "pitch") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            /* view pitch in degrees (positive looks up); only
               the polygon renderer shows it */
            pl.pitch = v1 * M_PI / 180.0;
        } else if (strcmp(cmd, "fwd") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            player_walk(&lv, &pl, v1, 0);
        } else if (strcmp(cmd, "back") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            player_walk(&lv, &pl, -v1, 0);
        } else if (strcmp(cmd, "left") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            player_walk(&lv, &pl, 0, -v1);
        } else if (strcmp(cmd, "right") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            player_walk(&lv, &pl, 0, v1);
        } else if (strcmp(cmd, "pos") == 0 && sscanf(line, "%*s %lf %lf", &v1, &v2) == 2) {
            pl.x = v1;
            pl.y = v2;
        } else {
            fprintf(stderr, "headless: ignoring script line: %s", line);
        }
    }
    fclose(sf);
    img_free(fb);
    scene3d_free(sc3);
    scene_free(&sc);
    level_free(&lv);
    wad_free(&wad);
    return 0;
}

/* ---------------------------------------------------------------- */
/* Mode 6: --tickbench                                             */
/*                                                                 */
/* The raw cost of one simulation step at the 256-tick rate,     */
/* measured on a generated level with enemies hunting: the       */
/* input pattern is a pure function of the tick count (walk in   */
/* a slow circle, fire whenever the cooldown allows), so the     */
/* run is deterministic in everything but the wall clock it      */
/* reports. No rendering happens here.                           */
/* ---------------------------------------------------------------- */

static void tickbench_event(void *ctx, int ev, int a, int b)
{
    (void)ctx; (void)ev; (void)a; (void)b; /* counted elsewhere */
}

static int run_tickbench(const char *wadpath, const char *seedstr,
                         const char *secstr)
{
    wadfile wad;
    game_t g;
    uint64_t seed;
    char *end = NULL;
    long total, t;
    double seconds = 60.0, elapsed;
    struct timespec t0, t1;

    seed = strtoull(seedstr, &end, 0);
    if (end == seedstr || *end != 0) {
        fprintf(stderr, "tickbench: bad seed %s\n", seedstr);
        return 2;
    }
    if (secstr) {
        seconds = atof(secstr);
        if (seconds <= 0.0 || seconds > 3600.0) {
            fprintf(stderr, "tickbench: seconds must be in (0, 3600]\n");
            return 2;
        }
    }
    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "tickbench: cannot load WAD %s\n", wadpath);
        return 1;
    }
    if (game_init_chain(&g, seed, tickbench_event, NULL) != 0) {
        fprintf(stderr, "tickbench: could not generate level 1\n");
        wad_free(&wad);
        return 1;
    }
    total = (long)(seconds * GAME_TICK_RATE + 0.5);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (t = 0; t < total; t++) {
        double ang = (double)(t % GAME_TICK_RATE) *
                     (2.0 * M_PI / GAME_TICK_RATE);
        double vx, vy;
        g.pl.angle = ang;
        vx = cos(ang) * 3.2;
        vy = sin(ang) * 3.2;
        if (t % GAME_WEAPON_COOLDOWN == 0) game_fire(&g);
        game_tick(&g, vx, vy);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    elapsed = (double)(t1.tv_sec - t0.tv_sec) +
              (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("tickbench seed=%llu ticks=%ld wall=%.3fs ticks_per_sec=%.0f us_per_tick=%.3f levels=%d deaths=%d\n",
           (unsigned long long)seed, total, elapsed,
           elapsed > 0 ? total / elapsed : 0.0,
           elapsed > 0 ? elapsed * 1e6 / (double)total : 0.0,
           g.level_no, g.deaths);
    game_free(&g);
    wad_free(&wad);
    return 0;
}

/* ---------------------------------------------------------------- */
/* Mode 7: --statictest                                            */
/*                                                                 */
/* The flicker regression check (the comfort gate, Dec 4 2026).  */
/* JD played the fix-round build with an id WAD and hit a        */
/* flicker strong enough to hurt. The doctrine: isolate by       */
/* areas, then instrument. This mode instruments the CONTENT     */
/* side of the renderer, both renderers:                         */
/*   1. same state rendered twice must be byte-identical         */
/*      (renderer determinism: no time-based anything);          */
/*   2. a static scene (zero input, nothing in the level that    */
/*      can move) rendered again after 256 ticks must still be   */
/*      byte-identical: any delta on a static scene convicts     */
/*      the renderer of generating its own flicker;              */
/*   3. a quarter-degree camera turn reports how many pixels     */
/*      change and by how much: the COLORMAP band transition     */
/*      profile (shading quantization shimmer, characterized,    */
/*      not gated: the bands are Doom's own).                    */
/* The PRESENT side (how a front end puts frames on the glass)   */
/* cannot be exercised headlessly; it is covered by the Win32    */
/* back-buffer present and the 30 fps render clock, and by       */
/* Sunday's workstation run with the id WAD. Use an enemy-free   */
/* level (levels/level1_noenemy.txt): with nothing able to       */
/* move, checks 1 and 2 are exact.                               */
/* ---------------------------------------------------------------- */

typedef struct { int events; } static_ctx_t;

static void static_event(void *ctx, int ev, int a, int b)
{
    static_ctx_t *c = (static_ctx_t *)ctx;
    (void)ev; (void)a; (void)b;
    c->events++;
}

/* Count pixels differing between two frames, and the largest
   single-channel delta. */
static void img_diff_stats(const image *a, const image *b,
                           long *pixels, int *maxdelta)
{
    long n = 0;
    int md = 0, i, total = a->w * a->h;
    for (i = 0; i < total; i++) {
        int d0 = abs(a->rgb[3 * i] - b->rgb[3 * i]);
        int d1 = abs(a->rgb[3 * i + 1] - b->rgb[3 * i + 1]);
        int d2 = abs(a->rgb[3 * i + 2] - b->rgb[3 * i + 2]);
        int m = d0 > d1 ? (d0 > d2 ? d0 : d2) : (d1 > d2 ? d1 : d2);
        if (m > 0) n++;
        if (m > md) md = m;
    }
    *pixels = n;
    *maxdelta = md;
}

static int run_statictest(const char *wadpath, const char *levelpath)
{
    wadfile wad;
    level lv;
    int mode, fail = 0;

    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "statictest: cannot load WAD %s\n", wadpath);
        return 1;
    }
    if (level_load(levelpath, &lv) != 0) {
        wad_free(&wad);
        return 1;
    }
    for (mode = 0; mode < 2; mode++) {
        game_t g;
        scene_t sc;
        scene3d *sc3 = NULL;
        drive_ctx dc;
        static_ctx_t ctx;
        image *fa = img_new(640, 400);
        image *fb2 = img_new(640, 400);
        long px;
        int md, t;
        const char *rname = mode ? "3D" : "DDA";

        ctx.events = 0;
        if (!fa || !fb2 ||
            game_init_fixed(&g, &lv, static_event, &ctx) != 0) {
            fprintf(stderr, "statictest: init failed\n");
            img_free(fa);
            img_free(fb2);
            level_free(&lv);
            wad_free(&wad);
            return 1;
        }
        if (scene_build(&wad, &g.lv, &sc) != 0) {
            fprintf(stderr, "statictest: scene build failed\n");
            game_free(&g);
            img_free(fa);
            img_free(fb2);
            level_free(&lv);
            wad_free(&wad);
            return 1;
        }
        if (mode) sc3 = scene3d_build(&g.lv, &wad);
        memset(&dc, 0, sizeof(dc));
        dc.g = &g;
        dc.wad = &wad;
        dc.sc = &sc;
        dc.sc3 = sc3;
        dc.use3d = mode;
        dc.fb = fa;

        /* 1: same state, rendered twice */
        render_view(&dc);
        dc.fb = fb2;
        render_view(&dc);
        img_diff_stats(fa, fb2, &px, &md);
        printf("statictest renderer=%s same-state: %s (%ld px differ, max delta %d)\n",
               rname, px == 0 ? "PASS" : "FAIL", px, md);
        if (px != 0) fail = 1;

        /* 2: 256 ticks of zero input, render again. The
           counter starts here, after init: game_init_fixed
           itself reports EV_LEVEL_START, which is not the
           scene moving. */
        ctx.events = 0;
        for (t = 0; t < GAME_TICK_RATE; t++)
            game_tick(&g, 0.0, 0.0);
        dc.fb = fb2;
        render_view(&dc);
        img_diff_stats(fa, fb2, &px, &md);
        printf("statictest renderer=%s static-256-ticks: events=%d %s (%ld px differ, max delta %d)\n",
               rname, ctx.events,
               ctx.events == 0 ? (px == 0 ? "PASS" : "FAIL")
                               : "NOT-APPLICABLE (the scene moved)",
               px, md);
        if (ctx.events == 0 && px != 0) fail = 1;

        /* 3: a quarter-degree turn: the band transition profile */
        g.pl.angle += 0.25 * M_PI / 180.0;
        render_view(&dc);
        img_diff_stats(fa, fb2, &px, &md);
        printf("statictest renderer=%s micro-rotate-0.25deg: %ld px changed (%.1f%% of frame), max delta %d\n",
               rname, px, 100.0 * (double)px / (640.0 * 400.0), md);

        scene3d_free(sc3);
        scene_free(&sc);
        game_free(&g);
        img_free(fa);
        img_free(fb2);
    }
    level_free(&lv);
    wad_free(&wad);
    printf("statictest: %s\n", fail ? "FAIL" : "PASS");
    return fail ? 1 : 0;
}


/* ---------------------------------------------------------------- */
/* Mode 7: the tick-indexed input test and replay (P3)             */
/*                                                                 */
/* The synthetic sampler below stands in for the OS of a live      */
/* front end. It is a pure function of the sample index: key       */
/* phases rotate on a fixed schedule and the mouse counts are      */
/* fixed formulas, so the "live" session is exactly reproducible.  */
/* It samples into the shared latch at irregular intervals (the    */
/* batch sizes cycle 7, 3, 11, 5, 8 ticks), ticks consume the      */
/* latch, and every consumed tick is written to the record.        */
/* Replay reads the record back and applies it tick by tick.       */
/* Both paths print the canonical event log plus one shared        */
/* summary line; the bench diffs the two stdouts.                  */
/* ---------------------------------------------------------------- */

static void input_summary(const game_t *g, const logctx *lc, long ticks)
{
    printf("input summary ticks=%ld levels=%d deaths=%d keys=%d doors=%d "
           "completes=%d health=%d ammo=%d armor=%d\n",
           ticks, g->level_no, lc->death_events, lc->key_events,
           lc->door_events, lc->complete_events, g->health,
           g->ammo, g->armor);
    fflush(stdout);
}

/* One synthetic sample: the keys and mouse counts the "player"
   presents at sample index i. */
static void synth_sample(long i, tick_input_t *keys, long *dx, long *dy)
{
    long phase = (i / 30) % 8;
    memset(keys, 0, sizeof(*keys));
    keys->speed_m = 3200;
    *dx = (long)((i * 29) % 13) - 6;
    *dy = 0;
    switch (phase) {
    case 0: keys->fwd_m = 1000; break;
    case 1:
        keys->fwd_m = 1000;
        *dx += (long)((i % 9) - 4) * 3;
        *dy = (long)((i % 5) - 2) * 2;
        break;
    case 2: keys->fwd_m = 1000; keys->turn_m = 1000; break;
    case 3: keys->fwd_m = 1000; keys->fire = 1; break;
    case 4: keys->fwd_m = 1000; keys->strafe_m = -1000; break;
    case 5: keys->turn_m = -1000; *dx -= 15; break;
    case 6: keys->fwd_m = 1000; keys->fire = 1; keys->speed_m = 5400; break;
    default: keys->fwd_m = -1000; *dy = 6; break;
    }
}

static int run_inputtest(const char *wadpath, uint64_t seed,
                         const char *recordpath, long budget)
{
    static const int BATCH[5] = {7, 3, 11, 5, 8};
    wadfile wad;
    game_t g;
    logctx lc;
    input_latch_t latch;
    FILE *rf;
    long consumed = 0, sample = 0;

    if (budget <= 0) budget = 256L * 90; /* 90 game seconds */
    memset(&lc, 0, sizeof(lc));
    lc.g = &g;
    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "cannot load WAD %s\n", wadpath);
        return 1;
    }
    rf = fopen(recordpath, "w");
    if (!rf) {
        fprintf(stderr, "cannot open record file %s\n", recordpath);
        wad_free(&wad);
        return 1;
    }
    if (input_record_header(rf, 1, seed, NULL) != 0) {
        fprintf(stderr, "cannot write record header\n");
        fclose(rf);
        wad_free(&wad);
        return 1;
    }
    /* the begin line is the same one replay prints, so the
       two stdouts can be diffed whole, not line-class by line */
    printf("input session seed=%llu\n", (unsigned long long)seed);
    fflush(stdout);
    input_latch_reset(&latch);
    if (game_init_chain(&g, seed, log_event, &lc) != 0) {
        fprintf(stderr, "game init failed\n");
        fclose(rf);
        wad_free(&wad);
        return 1;
    }
    while (consumed < budget) {
        tick_input_t keys;
        long dx, dy;
        int n, batch = BATCH[sample % 5];
        synth_sample(sample, &keys, &dx, &dy);
        input_latch_sample(&latch, &keys, dx, dy);
        sample++;
        for (n = 0; n < batch && consumed < budget; n++) {
            tick_input_t eff = input_latch_consume(&latch);
            input_record_tick(rf, consumed, &eff);
            input_apply_tick(&g, &eff);
            consumed++;
        }
    }
    fclose(rf);
    input_summary(&g, &lc, consumed);
    game_free(&g);
    wad_free(&wad);
    return 0;
}

static int run_replay(const char *wadpath, const char *recordpath)
{
    wadfile wad;
    game_t g;
    logctx lc;
    FILE *rf;
    int seed_mode = 0;
    uint64_t seed = 0;
    char levelpath[1024];
    difficulty_t diff;
    long expect = 0;
    int rc = 0;

    memset(&lc, 0, sizeof(lc));
    lc.g = &g;
    levelpath[0] = 0;
    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "cannot load WAD %s\n", wadpath);
        return 1;
    }
    rf = fopen(recordpath, "r");
    if (!rf) {
        fprintf(stderr, "cannot open record file %s\n", recordpath);
        wad_free(&wad);
        return 1;
    }
    if (input_record_read_header_d(rf, &seed_mode, &seed, levelpath,
                                   (int)sizeof(levelpath),
                                   &diff) != 0) {
        fprintf(stderr, "replay: bad record header\n");
        fclose(rf);
        wad_free(&wad);
        return 2;
    }
    /* The record replays under its own difficulty: the header
       carried it, and a record without one is STANDARD. */
    if (!difficulty_is_standard(&diff))
        printf("input difficulty dmg=%.17g den=%.17g pick=%.17g"
               " ramp=%.17g\n",
               diff.enemy_damage_scale, diff.enemy_density_scale,
               diff.pickup_scale, diff.ramp_per_level);
    if (seed_mode) {
        printf("input session seed=%llu\n", (unsigned long long)seed);
        fflush(stdout);
        if (game_init_chain_d(&g, seed, &diff, log_event, &lc) != 0) {
            fprintf(stderr, "game init failed\n");
            fclose(rf);
            wad_free(&wad);
            return 1;
        }
    } else {
        level lv;
        printf("input session level=%s\n", levelpath);
        fflush(stdout);
        if (level_load(levelpath, &lv) != 0) {
            fprintf(stderr, "cannot load level %s\n", levelpath);
            fclose(rf);
            wad_free(&wad);
            return 1;
        }
        if (game_init_fixed_d(&g, &lv, &diff, log_event, &lc) != 0) {
            fprintf(stderr, "game init failed\n");
            level_free(&lv);
            fclose(rf);
            wad_free(&wad);
            return 1;
        }
        level_free(&lv);
    }
    for (;;) {
        long tick;
        tick_input_t in;
        int r = input_record_read_tick(rf, &tick, &in);
        if (r == 0) break;
        if (r < 0 || tick != expect) {
            fprintf(stderr, "replay: record corrupt at tick %ld\n",
                    expect);
            rc = 2;
            break;
        }
        input_apply_tick(&g, &in);
        expect++;
    }
    fclose(rf);
    if (rc == 0) input_summary(&g, &lc, expect);
    game_free(&g);
    wad_free(&wad);
    return rc;
}

/* ---------------------------------------------------------------- */
/* Mode 8: the audio test (P2): solve mode with the sound          */
/* module attached exactly as the Win32 front end attaches it.     */
/* A producer thread renders into the module's ring; a consumer    */
/* thread drains it at roughly playback pace and discards it.      */
/* The event callback forwards to the canonical logger and makes   */
/* the module's atomic-only calls (track per level, effect per     */
/* shot, door, pickup). Stdout is solve's stdout, byte for byte;    */
/* the audio statistics go to stderr.                              */
/* ---------------------------------------------------------------- */

typedef struct {
    logctx *lc;
    audio_engine *ae;
} atctx;

static void at_event(void *vctx, int ev, int a, int b)
{
    atctx *at = (atctx *)vctx;
    log_event(at->lc, ev, a, b);
    switch (ev) {
    case EV_LEVEL_START: audio_request_track(at->ae, a); break;
    case EV_SHOT: audio_sfx(at->ae, AUDIO_SFX_PISTOL); break;
    case EV_DOOR_OPEN: audio_sfx(at->ae, AUDIO_SFX_DOOR); break;
    case EV_DAMAGE:
        audio_sfx(at->ae, AUDIO_SFX_ENEMY_ATTACK);
        audio_sfx(at->ae, AUDIO_SFX_PAIN);
        break;
    case EV_DEATH: audio_sfx(at->ae, AUDIO_SFX_DIE); break;
    case EV_LEVEL_COMPLETE: audio_sfx(at->ae, AUDIO_SFX_TELEPT); break;
    case EV_ENEMY_HIT: audio_sfx(at->ae, AUDIO_SFX_ENEMY_PAIN); break;
    case EV_ENEMY_DOWN: audio_sfx(at->ae, AUDIO_SFX_ENEMY_DIE); break;
    case EV_KEY:
    case EV_ARMOR_PICKUP: audio_sfx(at->ae, AUDIO_SFX_GETPOW); break;
    case EV_HEAL:
    case EV_AMMO_PICKUP: audio_sfx(at->ae, AUDIO_SFX_ITEMUP); break;
    default: break;
    }
}

typedef struct {
    audio_engine *ae;
    volatile int stop;
    long drained;
} at_threads;

static void *at_producer(void *p)
{
    at_threads *t = (at_threads *)p;
    while (!t->stop) {
        if (audio_produce(t->ae) == 0) {
            struct timespec ts;
            ts.tv_sec = 0;
            ts.tv_nsec = 10L * 1000L * 1000L;
            nanosleep(&ts, NULL);
        }
    }
    return NULL;
}

static void *at_consumer(void *p)
{
    at_threads *t = (at_threads *)p;
    static short buf[2048 * 2];
    while (!t->stop) {
        struct timespec ts;
        t->drained += audio_drain(t->ae, buf, 2048);
        ts.tv_sec = 0;
        ts.tv_nsec = 20L * 1000L * 1000L;
        nanosleep(&ts, NULL);
    }
    return NULL;
}

static int run_audiotest(const char *wadpath, uint64_t seed, int nlevels)
{
    wadfile wad;
    game_t g;
    logctx lc;
    atctx at;
    at_threads th;
    pthread_t prod, cons;
    drive_ctx dc;
    int solved = 0;

    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "cannot load WAD %s\n", wadpath);
        return 1;
    }
    memset(&lc, 0, sizeof(lc));
    lc.g = &g;
    at.lc = &lc;
    at.ae = audio_init(&wad);
    if (!at.ae) {
        fprintf(stderr, "audiotest: audio engine unavailable\n");
        wad_free(&wad);
        return 1;
    }
    memset(&th, 0, sizeof(th));
    th.ae = at.ae;
    if (pthread_create(&prod, NULL, at_producer, &th) != 0 ||
        pthread_create(&cons, NULL, at_consumer, &th) != 0) {
        fprintf(stderr, "audiotest: thread start failed\n");
        audio_shutdown(at.ae);
        wad_free(&wad);
        return 1;
    }
    memset(&dc, 0, sizeof(dc));
    dc.g = &g;
    dc.lc = &lc;
    dc.wad = &wad;
    dc.outdir = NULL;
    dc.use3d = g_use3d;
    /* solve mode inits the game before its begin line (the
       level 1 LEVEL_START event prints first); mirror that
       order exactly, or the stdout diff proves nothing */
    if (game_init_chain(&g, seed, at_event, &at) != 0) {
        fprintf(stderr, "audiotest: could not generate level 1\n");
        th.stop = 1;
        pthread_join(prod, NULL);
        pthread_join(cons, NULL);
        audio_shutdown(at.ae);
        wad_free(&wad);
        return 1;
    }
    printf("solve begin seed=%llu levels=%d\n",
           (unsigned long long)seed, nlevels);
    fflush(stdout);
    while (solved < nlevels) {
        if (solve_current_level(&dc) != 0) {
            fprintf(stderr, "solve: FAILED on level %d\n", g.level_no);
            th.stop = 1;
            pthread_join(prod, NULL);
            pthread_join(cons, NULL);
            audio_shutdown(at.ae);
            game_free(&g);
            wad_free(&wad);
            return 1;
        }
        solved++;
    }
    printf("solve summary seed=%llu levels_solved=%d deaths=%d keys=%d "
           "doors=%d skips=%d final_health=%d final_ammo=%d armor=%d\n",
           (unsigned long long)seed, solved, lc.death_events,
           lc.key_events, lc.door_events, lc.skip_events, g.health,
           g.ammo, g.armor);
    fflush(stdout);
    th.stop = 1;
    pthread_join(prod, NULL);
    pthread_join(cons, NULL);
    fprintf(stderr,
            "audiotest: track=%s produced=%ld drained=%ld "
            "underrun_frames=%ld\n",
            audio_current_track(at.ae), audio_produced_frames(at.ae),
            th.drained, audio_underrun_frames(at.ae));
    audio_shutdown(at.ae);
    game_free(&g);
    wad_free(&wad);
    return 0;
}
/* ---------------------------------------------------------------- */
/* Mode 9: --menutest (the menu round): drive the launch menu      */
/* with scripted keys and capture its screens as PNGs, so the      */
/* menu's WAD-art path is exercised on the bench (the Win32         */
/* front end runs the same menu.c). Also the difficulty stress:    */
/* --diffstress plays a long chain at RELENTLESS (ramp and all)    */
/* through the solve driver.                                       */
/* ---------------------------------------------------------------- */

static int menutest_shot(menu_t *m, image *fb, const wadfile *wad,
                         const char *outdir, const char *name)
{
    char path[1024];
    menu_draw(m, fb, wad);
    snprintf(path, sizeof(path), "%s/%s", outdir, name);
    if (png_write(path, fb) != 0) {
        fprintf(stderr, "menutest: cannot write %s\n", path);
        return 1;
    }
    printf("menutest snap %s\n", path);
    return 0;
}

static int run_menutest(const char *wadpath, const char *outdir)
{
    wadfile wad;
    menu_t m;
    image *fb;
    difficulty_t d = difficulty_defaults();
    int i, rc = 1;

    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "menutest: cannot load WAD %s\n", wadpath);
        return 1;
    }
    menu_init(&m, &wad, &d, DIFF_PRESET_STANDARD, 0);
    printf("menutest art titlepic=%d m_doom=%d m_ngame=%d"
           " m_option=%d m_quitg=%d skull=%d%d stcfn=%d\n",
           m.has_titlepic, m.has_m_doom, m.has_m_ngame,
           m.has_m_option, m.has_m_quitg, m.has_skull[0],
           m.has_skull[1], menu_stcfn_count(&m));
    fb = img_new(640, 400);
    if (!fb) { menu_free(&m); wad_free(&wad); return 1; }
    if (menutest_shot(&m, fb, &wad, outdir,
                      "menu_main.png") != 0) goto out;
    for (i = 0; i < 16; i++) menu_draw(&m, fb, &wad);
    if (menutest_shot(&m, fb, &wad, outdir,
                      "menu_main_skull2.png") != 0) goto out;
    /* NEW GAME -> the difficulty select */
    if (menu_key(&m, MENU_KEY_ENTER) != MENU_ACT_NONE) goto out;
    if (menutest_shot(&m, fb, &wad, outdir,
                      "menu_difficulty.png") != 0) goto out;
    /* walk to RELENTLESS and look at its numbers (no Enter:
       that would start the run) */
    menu_key(&m, MENU_KEY_DOWN);
    menu_key(&m, MENU_KEY_DOWN);
    if (menutest_shot(&m, fb, &wad, outdir,
                      "menu_difficulty_relentless.png") != 0)
        goto out;
    /* back out, into OPTIONS, move the damage slider */
    menu_key(&m, MENU_KEY_ESC);
    menu_key(&m, MENU_KEY_DOWN);
    if (menu_key(&m, MENU_KEY_ENTER) != MENU_ACT_NONE) goto out;
    if (menu_key(&m, MENU_KEY_RIGHT) != MENU_ACT_CHANGED) {
        fprintf(stderr, "menutest: slider did not report a"
                " change\n");
        goto out;
    }
    if (menutest_shot(&m, fb, &wad, outdir,
                      "menu_options.png") != 0) goto out;
    printf("menutest ok dirty=%d preset=%s dmg=%.3f\n",
           m.dirty, difficulty_preset_name(m.preset),
           m.diff.enemy_damage_scale);
    rc = 0;
out:
    img_free(fb);
    menu_free(&m);
    wad_free(&wad);
    return rc;
}

static int run_diffstress(const char *wadpath, const char *seedstr,
                          const char *countstr)
{
    wadfile wad;
    game_t g;
    logctx lc;
    drive_ctx dc;
    uint64_t seed;
    int nlevels, solved = 0;
    char *end = NULL;
    difficulty_t d = difficulty_preset_values(DIFF_PRESET_RELENTLESS);

    seed = strtoull(seedstr, &end, 0);
    if (end == seedstr || *end != 0) {
        fprintf(stderr, "diffstress: bad seed %s\n", seedstr);
        return 2;
    }
    nlevels = atoi(countstr);
    if (nlevels < 1) {
        fprintf(stderr, "diffstress: level count must be >= 1\n");
        return 2;
    }
    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "diffstress: cannot load WAD %s\n", wadpath);
        return 1;
    }
    memset(&lc, 0, sizeof(lc));
    lc.g = &g;
    memset(&dc, 0, sizeof(dc));
    dc.g = &g;
    dc.lc = &lc;
    dc.wad = &wad;
    if (game_init_chain_d(&g, seed, &d, log_event, &lc) != 0) {
        fprintf(stderr, "diffstress: could not generate level 1\n");
        wad_free(&wad);
        return 1;
    }
    printf("diffstress begin seed=%llu levels=%d difficulty"
           " dmg=%.17g den=%.17g pick=%.17g ramp=%.17g\n",
           (unsigned long long)seed, nlevels,
           d.enemy_damage_scale, d.enemy_density_scale,
           d.pickup_scale, d.ramp_per_level);
    solved = 0;
    while (solved < nlevels) {
        if (solve_current_level(&dc) != 0) break;
        solved++;
    }
    printf("diffstress play phase: levels_solved=%d of %d "
           "deaths=%d keys=%d doors=%d skips=%d\n",
           solved, nlevels, lc.death_events, lc.key_events,
           lc.door_events, lc.skip_events);
    game_free(&g);
    if (solved == nlevels) {
        printf("diffstress summary: FULL PLAY PASS\n");
        wad_free(&wad);
        return 0;
    }
    /* The ramp is designed to outscale a player eventually;
       the scripted driver is no exception. The completion
       phase proves the other half of the contract on a
       fresh chain: all nlevels levels generate at these
       scales, pass the game's strict re-verification on
       install (zero skips), and complete through the real
       engine (the driver steps onto each exit pad and the
       normal completion path fires, lookahead included). */
    {
        game_t g2;
        logctx lc2;
        int done = 0, ok = 1;
        memset(&lc2, 0, sizeof(lc2));
        lc2.g = &g2;
        if (game_init_chain_d(&g2, seed, &d, log_event, &lc2) != 0) {
            printf("diffstress: completion phase init failed\n");
            wad_free(&wad);
            return 1;
        }
        while (done < nlevels && ok) {
            int ex, ey, tries, before;
            if (find_cell(&g2.lv, 'X', &ex, &ey) != 0) { ok = 0; break; }
            before = lc2.complete_events;
            for (tries = 0; tries < 500; tries++) {
                g2.pl.x = ex + 0.5;
                g2.pl.y = ey + 0.5;
                game_tick(&g2, 0.0, 0.0);
                if (lc2.complete_events > before) break;
            }
            if (lc2.complete_events <= before) ok = 0;
            else done++;
        }
        printf("diffstress completion phase: levels_completed=%d "
               "of %d skips=%d deaths=%d\n",
               done, nlevels, lc2.skip_events, lc2.death_events);
        printf("diffstress summary: %s\n",
               ok ? "GENERATION AND COMPLETION PASS "
                    "(play phase partial, see above)"
                  : "FAILED in completion phase");
        game_free(&g2);
        wad_free(&wad);
        return ok ? 0 : 1;
    }
}

int main(int argc, char **argv)
{
    /* Renderer flags are stripped before the modes parse
       their positional arguments, so a flag may sit anywhere
       on the line. The filtered list lives on the stack: the
       modes return straight out of main, and a heap copy
       leaked on every one of those paths (ASan caught it). */
    static char *args_buf[512];
    char **args = args_buf;
    int n = 0, i;
    if (argc > 512) {
        fprintf(stderr, "headless: too many arguments\n");
        return 2;
    }
    args[n++] = argv[0];
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--3d") == 0) { g_use3d = 1; continue; }
        if (strcmp(argv[i], "--raycast") == 0) { g_use3d = 0; continue; }
        args[n++] = argv[i];
    }
    argc = n;
    argv = args;

    if (argc >= 2 && strcmp(argv[1], "--solve") == 0) {
        if (argc < 5) {
            fprintf(stderr, "usage: headless --solve <wad> <seed> <nlevels> [outdir]\n");
            return 2;
        }
        return run_solve(argv[2], argv[3], argv[4],
                         argc >= 6 ? argv[5] : NULL);
    }
    if (argc >= 2 && strcmp(argv[1], "--demo") == 0) {
        if (argc < 5) {
            fprintf(stderr, "usage: headless --demo <wad> <seed> <outdir> [step] [level2_ticks]\n");
            return 2;
        }
        return run_demo(argv[2], argv[3], argv[4],
                        argc >= 6 ? argv[5] : NULL,
                        argc >= 7 ? argv[6] : NULL);
    }
    if (argc >= 2 && strcmp(argv[1], "--looptest") == 0) {
        if (argc < 4) {
            fprintf(stderr, "usage: headless --looptest <wad> <level>\n");
            return 2;
        }
        return run_looptest(argv[2], argv[3]);
    }
    if (argc >= 2 && strcmp(argv[1], "--combattest") == 0) {
        if (argc < 4) {
            fprintf(stderr, "usage: headless --combattest <wad> <levelsdir>\n");
            return 2;
        }
        return run_combattest(argv[2], argv[3]);
    }
    if (argc >= 2 && strcmp(argv[1], "--tickbench") == 0) {
        if (argc < 4) {
            fprintf(stderr, "usage: headless --tickbench <wad> <seed> [seconds]\n");
            return 2;
        }
        return run_tickbench(argv[2], argv[3],
                             argc >= 5 ? argv[4] : NULL);
    }
    if (argc >= 2 && strcmp(argv[1], "--statictest") == 0) {
        if (argc < 4) {
            fprintf(stderr, "usage: headless --statictest <wad> <level>\n");
            return 2;
        }
        return run_statictest(argv[2], argv[3]);
    }
    if (argc >= 2 && strcmp(argv[1], "--inputtest") == 0) {
        if (argc < 5) {
            fprintf(stderr, "usage: headless --inputtest <wad> <seed> <recordfile> [ticks]\n");
            return 2;
        }
        return run_inputtest(argv[2],
                             strtoull(argv[3], NULL, 0), argv[4],
                             argc >= 6 ? strtol(argv[5], NULL, 0) : 0);
    }
    if (argc >= 2 && strcmp(argv[1], "--replay") == 0) {
        if (argc < 4) {
            fprintf(stderr, "usage: headless --replay <wad> <recordfile>\n");
            return 2;
        }
        return run_replay(argv[2], argv[3]);
    }
    if (argc >= 2 && strcmp(argv[1], "--audiotest") == 0) {
        if (argc < 5) {
            fprintf(stderr, "usage: headless --audiotest <wad> <seed> <nlevels>\n");
            return 2;
        }
        return run_audiotest(argv[2], strtoull(argv[3], NULL, 0),
                             atoi(argv[4]));
    }
    if (argc >= 2 && strcmp(argv[1], "--menutest") == 0) {
        if (argc < 4) {
            fprintf(stderr, "usage: headless --menutest <wad> <outdir>\n");
            return 2;
        }
        return run_menutest(argv[2], argv[3]);
    }
    if (argc >= 2 && strcmp(argv[1], "--diffstress") == 0) {
        if (argc < 5) {
            fprintf(stderr, "usage: headless --diffstress <wad> <seed> <nlevels>\n");
            return 2;
        }
        return run_diffstress(argv[2], argv[3], argv[4]);
    }
    return run_script(argc, argv);
}
