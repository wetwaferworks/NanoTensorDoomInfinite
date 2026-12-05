/* mustest.c - validates the MUS parser against a hand-built MUS
   stream with known contents: program change via controller 0,
   note on with explicit volume, note on reusing the channel's last
   volume, a multi-byte delay, pitch wheel, all-notes-off, score end. */
#include <stdio.h>
#include <string.h>
#include "song.h"

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("ok: %s\n", msg); \
    else { printf("FAIL: %s\n", msg); fails++; } \
} while (0)

int main(void)
{
    /* event bytes (score), 20 bytes */
    static const unsigned char events[] = {
        0x40, 0x00, 0x05,             /* prog change ch0 -> 5        */
        0x90, 0xBC, 100, 0x23,        /* note on 60 vol 100, delay 35 */
        0x10, 64,                     /* note on 64, volume reused    */
        0x80, 60, 0x81, 0x48,         /* note off 60, delay 200       */
        0x00, 64,                     /* note off 64                  */
        0x20, 0xFF,                   /* pitch wheel 255              */
        0x30, 11,                     /* system: all notes off        */
        0x50                          /* score end                    */
    };
    unsigned char buf[16 + sizeof events];
    song s;
    char err[128];
    const sng_event *e;

    memcpy(buf, "MUS\x1a", 4);
    buf[4] = (unsigned char)(sizeof events & 0xFF);
    buf[5] = (unsigned char)((sizeof events >> 8) & 0xFF);
    buf[6] = 16; buf[7] = 0;          /* scoreStart */
    buf[8] = 1;  buf[9] = 0;          /* channels */
    buf[10] = 0; buf[11] = 0;         /* secondary channels */
    buf[12] = 0; buf[13] = 0;         /* instrCnt */
    buf[14] = 0; buf[15] = 0;         /* reserved */
    memcpy(buf + 16, events, sizeof events);

    if (mus_load(buf, (int)sizeof buf, &s, err, sizeof err) != 0) {
        printf("FAIL: mus_load: %s\n", err);
        return 1;
    }
    CHECK(s.fixed_tps == 140, "fixed 140 ticks/sec");
    CHECK(s.perc_chan == 15, "percussion channel 15");
    CHECK(s.total_ticks == 235, "total ticks 235");
    CHECK(s.nev == 8, "8 events including END");
    if (s.nev == 8) {
        e = &s.ev[0];
        CHECK(e->kind == EV_PROGRAM && e->tick == 0 && e->a == 5,
              "event 0: program change to 5 at tick 0");
        e = &s.ev[1];
        CHECK(e->kind == EV_NOTE_ON && e->tick == 0 && e->a == 60 && e->b == 100,
              "event 1: note on 60 vol 100 at tick 0");
        e = &s.ev[2];
        CHECK(e->kind == EV_NOTE_ON && e->tick == 35 && e->a == 64 && e->b == 100,
              "event 2: note on 64 at tick 35, volume reused (100)");
        e = &s.ev[3];
        CHECK(e->kind == EV_NOTE_OFF && e->tick == 35 && e->a == 60,
              "event 3: note off 60 at tick 35");
        e = &s.ev[4];
        CHECK(e->kind == EV_NOTE_OFF && e->tick == 235 && e->a == 64,
              "event 4: note off 64 at tick 235 (multi-byte delay)");
        e = &s.ev[5];
        CHECK(e->kind == EV_BEND && e->tick == 235 && e->val == 2032,
              "event 5: pitch wheel 255 -> bend +2032 (semitones*1024)");
        e = &s.ev[6];
        CHECK(e->kind == EV_CTRL && e->a == CTL_ALL_NOTES_OFF,
              "event 6: system event 11 -> all notes off");
        e = &s.ev[7];
        CHECK(e->kind == EV_END, "event 7: end");
    }
    song_free(&s);
    printf(fails ? "MUSTEST FAILED (%d)\n" : "MUSTEST PASSED\n", fails);
    return fails != 0;
}
