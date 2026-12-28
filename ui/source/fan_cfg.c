#include "fan_cfg.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const int fan_curve_temps_c[FAN_CURVE_POINTS] = { 40, 50, 60, 70, 75 };

static const uint8_t preset_quiet[FAN_CURVE_POINTS]    = { 20, 25, 35, 55, 85 };
static const uint8_t preset_balanced[FAN_CURVE_POINTS] = { 25, 35, 50, 70, 90 };
static const uint8_t preset_loud[FAN_CURVE_POINTS]     = { 40, 60, 80, 95, 100 };

static const char *const mode_keys[FanMode_Count] = {
    "auto", "quiet", "balanced", "loud", "fixed", "custom",
};

static uint8_t clamp_pct(int v)
{
    if (v < FAN_MIN_PCT) return FAN_MIN_PCT;
    if (v > FAN_MAX_PCT) return FAN_MAX_PCT;
    return (uint8_t)v;
}

void fan_cfg_defaults(FanConfig *cfg)
{
    cfg->mode = FanMode_Auto;
    cfg->fixed_pct = 50;
    memcpy(cfg->custom_pct, preset_balanced, sizeof(cfg->custom_pct));
}

const char *fan_cfg_mode_key(unsigned mode)
{
    return mode < FanMode_Count ? mode_keys[mode] : "auto";
}

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = '\0';
    return s;
}

bool fan_cfg_load(const char *path, FanConfig *cfg)
{
    fan_cfg_defaults(cfg);
    FILE *file = path ? fopen(path, "r") : NULL;
    if (!file)
        return false;
    char line[128];
    while (fgets(line, sizeof(line), file)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim(line);
        char *val = trim(eq + 1);
        if (!strcmp(key, "mode")) {
            for (unsigned i = 0; i < FanMode_Count; i++) {
                if (!strcmp(val, mode_keys[i])) {
                    cfg->mode = (uint8_t)i;
                    break;
                }
            }
        } else if (!strcmp(key, "fixed_pct")) {
            cfg->fixed_pct = clamp_pct(atoi(val));
        } else if (!strcmp(key, "p40")) {
            cfg->custom_pct[0] = clamp_pct(atoi(val));
        } else if (!strcmp(key, "p50")) {
            cfg->custom_pct[1] = clamp_pct(atoi(val));
        } else if (!strcmp(key, "p60")) {
            cfg->custom_pct[2] = clamp_pct(atoi(val));
        } else if (!strcmp(key, "p70")) {
            cfg->custom_pct[3] = clamp_pct(atoi(val));
        } else if (!strcmp(key, "p75")) {
            cfg->custom_pct[4] = clamp_pct(atoi(val));
        }
    }
    fclose(file);
    return true;
}

bool fan_cfg_save(const char *path, const FanConfig *cfg)
{
    if (!path || !cfg)
        return false;
    FILE *file = fopen(path, "w");
    if (!file)
        return false;
    const int n = fprintf(file,
        "mode = %s\nfixed_pct = %u\np40 = %u\np50 = %u\np60 = %u\np70 = %u\np75 = %u\n",
        fan_cfg_mode_key(cfg->mode),
        (unsigned)clamp_pct(cfg->fixed_pct),
        (unsigned)clamp_pct(cfg->custom_pct[0]),
        (unsigned)clamp_pct(cfg->custom_pct[1]),
        (unsigned)clamp_pct(cfg->custom_pct[2]),
        (unsigned)clamp_pct(cfg->custom_pct[3]),
        (unsigned)clamp_pct(cfg->custom_pct[4]));
    const bool closed = fclose(file) == 0;
    return n > 0 && closed;
}

