/* The line-level input as a network source, on an Echo whose audio backend records it (linesrc.h): everything there is
 * comes from linecap.c, which owns the recorder and the raw tap in it. */
#include "linesrc.h"

#include "board.h"
#include "linecap.h"

int linesrc_present(void) { return board.line_source && board.record_inputs[0].source != 0; }
int linesrc_rate(void) { return linecap_raw_rate(); }
int linesrc_channels(void) { return linecap_raw_channels(); }

size_t linesrc_read(int who, int16_t *dst, size_t frames, size_t *dropped)
{
    return linecap_raw_read(who, dst, frames, dropped);   /* the same numbers as linecap.h's LC_SRC and LC_MON */
}

size_t linesrc_waiting(int who) { return linecap_raw_waiting(who); }