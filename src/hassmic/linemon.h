/* What is plugged into a line-level input, played back through this Echo's own speakers (the Echo Link Amp, devices/kyanite).

   The Amp has no microphone and no wake word engine: on stock it is a pair of speakers with an amplifier, and its Line In
   jack is where a turntable or a CD player goes.  Streaming that jack out to Music Assistant (linesrc.h, sendspin.c) is how
   the rest of the house hears it; this is how the room it stands in hears it, with nothing else switched on and no server
   anywhere.

   It is deliberately not part of the source feature: monitoring is what this Echo does with its own input, while
   `line_in_source` is the owner's leave-out to hand that input to other speakers.  The two do overlap in one place, and only
   there - while a server is actually taking the line's audio (sendspin_line_live()), the monitor goes quiet, so a record
   never comes out of two sets of speakers some tens of milliseconds apart. */
#ifndef LINEMON_H
#define LINEMON_H

/* Start it once at hassmic's start, with nothing held: 1 where this Echo has a line-level input and a thread of its own now
 * follows the owner's switch (setting `line_in_monitor`), Home Assistant's mute and what a server is doing with the input.
 * 0 where there is no such input, which is every model but the Amp. */
int linemon_start(void);

/* 1 while it is putting the line out through this Echo's speakers: for the page, the log and the tests (it says what the last
 * pass of its thread decided, so it can be up to a block behind). */
int linemon_running(void);

#endif /* LINEMON_H */
