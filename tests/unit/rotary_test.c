/* buttons.c's knob reader (board.rotary): what the Echo Link Amp's rotary encoder does with its pulses.  Its kernel
 * driver counts them and reports relative deltas; the device tree names the axis "volumectrl" (which mainline's
 * rotary-encoder maps to nothing), so the driver declares REL_X and REL_Y both, and it sets linux,rollover, which makes
 * the end of its travel arrive as one huge delta.  Events come through a FIFO as they would from /dev/input/event3.
 *
 * board.rotary_per_step says how many pulses make one step (4 here); what is left under a step waits for the next
 * pulses and cancels against a turn back; one frame never carries more than two steps; the press of the knob is no step;
 * and the first axis to move is taken as the knob's, so the other changes nothing.  Run twice: the second time with
 * HASSMIC_ROTARY=6:1 (six pulses a step, clockwise down) and REL_Y moving first - which is also how the knob is tuned on
 * a unit before its numbers are measured.
 *   rotary_test keypad            (/dev/null stands in for the keypad this test's board does not have) */
#include "board.h"
#include "buttons.h"
#include <fcntl.h>
#include <linux/input.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef TEST_ROTARY
#define TEST_ROTARY "build/rotary_test.fifo"
#endif

const struct board board = { .rotary = TEST_ROTARY, .rotary_per_step = 4 };      /* no grab_keys: a FIFO has nothing to grab */

static atomic_int ups, downs, fails, fd, ptold;

/* A board without rotary_points is asked for the keys' step (points 0); one whose control is a knob is asked for a point
   of the volume per turn, which main.c takes silently and tells Home Assistant once the hand pauses. */
static void on_volume(int d, int points) { if (points) ptold++; if (d > 0) ups++; else downs++; }
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }
static void settle(void) { usleep(80000); }        /* the reader is waiting in read(): a pause is all it needs */

static void ev(int type, int code, int value)
{
    struct input_event e; memset(&e, 0, sizeof e);
    e.type = type; e.code = code; e.value = value;
    if (write(fd, &e, sizeof e) != sizeof e) perror("write");
}
static void frame(int code, int value) { ev(EV_REL, code, value); ev(EV_SYN, SYN_REPORT, 0); }

int main(int argc, char **argv)
{
    struct button_handler h = { .volume = on_volume };
    if (argc != 2) return 2;
    const char *tune = getenv("HASSMIC_ROTARY");      /* "<counts>:<inverted>", as knob tuning is done on a unit */
    unlink(TEST_ROTARY);
    if (mkfifo(TEST_ROTARY, 0600)) { perror("mkfifo"); return 2; }
    fd = open(TEST_ROTARY, O_RDWR);                 /* the reader's open does not block, nor see EOF */
    if (fd < 0) { perror("open fifo"); return 2; }
    buttons_start(argv[1], &h);                     /* its answer is about the keypad; the knob has its own reader */
    settle();

    if (!tune) {
        frame(REL_X, 4); settle();
        check(ups == 1 && downs == 0, "a turn's four pulses: one step up");

        frame(REL_X, 2); settle();
        check(ups == 1, "half of them: nothing yet, the counts wait for the rest");
        frame(REL_X, 2); settle();
        check(ups == 2, "the rest of that turn: the step now");

        frame(REL_X, 3); settle(); frame(REL_X, 1); settle();
        check(ups == 3, "three pulses then one more: a step when they add up");

        frame(REL_X, 5); settle();
        check(ups == 4, "five pulses: a step and one left over");
        frame(REL_X, -4); settle();
        check(ups == 4 && downs == 0, "a turn back spends the leftover pulse first: no step down yet");
        frame(REL_X, -2); settle();
        check(downs == 1, "...and the next pulses past it are one step down");

        frame(REL_X, -200); settle();
        check(downs == 3, "the counter's rollover (one huge delta) stays two steps, not a hundred");

        ev(EV_KEY, BTN_LEFT, 1); ev(EV_SYN, SYN_REPORT, 0); settle();
        ev(EV_KEY, BTN_LEFT, 0); ev(EV_SYN, SYN_REPORT, 0); settle();
        check(ups == 4 && downs == 3, "the press of the knob is no volume step");
        check(ptold == 0, "a board without rotary_points is asked for steps, never for points");
    } else if (!strcmp(tune, "1:1:1")) {
        /* The Echo Link Amp's own numbers (devices/kyanite/board.c), replayed as its trace wrote them: one count per frame,
         * a careful half-turn 6-7 counts, clockwise negative REL_X - inverted so clockwise is up, and every count one
         * percentage point of the volume (board.rotary_points): the feel of a Hi-Fi dial, silent under the hand. */
        for (int i = 0; i < 7; i++) frame(REL_X, -1); settle();
        check(ups == 7 && downs == 0, "a unit's careful half-turn (7 counts) is seven points up");
        for (int i = 0; i < 7; i++) frame(REL_X, -1); settle();
        check(ups == 14, "the next half-turn is seven more, with nothing left waiting: one count is one point");
        for (int i = 0; i < 8; i++) frame(REL_X, 1); settle();       /* its quick spin back: 35-40 counts a second */
        check(downs == 8 && ups == 14, "a quick spin the other way is eight points down");
        frame(REL_X, -200); settle();
        check(ups == 16, "the counter's rollover (one huge delta) stays two points, not a hundred");
        check(ptold == ups + downs, "every one of them was a turn of a knob, not a press of a key");
    } else {
        frame(REL_Y, 6); settle();
        check(downs == 1 && ups == 0, "inverted and six pulses a step: REL_Y's turn clockwise goes down");
        frame(REL_X, 6); settle();
        check(downs == 1 && ups == 0, "the axis that moved first is the knob's: the other one is ignored");
    }

    close(fd);
    printf("%s: %d failure%s\n", fails ? "FAIL" : "ok", fails, fails == 1 ? "" : "s");
    return fails != 0;
}
