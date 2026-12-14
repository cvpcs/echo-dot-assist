/* Line In as the assistant's ears (linecap.h): a line-level input recorded through the model's own audio backend, mixed
 * down to 16 kHz mono.  What plays back is untouched: replies, sounds and music stay on the model's output path, which
 * on the Amp feeds its power amplifier as stock does.
 *
 * The recorder itself belongs to the backend that owns this machine's audio (audio_android.c): it is there that
 * android::AudioRecord is reached, with a source and channel mask this file only names.  What is left here - the tries a
 * board lists, what was refused and why, a stalled input reopened, the mix-down - is the same on any of them and testable
 * without one (tests/unit/linecap_test.c stands in for those three calls). */
#include "linecap.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static long long lc_now_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* --- the mix-down -------------------------------------------------------------------------------------------- */

void lc_down_reset(struct lc_down *d, unsigned rate, unsigned channels)
{
    d->r = rate >= 16000 && rate % 16000 == 0 ? rate / 16000 : 1;
    d->ch = channels >= 1 && channels <= 2 ? channels : 1;
    d->n = 0; d->acc = 0;
}

/* The r frames of a group are summed with equal weight and divided: a moving average, which nulls at 16 kHz and every
 * multiple of it.  That is what this input needs - speech into Home Assistant's pipeline - and its price is named here
 * rather than hidden: at three it costs about -3 dB at the top of the 8 kHz band (-1 dB by 4 kHz), so music taken in this
 * way loses some of its air.  A source whose treble matters (another Echo over Bluetooth, line level) wants a filter of
 * its own and another path, not this one.
 *
 * The mean of samples in range is itself in range, so nothing here can overflow; the clamp only keeps the compiler to its
 * word.  A group that ends short of r frames stays in d->acc/n: the block boundary means nothing to it. */
