// The clock rates the editor offers. 0 leaves the clock to the system.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <dockperf/protocol.h>

enum { RateCpu, RateGpu, RateMem, RateClockCount };
#define RATES_SAFE_MAX 4
// Full hardware range in experimental mode: CPU 125 steps + 0 = 126, GPU 86 + 0 = 87, MEM 21 + 0 = 22.
#define RATES_MAX 130
#define DOCKPERF_EXP_PATH "sdmc:/kaihen/config/dockperf-exp.cfg"

void rates_set_experimental(bool on);
bool rates_get_experimental(void);
bool rates_load_experimental(const char *path);
bool rates_save_experimental(const char *path, bool on);
bool rates_is_experimental_hz(int clock, uint32_t hz);

unsigned rates_offered(int clock, const DockPerfClockRange *range, uint32_t *out);
void rates_format(uint32_t hz, char *out, unsigned size);
