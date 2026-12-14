/* The assistant's ears on a model with no microphone: Line In (the Echo Link Amp, devices/kyanite).

   Those Echos have no mic array and no wake word engine; their only audio input is a line-level jack.  Amazon's front end
   is not in this path either: the HAL chooses its libasp pipeline by record source (getAspPipelineType), sources outside
   its table get pipeline -1 ("no asp secend proce"), and its mic calibration would be applied to a signal that never saw
   a microphone.  So this is plain PCM: an input recorded at the rate and mask the model's board names, mixed down to mono
   and decimated to the 16 kHz the daemon works at.

   Which source works is firmware business, so the board lists the tries (board.record_inputs): Fire OS adds record
   sources of its own beyond Android's - 2998 "linein" is what stock's line-in feature records (docs/re-kyanite.md) - and
   a device with no builtin microphone has none of the devices an assistant source may be routed to, so the ordinary ones
   can only be refused.

   One input at a time, opened, read and closed from the capture thread (main.c); nothing here waits on a lock of anyone
   else's.  The raw tap below has a lock of its own, held only long enough to copy one chunk, so the capture thread never
   waits on a reader that is slow.  The recorder lives in the backend that owns the machine's audio, which is also where
   the numbers below are
   handed to Android: linecap.c holds the candidate list, the mix-down and what was refused, so all of that can be tested
   without an Echo (tests/unit/linecap_test.c). */
#ifndef LINECAP_H
#define LINECAP_H

#include "board.h"
#include <stddef.h>
#include <stdint.h>

/* The block linecap_read() hands out: samples of 16 kHz mono s16le, the size every other capture uses (audio.h) */
#define LC_BLOCK 320

/* board.record_inputs[], in order: try one until one opens (the list is kept - a reopen after a stalled or dead input
 * starts from its top again, since what answered before can be the one that is refused now).  *rate, *channels: what it
 * answered with, for the log and the page.  0 on success; -1 when none of them can be had, and linecap_why() says why the
 * last was refused. */
int  linecap_open(const struct board_input *in, unsigned *rate, unsigned *channels);
const char *linecap_why(void);
int  linecap_source(void);                 /* which source it records now (0 none): for the log */

/* LC_BLOCK samples of 16 kHz mono as soon as they are together, else 0: nothing came within its wait, or the input was
 * refused or went away and this file reopened it (said once either way).  Never negative - a capture thread reads that as
 * the end of its audio and gives up - and never open when linecap_source() says 0: then nothing can be had until it is. */
int  linecap_read(const void **data);
void linecap_close(void);

/* What the model's audio backend provides: record `source` (Android's audio_source_t) at `rate` Hz with Android's channel
 * `mask`, keeping `frames` of it, and hand out what arrives without ever waiting.  line_rec_open(): 0 yes, -2 refused for
 * good (a source this process may not have), anything else worth trying again later.  line_rec_read(): the bytes read, 0
 * nothing ready, <0 the recorder's own error. */
int  line_rec_open(int source, unsigned rate, unsigned mask, unsigned frames);
long line_rec_read(void *dst, size_t bytes);
void line_rec_close(void);

/* The line whole, before the mix-down, for whoever is not listening for a voice.  The capture thread copies every block it
 * reads out of the recorder into a ring here, and two can take it at their own pace (2026-12-14, kyanite):
 *   LC_SRC  whoever streams the line out to the network (linesrc.h, sendspin.c)
 *   LC_MON  whoever plays it through this Echo's own output (linemon.h), so a turntable is heard in this room as well
 * This is the recorder's own rate and channel count, so nothing of the music is lost to the moving average above (whose
 * -3 dB at 8 kHz would show on a record).
 *
 * Every reader has its own place in the ring and none of them holds up the others: what no reader reached before the ring
 * went around is gone, counted per reader in `dropped`.  That is deliberate rather than careless - Music Assistant throws
 * capture older than some 500 ms away as backlog instead of playing it late, and a monitor that fell behind wants the note
 * being struck now rather than a burst of stale audio - and it means a reader that was closed and comes back picks up with
 * this moment instead of with everything it missed.  What is dropped is whole frames, so what a reader ever sees stays
 * channel-aligned.  The rate and count follow the input that is open now; a reopen on another source or rate empties the
 * ring, and whoever streams must announce the new format before its next byte (linecap.h's one-input-at-a-time rule). */
enum { LC_SRC, LC_MON, LC_READERS };
int    linecap_raw_rate(void);            /* Hz of what is open now, 0 when nothing is */
int    linecap_raw_channels(void);        /* its channels (0 with no rate) */
size_t linecap_raw_waiting(int who);      /* frames of it that came and this reader has not taken yet */
/* Up to `frames` interleaved s16 frames, oldest first; how many were had (0: nothing yet).  `dropped` may be NULL; where
 * it is not, it gets the frames thrown away unread since this reader's previous call. */
size_t linecap_raw_read(int who, int16_t *dst, size_t frames, size_t *dropped);

/* The mix-down on its own, so that a test can drive it with its own blocks: `frames` frames of `ch` channels at the rate
 * lc_down_reset() was given, into 16 kHz mono.  The rate must be a whole multiple of 16000; its r = rate / 16000 frames
 * are summed and divided (a moving average), and a group that ends short of r frames carries into the next call. */
struct lc_down { unsigned r, ch, n; long acc; };
void   lc_down_reset(struct lc_down *d, unsigned rate, unsigned channels);
size_t lc_down_run(struct lc_down *d, const int16_t *in, size_t frames, int16_t *out, size_t out_max);

#endif /* LINECAP_H */
