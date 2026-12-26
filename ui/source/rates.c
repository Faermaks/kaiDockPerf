#include "rates.h"

#include <stdio.h>

static const uint32_t presets[RateClockCount][RATES_MAX] = {
    [RateCpu] = { 0, 512000000u, 716800000u, 998400000u, 1100800000u,
                  1228800000u, 1331200000u, 1433600000u, 1523200000u, 1702400000u },
    [RateGpu] = { 0, 306000000u, 459000000u, 561000000u, 688500000u,
                  803250000u, 905250000u, 1007250000u, 1198500000u, 1389750000u },
    [RateMem] = { 0, 1331200000u, 1600000000u, 2133000000u, 2400000000u,
                  2666000000u, 2933000000u, 3200000000u, 3466000000u, 3750000000u },
};

unsigned rates_offered(int clock, const DockPerfClockRange *range, uint32_t *out)
{
    unsigned count = 0;
    for (unsigned i = 0; i < RATES_MAX; i++) {
        const uint32_t hz = presets[clock][i];
        if (i && !hz)
            break;
        if (hz && range->cap_hz && hz > range->cap_hz)
            continue;
        if (hz && range->max_hz && hz > range->max_hz)
            continue;
        out[count++] = hz;
    }
    return count;
}

void rates_format(uint32_t hz, char *out, unsigned size)
{
    if (!hz) {
        snprintf(out, size, "system");
        return;
    }
    const uint32_t khz = hz / 1000;
    if (khz % 1000 == 0)
        snprintf(out, size, "%u MHz", (unsigned)(khz / 1000));
    else if (khz % 100 == 0)
        snprintf(out, size, "%u.%u MHz", (unsigned)(khz / 1000), (unsigned)(khz % 1000 / 100));
    else
        snprintf(out, size, "%u.%02u MHz", (unsigned)(khz / 1000), (unsigned)(khz % 1000 / 10));
}
