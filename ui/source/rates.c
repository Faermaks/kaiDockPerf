#include "rates.h"

#include <stdio.h>

// 4 baseline presets (default safe set from the initial 4-slot edit).
static const uint32_t safe_presets[RateClockCount][RATES_SAFE_MAX] = {
    [RateCpu] = { 0, 998400000u, 1523200000u, 1702400000u },
    [RateGpu] = { 0, 561000000u, 1007250000u, 1389750000u },
    [RateMem] = { 0, 2133000000u, 3200000000u, 3750000000u },
};

// Full 10-step presets (only unlocked when experimental mode is enabled).
static const uint32_t exp_presets[RateClockCount][RATES_MAX] = {
    [RateCpu] = { 0, 512000000u, 716800000u, 998400000u, 1100800000u,
                  1228800000u, 1331200000u, 1433600000u, 1523200000u, 1702400000u },
    [RateGpu] = { 0, 306000000u, 459000000u, 561000000u, 688500000u,
                  803250000u, 905250000u, 1007250000u, 1198500000u, 1389750000u },
    [RateMem] = { 0, 1331200000u, 1600000000u, 2133000000u, 2400000000u,
                  2666000000u, 2933000000u, 3200000000u, 3466000000u, 3750000000u },
};

static bool experimental_enabled = false;

void rates_set_experimental(bool on)
{
    experimental_enabled = on;
}

bool rates_get_experimental(void)
{
    return experimental_enabled;
}

bool rates_load_experimental(const char *path)
{
    bool on = false;
    FILE *file = path ? fopen(path, "rb") : NULL;
    if (file) {
        int ch;
        while ((ch = fgetc(file)) != EOF) {
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
                continue;
            on = (ch == '1' || ch == 'y' || ch == 'Y' || ch == 't' || ch == 'T');
            break;
        }
        fclose(file);
    }
    experimental_enabled = on;
    return on;
}

bool rates_save_experimental(const char *path, bool on)
{
    if (!path)
        return false;
    FILE *file = fopen(path, "wb");
    if (!file)
        return false;
    const char *text = on ? "1\n" : "0\n";
    const bool ok = fwrite(text, 1, 2, file) == 2;
    const bool closed = fclose(file) == 0;
    return ok && closed;
}

bool rates_is_experimental_hz(int clock, uint32_t hz)
{
    if (!hz || clock < 0 || clock >= RateClockCount)
        return false;
    for (unsigned i = 0; i < RATES_SAFE_MAX; i++) {
        if (safe_presets[clock][i] == hz)
            return false;
    }
    return true;
}

unsigned rates_offered(int clock, const DockPerfClockRange *range, uint32_t *out)
{
    if (clock < 0 || clock >= RateClockCount)
        return 0;
    const uint32_t *table = experimental_enabled ? exp_presets[clock] : safe_presets[clock];
    const unsigned max_items = experimental_enabled ? RATES_MAX : RATES_SAFE_MAX;
    unsigned count = 0;
    for (unsigned i = 0; i < max_items; i++) {
        const uint32_t hz = table[i];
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
