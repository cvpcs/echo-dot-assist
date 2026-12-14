/* linemon.h: what is on a line-level input, heard through this Echo's own speakers (the Echo Link Amp).

   One thread, its own reader of the line's tap (linesrc.h) and one output stream of its own (audio.h) - like Sendspin's
   music player and a music plugin's, so Home Assistant can be saying something on the voice stream while the record plays
   beside it.  What makes it come down under a reply is the gain that stream shares with the music's: main.c's mix_apply()
   hands audio_music_gain() the model's curve for the Music volume, and every kind ducked at the music's level lives inside
   that number (docs/re-kyanite.md "Line In"; the owner's choice of 2026-12-11 - follow the music gain, so Home Assistant
   needs no new entity to be told and the Amp behaves like the amp it is).  Nothing in this file turns a volume by itself.

   What was measured for it: the input itself, its rate and channels (docs/re-kyanite.md "Line In"), and that this cannot be
   a second AudioRecord of its own - Fire OS's policy lets a second recorder start only beside the assistant's own sources
   (startInput_fosExt_allowMultipleInputStreams, docs/re-checkers.md, audio_android.c), and 2998 is not one of them - which is
   why the monitor reads linecap's raw tap as a second reader instead.  The playing out of it has not been heard on a unit
   yet: an Amp wired to a record has to say whether 20 ms blocks through a fourth player of ours sound the way an amp should. */
#include "linemon.h"

#include "audio.h"
#include "core.h"
#include "duck.h"
#include "linesrc.h"
#include "sendspin.h"
#include "settings.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* The block handed to the output at a time, counted in frames of the input's own rate.  20 ms is what the phone's and a
 * plugin's players move at: small enough that turning the knob feels immediate and an underrun costs a twentieth of a note,
 * big enough that this thread is nowhere near busy. */
#define MON_BLOCK_MS 20
#define MON_BUF (4096 * 2)                            /* int16s: 42 ms of stereo at 48 kHz, so any ask here fits */

static _Atomic int running;                           /* what the thread last decided (linemon_running) */

