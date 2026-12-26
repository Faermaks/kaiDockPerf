// The clock rates the editor offers. 0 leaves the clock to the system.
#pragma once

#include <stdint.h>
#include <dockperf/protocol.h>

enum { RateCpu, RateGpu, RateMem, RateClockCount };
#define RATES_MAX 10

// The rates offered for a clock, low to high, starting with 0. A rate above the range's cap or
// maximum is left out; a range of zeros (unknown) leaves only the cap to check.
unsigned rates_offered(int clock, const DockPerfClockRange *range, uint32_t *out);
// "system", "1007.25 MHz" and the like.
void rates_format(uint32_t hz, char *out, unsigned size);
