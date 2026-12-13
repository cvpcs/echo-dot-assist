/* The PC stand-in for a line-level input (linesrc.h): HASSMIC_FAKE_LINE names a raw s16le file, which is handed out as if
 * it had just been captured.  A test that streams this Echo's Line In to Music Assistant (tests/fake_ma_source.py) then
 * sees the same shape of audio a turntable gives an Amp, and nothing here needs a device.
 *
 * It paces itself by the clock: only as many frames as time has passed since the first read are offered, so the sender's
 * rules about capture that went stale unread are exercised the way they are on an Echo - a stand-in that returned the
 * whole file at once would hide them.  At its end it starts over (a jack keeps whatever is plugged into it). */
#include "linesrc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static struct {
    char path[512];
    unsigned rate, channels;
    FILE *f;
    long long start_us, given, total;         /* when it started, frames handed out, frames in the file (0 unknown) */
} e;

static long long now_us(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* "<file>[:<rate>[:<channels>]]", 48000 and 2 by default: what the Amp's jack gives, and what a board that names its
 * input at all can be asked to prove.  HASSMIC_FAKE_LINE_ONCE makes the end of the file the end of the audio - a line
 * whose record ran out - instead of the loop, so a test can watch the signal go from present to absent. */
static int once;

static void parse(void)
{
    const char *v = getenv("HASSMIC_FAKE_LINE");
    if (!v || !*v) { e.path[0] = 0; return; }
    once = getenv("HASSMIC_FAKE_LINE_ONCE") != NULL;
    const char *c1 = strchr(v, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
    size_t n = (c1 ? (size_t)(c1 - v) : strlen(v));
    if (n >= sizeof e.path) n = sizeof e.path - 1;
    memcpy(e.path, v, n); e.path[n] = 0;
    e.rate = c1 ? (unsigned)strtoul(c1 + 1, NULL, 10) : 48000;
    e.channels = c2 ? (unsigned)strtoul(c2 + 1, NULL, 10) : 2;
    if (!e.rate) e.rate = 48000;
    if (!e.channels) e.channels = 2;
}

int linesrc_present(void)
{
    if (!e.path[0]) parse();
    return e.path[0] != 0;
}

int linesrc_rate(void) { return linesrc_present() ? (int)e.rate : 0; }
int linesrc_channels(void) { return linesrc_present() ? (int)e.channels : 0; }

size_t linesrc_waiting(void)
{
    if (!linesrc_present() || !e.start_us) return 0;
    long long cap = (now_us() - e.start_us) * (long long)e.rate / 1000000 - e.given;   /* "captured", not handed out */
    if (once && e.total && cap > e.total - e.given) cap = e.total - e.given;           /* the record ended: nothing is pending */
    return cap > 0 ? (size_t)cap : 0;
}

/* the whole file's frames, so that "it ends" can be honoured (HASSMIC_FAKE_LINE_ONCE) */
static long long file_frames(void)
{
    if (fseek(e.f, 0, SEEK_END)) return 0;
    long long sz = ftell(e.f);
    fseek(e.f, 0, SEEK_SET);
    return sz > 0 ? sz / ((long long)e.channels * (long long)sizeof(int16_t)) : 0;
}

size_t linesrc_read(int16_t *dst, size_t frames, size_t *dropped)
{
    if (dropped) *dropped = 0;                      /* this input cannot be read late */
    if (!linesrc_present() || !frames) return 0;
    if (!e.f && !(e.f = fopen(e.path, "rb"))) return 0;
    if (!e.total && (e.total = file_frames()) <= 0) return 0;         /* empty or unreadable: nothing on the line */

    long long us = now_us();
    if (!e.start_us) e.start_us = us;
    long long may = (us - e.start_us) * (long long)e.rate / 1000000 - e.given;   /* what has been "captured" by now */
    if (once && may > e.total - e.given) may = e.total - e.given;                 /* a record that ran out stays out */
    if (may <= 0) return 0;
    size_t n = frames < (size_t)may ? frames : (size_t)may;

    size_t got = 0;
    while (got < n) {
        size_t r = fread(dst + got * e.channels, sizeof(int16_t), (n - got) * e.channels, e.f);
        if (!r) {                                   /* the file ran out: the jack goes on with what comes next */
            clearerr(e.f);
            if (fseek(e.f, 0, SEEK_SET)) return got;
            continue;
        }
        got += r / e.channels;
        if (r % e.channels) fseek(e.f, -(long)(r % e.channels * sizeof(int16_t)), SEEK_CUR);
    }
    e.given += got;
    return got;
}