static long long now_us(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* Does anyone want the line out of this Echo's speakers right now?  The owner's switch first, read anew every pass: the page
 * answers at once, and an import or preset that switches it off needs no restart.  Then the mute - Home Assistant's mute, or a
 * hardware one where a model has it, means nothing is to be heard from this Echo, and a monitor that played on through it
 * would be a way of un-muting an Echo someone just silenced; it closes, and opens again when the mute lets go.  Do-not-disturb
 * does not: DND never kept a signal wired into an amplifier from reaching it, and here it only turns what the assistant
 * itself makes (main.c).  And a server that is taking this same audio out of the house right now (sendspin_line_live) has the
 * room covered already - the same record from two places tens of milliseconds apart is not stereo but a flanger. */
static int wanted(int *rate, int *chs)
{
    pthread_mutex_lock(&core_lock);                   /* settings_on() and core_muted() are documented with the lock held; both
                                                         are one table read and two flags, so this never waits on an audio path */
    int on = settings_on("line_in_monitor") && !core_muted();
    pthread_mutex_unlock(&core_lock);
    if (!on || sendspin_line_live()) return 0;
    int r = linesrc_rate(), c = linesrc_channels();   /* no jack, or its recorder refused: quiet until it is back */
    if (!r || !c) return 0;
    *rate = r; *chs = c;
    return 1;
}

/* Whatever piled up in the tap while nobody read it goes: the monitor plays what is on the jack now, not what was on it half a
   second ago.  Bounded by its own reads, so a jack that never stops feeding still starts within a block of live audio. */
static void shed(int rate)
{
    static int16_t scratch[MON_BUF];
    while (linesrc_waiting(LINESRC_MONITOR) > (size_t)rate / 20 &&           /* more than 50 ms behind: not worth playing */
           linesrc_read(LINESRC_MONITOR, scratch, MON_BUF / 2, NULL)) {}
}

/* The silence a fresh output wants before real audio, where the backend says its player takes a mouthful as it starts
   (audio_android.c: AudioTrack's buffer, ~137 ms on the Show 5).  Without it a monitor switched on in the middle of a record
   starts late by exactly that, and s_queued_us() has no idea of it until the first callback lands. */
static void prime(int rate, int chs)
{
    long long us = music_prime_us();
    static int16_t zeros[MON_BUF];
    size_t frames = us > 0 ? (size_t)(us * rate / 1000000) : 0;
    while (frames) {
        size_t n = frames > MON_BUF / (size_t)chs ? MON_BUF / (size_t)chs : frames;
        if (line_write(zeros, n * (size_t)chs * sizeof zeros[0])) return;      /* the output is not there: the caller retries */
        frames -= n;
    }
}

/* Under the assistant, ours or another Echo's (duck.c): what Sendspin, a phone's Bluetooth audio and a music plugin each do
   to their own audio on the way out.  Written here rather than called from resample.h's music_duck() because that one is
   stereo by construction (`s[2i]`, `s[2i+1]`) while this input can be mono - a record source that answers with one channel -
   and on the Amp is two.  The same 30 ms glide, so it gives way at the pace the rest of the Echo does; on top of that the
   whole stream already rides the Music volume's gain in the backend (audio.h), which is what makes the knob turn it down. */
static void duck_run(int16_t *s, size_t frames, unsigned chs, unsigned rate, float *g, float target)
{
    const float k = 1.0f / (0.030f * (float)rate);
    if (*g == 1 && target == 1) return;
    for (size_t i = 0; i < frames; i++) {
        *g += (target - *g) * k;
        if (fabsf(*g - target) < 1e-4f) *g = target;                /* there exactly, so that 1 leaves the samples alone */
        for (unsigned c = 0; c < chs; c++)
            s[i * chs + c] = (int16_t)lrintf(s[i * chs + c] * *g);
    }
}

static void *mon_thread(void *arg)
{
    static int16_t buf[MON_BUF];
    int open_rate = 0, open_chs = 0, refused_said = 0;
    float duck_g = 1;                                       /* the assistant's way through the line, gliding (duck_run) */
    long long fail_until = 0, dropped_said = 0;
    (void)arg;

    while (1) {
        int rate = 0, chs = 0;
        if (!wanted(&rate, &chs)) {
            if (open_rate) {                                  /* switched off, muted, or a server took the line: stop */
                line_close();
                open_rate = open_chs = 0;
                fprintf(stderr, "line monitor: quiet\n");
            }
            atomic_store(&running, 0);
            usleep(50000);                                    /* twice a heartbeat is soon enough to answer the page */
            continue;
        }

        if (!open_rate) {
            if (fail_until && now_us() < fail_until) { usleep(100000); continue; }   /* it refused just now: back off again later */
            if (line_open((unsigned)rate, (unsigned)chs)) {
                fail_until = now_us() + 2000000;
                if (!refused_said) {
                    fprintf(stderr, "line monitor: this Echo's output would not take a stream for the line\n");
                    refused_said = 1;
                }
                continue;
            }
            shed(rate);                                       /* whatever the last half second held is nobody's business */
            prime(rate, chs);
            open_rate = rate; open_chs = chs;
            atomic_store(&running, 1);
            fprintf(stderr, "line monitor: %d Hz, %d channel%s out through this Echo\n", rate, chs, chs > 1 ? "s" : "");
            continue;
        }
        if (rate != open_rate || chs != open_chs) {           /* the recorder came back in another shape: that is another stream */
            line_close();
            open_rate = open_chs = 0;
            continue;
        }

        size_t fits = sizeof buf / sizeof buf[0] / (size_t)chs;
        size_t ask = (size_t)rate * MON_BLOCK_MS / 1000;
        if (!ask) ask = 1;
        if (ask > fits) ask = fits;

        size_t dropped = 0;
        size_t got = linesrc_read(LINESRC_MONITOR, buf, ask, &dropped);
        if (!got) { usleep(4000); continue; }                 /* between blocks of the same record: nothing new came */
        duck_run(buf, got, (unsigned)chs, (unsigned)rate, &duck_g, duck_active() ? settings_duck_gain() : 1);
        if (line_write(buf, got * (size_t)chs * sizeof buf[0])) {
            line_close();                                     /* the stream died under us: said, then tried again shortly */
            open_rate = open_chs = 0;
            fail_until = now_us() + 500000;
            fprintf(stderr, "line monitor: the output went away\n");
            continue;
        }
        if (dropped && now_us() - dropped_said > 60000000) {   /* we fell behind the jack: what is heard skipped forward */
            dropped_said = now_us();
            fprintf(stderr, "line monitor: %.0f ms of the line went unread (%zu frames)\n", (double)dropped * 1000 / rate, dropped);
        }
    }
    return NULL;
}

int linemon_start(void)
{
    if (!linesrc_present()) return 0;                         /* no line-level input on this model: not even a thread */
    pthread_t t;
    if (pthread_create(&t, NULL, mon_thread, NULL)) { perror("linemon: pthread_create"); return 0; }
    pthread_detach(t);
    return 1;
}

int linemon_running(void) { return atomic_load(&running); }