size_t lc_down_run(struct lc_down *d, const int16_t *in, size_t frames, int16_t *out, size_t out_max)
{
    size_t n = 0;
    for (size_t f = 0; f < frames && n < out_max; f++) {
        const int16_t *fr = in + f * d->ch;
        d->acc += fr[0];
        if (d->ch > 1) d->acc += fr[1];            /* the two lines summed: what Android's own downmix would make */
        if (++d->n < d->r) continue;
        long v = d->acc / (long)(d->r * d->ch);
        out[n++] = (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
        d->acc = 0; d->n = 0;
    }
    return n;
}

/* --- the raw tap: every block as the recorder gave it, for a reader that is not listening for a voice ---------------- */

/* 32768 samples = 341 ms of 48 kHz stereo.  Big enough that a source sender woken late still has fresh audio (Music
 * Assistant drops capture older than 500 ms as backlog rather than play it late), small enough to be nothing on an Echo's
 * /data-less memory.  A power of two so the indices need one AND each. */
#define LC_RING 32768                            /* int16s */
static int16_t lc_ring[LC_RING];
static size_t lc_wp;                             /* where the next sample goes (always a whole number of frames in) */
/* One place in the ring per reader (linecap.h): what one of them has not reached is no reason to hold another up, so a
 * monitor that was closed for an hour costs only itself, and a source sender woken late loses only its own audio.  Each
 * reader's `dropped` counts what it alone never took; nothing here ever waits for anybody. */
static size_t lc_rp[LC_READERS], lc_dropped[LC_READERS];
static int lc_started[LC_READERS];               /* a reader that never looked is given this moment, not all it slept through */
static unsigned lc_ch, lc_rate;                  /* the shape of the ring's frames (0 channels: nothing open to tap) */
/* A lock rather than a lock-free ring: with several readers on one producer there is no single index to leave alone.  It is
 * held only across a memcpy of at most a chunk (a source sender asks for 25 ms at a time, a monitor for one block's
 * worth), never across a wait, so the capture thread cannot be delayed by a reader that is not looking. */
static pthread_mutex_t lc_raw_lock = PTHREAD_MUTEX_INITIALIZER;

/* the oldest sample still in the ring, at a frame start: everything before it was written over (lock held) */
static size_t lc_oldest(void)
{
    if (lc_wp <= LC_RING) return 0;
    size_t first = lc_wp - LC_RING;
    return lc_ch ? first - first % lc_ch : first;
}

/* where this reader stands, and so what it can still be given (lock held, counted by nobody): a reader that has not
 * looked yet starts at this moment, one that fell a whole ring behind starts where the readable audio starts */
static size_t lc_from(int who)
{
    if (!lc_started[who]) return lc_wp;
    size_t first = lc_oldest();
    return lc_rp[who] > first ? lc_rp[who] : first;
}

/* the capture thread's side: n int16s of a block as it came (called with c.at open, before the mix-down) */
static void lc_raw_write(const int16_t *in, size_t n)
{
    if (!lc_ch || !n) return;
    n -= n % lc_ch;                               /* half a frame is no one's audio, and it would misalign every reader */
    if (!n) return;
    pthread_mutex_lock(&lc_raw_lock);
    for (size_t o = 0; o < n; ) {                 /* the newest bytes simply win whatever no reader reached yet */
        size_t tail = LC_RING - (lc_wp & (LC_RING - 1)), c_ = n - o < tail ? n - o : tail;
        memcpy(lc_ring + (lc_wp & (LC_RING - 1)), in + o, c_ * sizeof lc_ring[0]);
        lc_wp += c_; o += c_;
    }
    pthread_mutex_unlock(&lc_raw_lock);
}

static void lc_raw_reset(void)
{
    pthread_mutex_lock(&lc_raw_lock);
    lc_wp = 0;
    for (int i = 0; i < LC_READERS; i++) { lc_rp[i] = 0; lc_dropped[i] = 0; lc_started[i] = 0; }
    pthread_mutex_unlock(&lc_raw_lock);
}

int linecap_raw_rate(void) { return lc_ch ? (int)lc_rate : 0; }
int linecap_raw_channels(void) { return lc_ch; }

size_t linecap_raw_waiting(int who)
{
    if (!lc_ch || who < 0 || who >= LC_READERS) return 0;
    pthread_mutex_lock(&lc_raw_lock);
    size_t n = (lc_wp - lc_from(who)) / lc_ch;
    pthread_mutex_unlock(&lc_raw_lock);
    return n;
}

size_t linecap_raw_read(int who, int16_t *dst, size_t frames, size_t *dropped)
{
    if (!lc_ch || !frames || who < 0 || who >= LC_READERS) return 0;
    pthread_mutex_lock(&lc_raw_lock);
    size_t from = lc_from(who);
    if (lc_started[who] && lc_rp[who] < from)     /* the frames it never reached are gone: said once, then it picks up */
        lc_dropped[who] += (from - lc_rp[who]) / lc_ch;
    lc_started[who] = 1;
    lc_rp[who] = from;
    size_t have = (lc_wp - lc_rp[who]) / lc_ch;
    size_t n = frames < have ? frames : have;
    for (size_t o = 0, s = n * lc_ch; o < s; ) {
        size_t tail = LC_RING - (lc_rp[who] & (LC_RING - 1)), c_ = s - o < tail ? s - o : tail;
        memcpy(dst + o, lc_ring + (lc_rp[who] & (LC_RING - 1)), c_ * sizeof lc_ring[0]);
        lc_rp[who] += c_; o += c_;
    }
    if (dropped) { *dropped = lc_dropped[who]; lc_dropped[who] = 0; }
    pthread_mutex_unlock(&lc_raw_lock);
    return n;
}

/* --- the capture: one recorder, from the candidate list a board names ------------------------------------------ */

static struct {
    const struct board_input *list;   /* what the board named to try, so that a reopen starts from the top again */
    struct board_input at;            /* the source, rate, mask and channels it opened (source 0: nothing open) */
    struct lc_down down;              /* the mix-down's state between reads */
    int empties;                      /* waits that brought nothing since the line last moved */
    char why[120];                    /* why the last try was refused, for the log (linecap_why) */
} c = { .why = "not tried" };

const char *linecap_why(void) { return c.why; }
static void lc_say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void lc_say(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(c.why, sizeof c.why, fmt, ap); va_end(ap);
}

/* What is converted but not handed out yet, and what one read asks for: no more than the ring has room for once mixed
 * down (below), so a source at 16 kHz - where one sample in is one sample out - cannot outrun it. */
#define LC_OUT_MAX (LC_BLOCK * 8)                 /* 160 ms at 16 kHz: beyond that we would only delay what we hear */
static int16_t lc_out[LC_OUT_MAX];
static size_t lc_out_n;
/* The block handed out lives beside the ring, in one of two buffers turned over each read: a caller may still be reading
 * the block it was given when this returns (audio.h), so the ring itself - which moves under what is left in it - must
 * never be what a caller holds. */
static int16_t lc_blk[2][LC_BLOCK];
static int lc_alt;
static int16_t lc_in[LC_BLOCK * 3 * 2 * 2];       /* bytes for two channels at 48 kHz, three blocks of 16 kHz long */

/* A recorder that stops delivering (its input taken by another app, audioserver restarted) is reopened after this many
 * reads that waited their full wait and brought nothing, as audio_android.c's cap_read does with a stalled micAsr.  Both
 * overridable so that a test need not wait them out for real (make unit-linecap shortens them). */
#ifndef LC_STALLS
#define LC_STALLS 3
#endif
#ifndef LC_WAIT_MS
#define LC_WAIT_MS 1500                         /* how long one block is waited for before it counts as nothing coming */
#endif

static void lc_stop(void)
{
    if (!c.at.source) return;
    line_rec_close();
    c.at.source = 0;
    lc_ch = lc_rate = 0;                        /* whoever streams the line whole (linesrc.h) stops with it */
    lc_raw_reset();
}

/* one candidate: the HAL behind AudioFlinger answers a refusal with a number and no word of what it disliked, so every
 * parameter that could be the reason goes into the line. */
static int lc_try(const struct board_input *in)
{
    /* a quarter second of frames: Android allows a second, and this keeps a reader woken late from losing the line */
    int st = line_rec_open(in->source, in->rate, in->mask, in->rate / 4);
    if (st) {
        lc_say("source %d at %u Hz mask %#x refused (%d)", in->source, in->rate, in->mask, st);
        return -1;
    }
    c.at = *in;
    if (!c.at.channels) c.at.channels = 1;
    lc_down_reset(&c.down, c.at.rate, c.at.channels);
    lc_rate = c.at.rate; lc_ch = c.at.channels;     /* the raw tap carries this shape from the next byte on */
    lc_raw_reset();
    lc_out_n = 0; c.empties = 0; lc_alt = 0;       /* the next block goes back into the buffer a caller cannot hold */
    fprintf(stderr, "audio: Line In: recording source %d, %u Hz, %u channel%s, mask %#x\n",
            c.at.source, c.at.rate, c.at.channels, c.at.channels > 1 ? "s" : "", c.at.mask);
    return 0;
}

/* every try of a list, in order: 0 when one of them opened */
static int lc_walk(const struct board_input *in)
{
    for (const struct board_input *t = in; t && t->source; t++) {
        if (t->rate % 16000) { lc_say("%u Hz is not a whole multiple of 16000", t->rate); continue; }
        if (lc_try(t) == 0) return 0;
    }
    return -1;
}

/* Reopened after a stall or a dead recorder: the whole list again from the top, not only the input that was working.
 * What answered a moment ago can start being refused - audioserver came back, another app took the input - and then it is
 * the board's next try that answers, while waiting it out on a source that no longer does only leaves the assistant deaf.
 * Where nothing opens, cap_read asks again in a second (audio_android.c). */
static void lc_reopen(const char *what)
{
    struct board_input last = c.at;
    lc_stop();
    if (lc_walk(c.list ? c.list : &last))
        fprintf(stderr, "audio: Line In: %s, and nothing to reopen it with: %s\n", what, linecap_why());
}

int linecap_open(const struct board_input *in, unsigned *rate, unsigned *channels)
{
    lc_stop();
    c.list = in;
    if (!in || !in[0].source) { lc_say("this model names no input to record"); return -1; }
    if (lc_walk(in)) return -1;
    if (rate) *rate = c.at.rate;
    if (channels) *channels = c.at.channels;
    return 0;
}

int linecap_source(void) { return c.at.source; }

/* Nothing here comes back negative: a capture thread takes that as the end of its audio and gives up (main.c), while a
 * line input refused, taken over or gone is something to keep trying for.  Where it ends up with nothing open, the next
 * cap_read opens it again (audio_android.c). */
int linecap_read(const void **data)
{
    if (!c.at.source) return 0;
    long long until = lc_now_ms() + LC_WAIT_MS;

    while (lc_out_n < LC_BLOCK) {
        size_t bytes = (LC_OUT_MAX - lc_out_n) * c.down.r * c.down.ch * sizeof(int16_t);
        if (bytes > sizeof lc_in) bytes = sizeof lc_in;
        long n = line_rec_read(lc_in, bytes);
        if (n > 0) {
            c.empties = 0;
            lc_raw_write(lc_in, (size_t)n / sizeof(int16_t));       /* the line whole, before any of it is mixed away */
            lc_out_n += lc_down_run(&c.down, lc_in, (size_t)n / (c.down.ch * sizeof(int16_t)),
                                    lc_out + lc_out_n, LC_OUT_MAX - lc_out_n);
            continue;
        }
        if (n < 0) {                          /* the recorder is gone: said once, then reopened like a stalled one */
            static long said;
            if (n != said) { lc_say("the recorder failed (%ld)", n); fprintf(stderr, "audio: Line In: %s\n", c.why); said = n; }
            char what[120]; snprintf(what, sizeof what, "%s", c.why);
            lc_reopen(what);
            return 0;
        }
        if (lc_now_ms() >= until) break;
        usleep(4000);
    }

    if (lc_out_n < LC_BLOCK) {
        if (++c.empties < LC_STALLS) return 0;
        lc_say("nothing came from source %d for %d reads", c.at.source, LC_STALLS);
        char what[120]; snprintf(what, sizeof what, "%s", c.why);
        fprintf(stderr, "audio: Line In: %s, reopening\n", what);
        lc_reopen(what);
        return 0;
    }

    int16_t *block = lc_blk[lc_alt ^= 1];
    memcpy(block, lc_out, LC_BLOCK * sizeof(int16_t));
    size_t rest = lc_out_n - LC_BLOCK;
    if (rest) memmove(lc_out, lc_out + LC_BLOCK, rest * sizeof lc_out[0]);
    lc_out_n = rest;
    *data = block;
    return (int)(LC_BLOCK * sizeof(int16_t));
}

void linecap_close(void)
{
    lc_stop();
    lc_out_n = 0; c.empties = 0;
}
