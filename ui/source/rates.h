// The clock rates the editor offers. 0 leaves the clock to the system.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <dockperf/protocol.h>

enum { RateCpu, RateGpu, RateMem, RateClockCount };
#define RATES_SAFE_MAX 4
#define RATES_MAX 10
#define DOCKPERF_EXP_PATH "sdmc:/kaihen/config/dockperf-exp.cfg"

// Controls whether extra/untested experimental clock steps are offered alongside the 4 safe steps.
void rates_set_experimental(bool on);
bool rates_get_experimental(void);
bool rates_load_experimental(const char *path);
bool rates_save_experimental(const char *path, bool on);
// True when hz is non-zero and not one of the 4 baseline safe presets.
bool rates_is_experimental_hz(int clock, uint32_t hz);

// The rates offered for a clock, low to high, starting with 0. A rate above the range's cap or
// maximum is left out; a range of zeros (unknown) leaves only the cap to check.
unsigned rates_offered(int clock, const DockPerfClockRange *range, uint32_t *out);
// "system", "1007.25 MHz" and the like.
void rates_format(uint32_t hz, char *out, unsigned size);
