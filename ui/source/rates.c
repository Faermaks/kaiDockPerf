#include "rates.h"

#include <stdio.h>

// 4 baseline presets (default safe set when experimental mode is OFF).
static const uint32_t safe_presets[RateClockCount][RATES_SAFE_MAX] = {
    [RateCpu] = { 0, 998400000u, 1523200000u, 1702400000u },
    [RateGpu] = { 0, 561000000u, 1007250000u, 1389750000u },
    [RateMem] = { 0, 2133000000u, 3200000000u, 3750000000u },
};

// Known/intermediate Switch 2 RAM steps across the 204 - 3750 MHz range (experimental mode only).
static const uint32_t mem_exp_presets[] = {
    204000000u, 408000000u, 665600000u, 800000000u, 1066500000u,
    1331200000u, 1600000000u, 1866000000u, 2133000000u, 2266000000u,
    2400000000u, 2533000000u, 2666000000u, 2800000000u, 2933000000u,
    3066000000u, 3200000000u, 3333000000u, 3466000000u, 3600000000u,
    3750000000u,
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

static void push_if_allowed(const DockPerfClockRange *range, uint32_t hz, uint32_t *out, unsigned *count)
{
    if (*count >= RATES_MAX)
        return;
    if (hz && range->cap_hz && hz > range->cap_hz)
        return;
    if (hz && range->max_hz && hz > range->max_hz)
        return;
    out[(*count)++] = hz;
}

unsigned rates_offered(int clock, const DockPerfClockRange *range, uint32_t *out)
{
    if (clock < 0 || clock >= RateClockCount)
        return 0;
    unsigned count = 0;
    if (!experimental_enabled) {
        for (unsigned i = 0; i < RATES_SAFE_MAX; i++)
            push_if_allowed(range, safe_presets[clock][i], out, &count);
        return count;
    }
    // Experimental mode (BETA): ALL hardware-range steps!
    push_if_allowed(range, 0, out, &count);
    if (clock == RateCpu) {
        // 115.2 MHz .. 1702.4 MHz, exact 12.8 MHz step (125 entries).
        for (uint32_t hz = 115200000u; hz <= 1702400000u; hz += 12800000u)
            push_if_allowed(range, hz, out, &count);
    } else if (clock == RateGpu) {
        // 306.0 MHz .. 1389.75 MHz, exact 12.75 MHz step (86 entries).
        for (uint32_t hz = 306000000u; hz <= 1389750000u; hz += 12750000u)
            push_if_allowed(range, hz, out, &count);
    } else if (clock == RateMem) {
        const unsigned n = (unsigned)(sizeof(mem_exp_presets) / sizeof(mem_exp_presets[0]));
        for (unsigned i = 0; i < n; i++)
            push_if_allowed(range, mem_exp_presets[i], out, &count);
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
