/* The line-level input as something the network can play (a Sendspin source, sendspin.c; board.line_source).

   A model with a Line In jack has an analogue signal on it that nothing else in the house can hear: the Echo Link Amp's
   is where a turntable goes.  Home Assistant can already be handed this input as the satellite's ears (linecap.c, mixed
   down to 16 kHz mono for a voice), but "someone at another speaker should hear what is on this jack" is different
   audio: the whole signal, at its own rate, stereo, with nothing done to it.

   Which input that is, and how it is opened, stays the model's business (linecap.c owns the recorder).  This file names
   only what a streamer needs of it; like audio.h, wake.h and sound.h it has two implementations picked at link time:
     linesrc_cap.c   an Echo with the Android backend: what linecap's raw tap holds
     linesrc_file.c  the PC build: HASSMIC_FAKE_LINE names a raw s16le file, so a test can drive a whole source session
                     (tests/fake_ma_source.py) without an Amp on the other end of the wire.
   Both are read by one thread at a time - the Sendspin connection's sender - and never wait on anything. */
#ifndef LINESRC_H
#define LINESRC_H

#include <stddef.h>
#include <stdint.h>

/* 1 where this Echo has a line-level input that could be streamed out (the board says, or the PC is told).  Whether it
 * actually goes out is the owner's: setting line_in_source, and what Music Assistant asks for. */
int linesrc_present(void);

/* What the input delivers right now: 0 Hz when nothing is open (no jack, or the recorder refused, or between reopens).
 * The samplerate and channel count are announced to the server as they are, so a board that can only get 16 kHz mono
 * streams 16 kHz mono rather than something invented. */
int linesrc_rate(void);
int linesrc_channels(void);

/* Up to `frames` interleaved s16 frames, oldest first: how many were had (0 when nothing came).  Like a capture, this
 * hands out the newest audio and throws away what nobody read in time: `dropped` (may be NULL) gets the frames lost since
 * the previous call, which is what an unplayed gap looks like from here. */
size_t linesrc_read(int16_t *dst, size_t frames, size_t *dropped);

/* How much of it has come in and not been read yet, in frames: what a streamer stamps its chunks with, since the audio it
 * is sending was captured that far back.  0 where the input has no idea (a file being handed out as if it were live). */
size_t linesrc_waiting(void);

#endif /* LINESRC_H */