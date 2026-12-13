/* What Line In makes of what it is given (linecap.c): the mix-down, the tries a board lists, an input that goes quiet and
 * one that fails outright - against a recorder of the test's own, which stands in for the three calls linecap.c asks of a
 * model's audio backend.  Run by `make unit-linecap`, which shortens the waits a stalled input is waited out over. */
#include "linecap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* --- the recorder of the model, in the test's own words ------------------------------------------------------ */

static struct {
    int opens, closes, refused;           /* what was asked of it */
    int no[4];                            /* sources it refuses for good */
    int src, rate, mask, ch;              /* what is open now */
    int feed;                             /* 1: samples come, 0: nothing ready, -1: the recorder fails */
    const short *pcm; size_t pcm_n, pcm_at;   /* ... and what it hands out, in frames of ch channels */
} rec;

int line_rec_open(int source, unsigned rate, unsigned mask, unsigned frames)
{
    (void)frames;
    rec.opens++;
    for (int i = 0; i < 4; i++) if (rec.no[i] == source) { rec.refused++; return -2; }
    rec.src = source; rec.rate = (int)rate; rec.mask = (int)mask;
    return 0;
}

long line_rec_read(void *dst, size_t bytes)
{
    if (!rec.src) return -1;
    if (rec.feed < 0) return -5;                                  /* the recorder is gone */
    if (!rec.feed) return 0;                                      /* nothing ready yet */
    size_t want = bytes / ((size_t)rec.ch * sizeof(short)), got = 0;
    short *out = dst;
    while (got < want && rec.pcm_at + got < rec.pcm_n) {
        memcpy(out + got * rec.ch, rec.pcm + (rec.pcm_at + got) * rec.ch, rec.ch * sizeof(short));
        got++;
    }
    rec.pcm_at += got;
    return (long)(got * rec.ch * sizeof(short));
}

void line_rec_close(void) { if (rec.src) { rec.closes++; rec.src = 0; } }

/* --- the mix-down, on its own -------------------------------------------------------------------------------- */

static void test_down(void)
{
    struct lc_down d;
    short in[24]; int16_t out[24];

    /* stereo at three times the rate handed out: each group of three frames summed and divided by six */
    for (int i = 0; i < 8; i++) { in[i * 2] = (short)(i * 12); in[i * 2 + 1] = (short)(i * 12 + 4); }
    lc_down_reset(&d, 48000, 2);
    CHECK(d.r == 3 && d.ch == 2, "48 kHz stereo decimates by %u, want 3", d.r);
    size_t n = lc_down_run(&d, in, 6, out, 24);
    CHECK(n == 2, "six frames made %zu samples", n);
    CHECK(out[0] == 14 && out[1] == 50, "the means are %d and %d, want 14 and 50", out[0], out[1]);

    /* a group cut in two by a block boundary carries over: the same audio in pieces gives the same samples out */
    struct lc_down one, split; int16_t whole[24], bits[24];
    lc_down_reset(&one, 48000, 2); lc_down_reset(&split, 48000, 2);
    size_t a = lc_down_run(&one, in, 8, whole, 24);
    size_t b = lc_down_run(&split, in, 3, bits, 24);
    b += lc_down_run(&split, in + 3 * 2, 2, bits + b, 24);
    b += lc_down_run(&split, in + 5 * 2, 3, bits + b, 24);
    CHECK(a == b, "in pieces %zu samples, all at once %zu", b, a);
    CHECK(!memcmp(whole, bits, a * sizeof whole[0]), "a group split across reads came out differently");

    /* mono at the rate it is handed out at: one in, one out, nothing lost */
    for (int i = 0; i < 8; i++) in[i] = (short)(1000 - i * 100);
    lc_down_reset(&d, 16000, 1);
    n = lc_down_run(&d, in, 8, out, 24);
    CHECK(n == 8 && !memcmp(in, out, sizeof(short) * 8), "a 16 kHz mono input passes through (%zu samples)", n);

    /* the floor of the range stays there */
    short low[3] = { -32768, -32768, -32768 };
    lc_down_reset(&d, 48000, 1);
    n = lc_down_run(&d, low, 3, out, 24);
    CHECK(n == 1 && out[0] == -32768, "the floor came out at %d", out[0]);

    /* a rate that is not a multiple of 16000 decimates by nothing (linecap_open refuses such a candidate before this) */
    lc_down_reset(&d, 44100, 1);
    CHECK(d.r == 1, "44100 Hz decimates by %u", d.r);
}

/* --- the tries, the blocks, and a line that goes quiet ------------------------------------------------------- */

static short pcm[LC_BLOCK * 3 * 2 * 4];                 /* long enough for several blocks at 48 kHz stereo */
static const int GOOD = 2998, BAD = 6, MIC = 1;          /* Fire OS's "linein", a source with no device behind it, and the
                                                            MIC fallback a board of that family lists as its second try */

static void feed(int ch)
{
    for (size_t i = 0; i < sizeof pcm / sizeof pcm[0]; i++) pcm[i] = (short)(i % 512 - 256);
    rec.pcm = pcm; rec.pcm_n = sizeof pcm / sizeof pcm[0] / (size_t)ch; rec.pcm_at = 0; rec.ch = ch; rec.feed = 1;
}

