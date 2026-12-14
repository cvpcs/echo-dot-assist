/* linemon.c on a bench: what is on a line-level input played out through this Echo's own speakers, and every reason it has to
   keep quiet - the owner's switch, Home Assistant's mute, a server that took the same audio out of the house, an input that
   went away or came back in another shape, and an output that will not have a stream for it.  The satellite around it is
   stood in for: what is being checked is which stream stands open when, that the line's frames reach it, and that the monitor
   reads the jack as a monitor (LINESRC_MONITOR) - never as the source that streams it out, which is a second reader of one
   recorder rather than a second recorder. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "core.h"
#include "linemon.h"
#include "linesrc.h"
#include "sendspin.h"
#include "settings.h"

static int bad;
#define TONE 10000                                          /* what the fake jack puts on every sample: a steady level to measure */
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) bad = 1; }

static long long now_us(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* --- the core: the mute and the lock it is read under --- */
pthread_mutex_t core_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int muted, streamed_out;                  /* Home Assistant's mute; a server taking this audio elsewhere */
int core_muted(void) { return atomic_load(&muted); }
int sendspin_line_live(void) { return atomic_load(&streamed_out); }

/* --- the owner's switch, read by name out of settings.c's table --- */
static atomic_int mon_on;
int settings_on(const char *name) { return !strcmp(name, "line_in_monitor") ? atomic_load(&mon_on) : 0; }

/* --- the assistant's way through it (duck.c): this Echo's default of 16 dB, asked for the same way sendspin.c asks --- */
static atomic_int ducking;
int duck_active(void) { return atomic_load(&ducking); }
float settings_duck_gain(void) { return 0.158f; }              /* -16 dB: settings.c's default music_duck */

/* --- the jack: a shape we set and a supply paced by the clock, as linesrc_file.c paces its stand-in file --- */
static atomic_int have_rate = 48000, have_chs = 2;
static struct {
    pthread_mutex_t lock; long long start; long long given;   /* frames handed to this reader since it started */
} rd[LINESRC_READERS];
static atomic_int read_as_source;                         /* reads asking for the source's place: none may come from linemon */

static long long captured(int who)                        /* frames of the input's own rate that exist by the clock */
{
    int rate = atomic_load(&have_rate);
    if (!rd[who].start || !rate) return 0;
    return (now_us() - rd[who].start) * rate / 1000000;
}

int linesrc_present(void) { return atomic_load(&have_rate) != 0; }
int linesrc_rate(void) { return atomic_load(&have_rate); }
int linesrc_channels(void) { return atomic_load(&have_chs); }

size_t linesrc_waiting(int who)
{
    if (who < 0 || who >= LINESRC_READERS) return 0;
    pthread_mutex_lock(&rd[who].lock);
    long long cap = captured(who) - rd[who].given;
    pthread_mutex_unlock(&rd[who].lock);
    return cap > 0 ? (size_t)cap : 0;
}

size_t linesrc_read(int who, int16_t *dst, size_t frames, size_t *dropped)
{
    if (dropped) *dropped = 0;
    if (who == LINESRC_SOURCE) atomic_fetch_add(&read_as_source, 1);
    if (who < 0 || who >= LINESRC_READERS || !atomic_load(&have_rate) || !frames) return 0;
    pthread_mutex_lock(&rd[who].lock);
    if (!rd[who].start) rd[who].start = now_us();
    long long may = captured(who) - rd[who].given;
    size_t n = (size_t)(may < 0 ? 0 : may < (long long)frames ? may : (long long)frames);
    int chs = atomic_load(&have_chs);
    for (size_t i = 0; i < n * (size_t)chs; i++) dst[i] = TONE;   /* a steady level, so what reaches the output can be weighed */
    rd[who].given += n;
    pthread_mutex_unlock(&rd[who].lock);
    return n;
}

/* The jack in another shape.  On an Echo that is a reopen of the recorder, and linecap.c empties its raw tap when it reopens
   (linecap.h); the bench's readers start over with it, rather than being told a new rate makes everything "older" than what
   they were already given. */
static void jack_shape(int rate, int chs)
{
    for (int i = 0; i < LINESRC_READERS; i++) {
        pthread_mutex_lock(&rd[i].lock);
        rd[i].start = 0; rd[i].given = 0;
        pthread_mutex_unlock(&rd[i].lock);
    }
    atomic_store(&have_chs, chs); atomic_store(&have_rate, rate);
}

/* --- this Echo's output: audio.h's line stream, watched --- */
static struct {
    _Atomic int open, opens, closes, refused;             /* refused: while set, the output will not take one for the line */
    _Atomic long long frames, total;                      /* frames written since this open, and ever */
    _Atomic int rate, chs;                                /* what the stream now running was opened at */
    _Atomic int peak;                                     /* loudest sample it was handed since this open: the duck shows here */
} out;

int line_open(unsigned rate, unsigned channels)
{
    if (atomic_load(&out.refused)) return -1;
    atomic_fetch_add(&out.opens, 1);
    atomic_store(&out.rate, (int)rate); atomic_store(&out.chs, (int)channels);
    atomic_store(&out.frames, 0);
    atomic_store(&out.peak, 0);
    atomic_store(&out.open, 1);
    return 0;
}

int line_write(const void *data, size_t len)
{
    /* as a stream that died under its writer (a mixer's going away, AudioTrack's death): refused while `refused` is set, and
       refused from then on for whatever the writer still believes is open */
    if (!atomic_load(&out.open) || atomic_load(&out.refused)) return -1;
    const int16_t *p = data;                                    /* how loud what it was handed still is: the duck's proof */
    int pk = atomic_load(&out.peak);
    for (size_t i = 0, n = len / sizeof(int16_t); i < n; i++) { int v = p[i] < 0 ? -p[i] : p[i]; if (v > pk) pk = v; }
    atomic_store(&out.peak, pk);
    long long f = (long long)(len / sizeof(int16_t)) / (atomic_load(&out.chs) ? atomic_load(&out.chs) : 1);
    atomic_fetch_add(&out.frames, f);
    atomic_fetch_add(&out.total, f);
    return 0;
}

long long line_queued_us(void) { return 0; }              /* nothing waits here: the bench drains at once */
void line_close(void) { if (!atomic_load(&out.open)) return; atomic_store(&out.open, 0); atomic_fetch_add(&out.closes, 1); }
long long music_prime_us(void) { return 0; }              /* this bench's fresh output swallows nothing as it starts */

/* --- watching it: the thread polls at 50 ms when quiet and at 4 ms while it plays, so a second is plenty --- */
static int opened_(void) { return atomic_load(&out.open); }
static int closed_(void) { return !atomic_load(&out.open); }
static int running_(void) { return linemon_running(); }
static int quiet_(void) { return !linemon_running(); }
static int flowing_(void) { return atomic_load(&out.frames) > 300; }          /* more than a block or two of it */

static int wait_for(int (*what)(void), int ms)
{
    for (int i = 0; i < ms / 20; i++) { if (what()) return 1; usleep(20000); }
    return what();
}

static long long frames_written(void) { return atomic_load(&out.total); }

int main(void)
{
    /* off: the whole feature is a switch away, and nothing is opened for it */
    atomic_store(&mon_on, 0);
    if (!linemon_start()) { printf("FAIL no monitor thread (linesrc_present said no)\n"); return 1; }
    usleep(400000);
    check(!opened_() && !running_(), "switched off: no stream open and the monitor says quiet");
    check(frames_written() == 0, "switched off: nothing of the line reached the output");

    /* on: it opens the jack's shape and starts handing it out */
    atomic_store(&mon_on, 1);
    check(wait_for(opened_, 1000), "switched on: a stream of its own stands open");
    check(atomic_load(&out.rate) == 48000 && atomic_load(&out.chs) == 2, "opened at what the input gives: 48 kHz stereo");
    check(wait_for(flowing_, 1000), "and the line's own frames reach it");
    check(running_(), "the monitor says it is playing");

    /* a server takes the same audio out of the house: the room's copy goes quiet, and no frame goes out meanwhile */
    long long before = frames_written();
    atomic_store(&streamed_out, 1);
    check(wait_for(closed_, 1000), "a server streaming this line: the monitor closes");
    usleep(400000);
    check(frames_written() - before < 200, "...and stays closed while it holds the audio (no double speaker)");

    atomic_store(&streamed_out, 0);
    check(wait_for(opened_, 1000), "the server let go: the monitor opens again");
    check(wait_for(flowing_, 1000), "and plays the jack again");

    /* muted: nothing is to be heard from this Echo, and a monitor that played on would un-mute it */
    atomic_store(&muted, 1);
    check(wait_for(closed_, 1000) && wait_for(quiet_, 500), "Home Assistant's mute: the monitor closes and says quiet");
    usleep(300000);
    check(!opened_(), "...and does not come back while the mute holds");
    atomic_store(&muted, 0);
    check(wait_for(opened_, 1000), "unmuted: it plays again");

    /* while the assistant is on air the line gives way like the music does (duck.c): what you wired into this Echo follows
       what Home Assistant does to the room - the owner's choice for the Amp of 2026-12-11 */
    atomic_store(&out.peak, 0); usleep(300000);
    check(atomic_load(&out.peak) > TONE / 2, "at ease: the line goes out at its own level");
    atomic_store(&ducking, 1); usleep(300000);                  /* let the 30 ms glide finish first */
    atomic_store(&out.peak, 0); usleep(300000);
    check(atomic_load(&out.peak) > 0 && atomic_load(&out.peak) < TONE / 4, "under the assistant it gives way, as music does");
    atomic_store(&ducking, 0); atomic_store(&out.peak, 0); usleep(500000);
    check(atomic_load(&out.peak) > TONE / 2, "...and comes back up when the assistant is done with the room");

    /* the input goes away between reopens, and comes back in another shape: that is a different stream */
    atomic_store(&have_rate, 0);
    check(wait_for(closed_, 1000), "the recorder gone: quiet");
    jack_shape(16000, 1);
    check(wait_for(opened_, 1500), "it came back: a stream again");
    check(atomic_load(&out.rate) == 16000 && atomic_load(&out.chs) == 1, "opened at the new shape rather than the old one's");

    /* an output that will not have it: said once, tried again later, and no busy loop while it refuses */
    long long was = frames_written();
    atomic_store(&out.refused, 1);
    usleep(200000);                                       /* the stream it holds is still good: write failure next block */
    check(wait_for(closed_, 1500), "the output going away under it: it notices and lets go");
    long long opens_at = atomic_load(&out.opens);
    usleep(700000);                                       /* two refusals' worth of backing off, at least */
    check(atomic_load(&out.opens) - opens_at <= 2, "and asks the output again at a distance, not in a loop");
    atomic_store(&out.refused, 0);
    check(wait_for(opened_, 3000), "the output ready again: it takes the line back");
    usleep(300000);                                       /* it sheds what piled up while it was out, then fills again */
    check(frames_written() > was, "...and audio is moving again");

    /* one recorder, two readers (linecap.h): the monitor never reads as the one that streams the line out */
    check(atomic_load(&read_as_source) == 0, "it read the jack as a monitor: never as the source that streams it out");

    printf("%s\n", bad ? "linemon FAILED" : "linemon ok");
    return bad;
}