void fan_cfg_effective_curve(const FanConfig *cfg, uint8_t out_pct[FAN_CURVE_POINTS])
{
    switch (cfg->mode) {
        case FanMode_Quiet:
            memcpy(out_pct, preset_quiet, FAN_CURVE_POINTS);
            break;
        case FanMode_Balanced:
            memcpy(out_pct, preset_balanced, FAN_CURVE_POINTS);
            break;
        case FanMode_Loud:
            memcpy(out_pct, preset_loud, FAN_CURVE_POINTS);
            break;
        case FanMode_Fixed:
            for (int i = 0; i < FAN_CURVE_POINTS; i++)
                out_pct[i] = clamp_pct(cfg->fixed_pct);
            break;
        case FanMode_Custom:
            for (int i = 0; i < FAN_CURVE_POINTS; i++)
                out_pct[i] = clamp_pct(cfg->custom_pct[i]);
            break;
        default:
            memcpy(out_pct, preset_balanced, FAN_CURVE_POINTS);
            break;
    }
}

float fan_cfg_target_level(const FanConfig *cfg, int32_t soc_mc, int32_t skin_mc)
{
    if (!cfg || cfg->mode == FanMode_Auto)
        return -1.0f;

    float pct = (float)clamp_pct(cfg->fixed_pct);
    if (cfg->mode != FanMode_Fixed) {
        uint8_t curve[FAN_CURVE_POINTS];
        fan_cfg_effective_curve(cfg, curve);
        // Use SoC temperature when valid; fall back to skin+15C if SoC is unknown.
        int32_t temp_mc = soc_mc;
        if (temp_mc == INT32_MIN)
            temp_mc = (skin_mc != INT32_MIN) ? (skin_mc + 15000) : 60000;
        const float temp_c = (float)temp_mc / 1000.0f;
        if (temp_c <= (float)fan_curve_temps_c[0]) {
            pct = (float)curve[0];
        } else if (temp_c >= (float)fan_curve_temps_c[FAN_CURVE_POINTS - 1]) {
            pct = (float)curve[FAN_CURVE_POINTS - 1];
        } else {
            for (int i = 0; i < FAN_CURVE_POINTS - 1; i++) {
                const float t0 = (float)fan_curve_temps_c[i];
                const float t1 = (float)fan_curve_temps_c[i + 1];
                if (temp_c >= t0 && temp_c <= t1) {
                    const float f = (temp_c - t0) / (t1 - t0);
                    pct = (float)curve[i] + f * ((float)curve[i + 1] - (float)curve[i]);
                    break;
                }
            }
        }
    }

    // Mandatory thermal fail-safe with 3 C hysteresis (cannot be disabled).
    // Note: on Switch 2 (23.0.1), tcGetSkinTemperatureMilliC() can read >52 C while SoC is only ~57 C,
    // so skin fail-safe thresholds are set to 65 C (85%) / 70 C (100%) to prevent false spikes.
    static uint8_t fs_stage = 0; // 0 = normal, 1 = 85%, 2 = 100%
    const bool crit_hi = (soc_mc != INT32_MIN && soc_mc >= 83000) || (skin_mc != INT32_MIN && skin_mc >= 70000);
    const bool crit_lo = (soc_mc == INT32_MIN || soc_mc <= 79000) && (skin_mc == INT32_MIN || skin_mc <= 66000);
    const bool warn_hi = (soc_mc != INT32_MIN && soc_mc >= 78000) || (skin_mc != INT32_MIN && skin_mc >= 65000);
    const bool warn_lo = (soc_mc == INT32_MIN || soc_mc <= 75000) && (skin_mc == INT32_MIN || skin_mc <= 62000);
    if (crit_hi) {
        fs_stage = 2;
    } else if (fs_stage == 2 && crit_lo) {
        fs_stage = warn_hi ? 1 : 0;
    } else if (fs_stage < 1 && warn_hi) {
        fs_stage = 1;
    } else if (fs_stage == 1 && warn_lo) {
        fs_stage = 0;
    }
    if (fs_stage == 2 && pct < 100.0f) pct = 100.0f;
    else if (fs_stage == 1 && pct < 85.0f) pct = 85.0f;

    if (pct < (float)FAN_MIN_PCT) pct = (float)FAN_MIN_PCT;
    if (pct > (float)FAN_MAX_PCT) pct = (float)FAN_MAX_PCT;
    return pct / 100.0f;
}