static void test_capture(void)
{
    struct board_input tries[3] = { { BAD, 48000, 0x3, 2 }, { GOOD, 48000, 0x3, 2 }, { 0, 0, 0, 0 } };
    unsigned rate = 0, chs = 0;

    /* the first source refused for good: the board's next try is taken, and its numbers are what we report */
    memset(&rec, 0, sizeof rec); rec.no[0] = BAD; feed(2);
    CHECK(linecap_open(tries, &rate, &chs) == 0, "nothing opened although a source works (%s)", linecap_why());
    CHECK(rec.opens == 2 && rec.refused == 1, "%d tries, %d of them refused", rec.opens, rec.refused);
    CHECK(linecap_source() == GOOD && rate == 48000 && chs == 2, "recording source %d at %u Hz of %u channels",
          linecap_source(), rate, chs);

    /* the blocks are what a single pass over the same audio gives, however the recorder hands it out */
    const void *data; int16_t want[LC_BLOCK * 4]; struct lc_down d;
    lc_down_reset(&d, 48000, 2);
    size_t wn = lc_down_run(&d, pcm, rec.pcm_n, want, LC_BLOCK * 4), got = 0;
    for (int i = 0; i < 400 && got < wn; i++) {
        int n = linecap_read(&data);
        CHECK(n == 0 || n == LC_BLOCK * (int)sizeof(int16_t), "a block of %d bytes", n);
        if (n <= 0) break;
        CHECK(!memcmp((const int16_t *)data, want + got, (size_t)n / 2), "block %d is not the same audio mixed down at once", i);
        got += (size_t)n / 2;
    }
    CHECK(got == wn, "%zu of the %zu samples came", got, wn);

    /* a line that stops moving: reopened, from the top of the board's list - its first source is refused again on the
       way, and the one that was working is taken once it answers */
    int opens = rec.opens, refused = rec.refused; rec.feed = 0;
    for (int i = 0; i < 8 && rec.opens == opens; i++) CHECK(linecap_read(&data) == 0, "a quiet line gave bytes");
    CHECK(rec.opens == opens + 2 && rec.refused == refused + 1, "reopened with %d tries of which %d were refused, want 2 and 1",
          rec.opens - opens, rec.refused - refused);
    CHECK(linecap_source() == GOOD, "reopened source %d", linecap_source());

    /* and audio flowing again, with the mix-down started clean */
    feed(2);
    CHECK(linecap_read(&data) == LC_BLOCK * (int)sizeof(int16_t), "no block after the line came back");

    /* an input that starts being refused is replaced by the board's next try rather than waited out on the same source */
    struct board_input two[3] = { { GOOD, 48000, 0xc, 2 }, { MIC, 16000, 0x10, 1 }, { 0, 0, 0, 0 } };
    linecap_open(two, &rate, &chs);
    CHECK(linecap_source() == GOOD, "not the board's first try (%d)", linecap_source());
    rec.no[0] = GOOD; rec.feed = 0;
    for (int i = 0; i < 8 && linecap_source() == GOOD; i++) linecap_read(&data);
    CHECK(linecap_source() == MIC, "a refused input was not replaced by the next try (%d)", linecap_source());
    feed(1);                                    /* mono now: what is mixed down follows the input that answered */
    CHECK(linecap_read(&data) == LC_BLOCK * (int)sizeof(int16_t), "no block from the second input");

    /* a recorder that fails: 0 comes back, never a negative a capture thread would read as the end of the audio */
    rec.feed = -1;
    for (int i = 0; i < 4; i++) CHECK(linecap_read(&data) >= 0, "a failing recorder gave a negative answer");

    /* closed: nothing is recording, and an empty list opens nothing */
    linecap_close();
    CHECK(linecap_source() == 0, "still recording source %d after closing", linecap_source());
    int opens2 = rec.opens;
    CHECK(linecap_open(NULL, NULL, NULL) < 0 && rec.opens == opens2, "no list to try asked the recorder for something");

    /* every source refused: -1, and the word is about the last of the tries */
    memset(&rec, 0, sizeof rec); rec.no[0] = BAD; rec.no[1] = GOOD; feed(2);
    CHECK(linecap_open(tries, &rate, &chs) < 0, "all refused still opened something");
    CHECK(strstr(linecap_why(), "2998") != NULL, "\"%s\" does not name the last try", linecap_why());

    /* a rate nothing here can decimate by is never even asked for */
    memset(&rec, 0, sizeof rec); feed(2);
    struct board_input odd[2] = { { GOOD, 44100, 0x3, 2 }, { 0, 0, 0, 0 } };
    CHECK(linecap_open(odd, &rate, &chs) < 0 && rec.opens == 0, "44.1 kHz was asked of the recorder (%d times)", rec.opens);
    CHECK(strstr(linecap_why(), "44100") != NULL, "\"%s\" does not say why not", linecap_why());
}

int main(void)
{
    test_down();
    test_capture();
    if (fails) { printf("linecap: %d FAIL\n", fails); return 1; }
    printf("linecap ok\n");
    return 0;
}
