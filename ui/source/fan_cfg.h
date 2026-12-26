// Shared fan curve configuration for backend, dockperf-ui and dockperf.ovl.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define DOCKPERF_FAN_PATH "sdmc:/kaihen/config/dockperf-fan.cfg"
#define FAN_CURVE_POINTS 5
#define FAN_MIN_PCT 20
#define FAN_MAX_PCT 100

typedef enum {
    FanMode_Auto = 0,
    FanMode_Quiet = 1,
    FanMode_Balanced = 2,
    FanMode_Loud = 3,
    FanMode_Fixed = 4,
    FanMode_Custom = 5,
    FanMode_Count = 6,
} FanMode;

typedef struct {
    uint8_t mode;                         // FanMode
    uint8_t fixed_pct;                    // 20..100 for FanMode_Fixed
    uint8_t custom_pct[FAN_CURVE_POINTS]; // 20..100 at {40, 50, 60, 70, 75} C
} FanConfig;

extern const int fan_curve_temps_c[FAN_CURVE_POINTS];

void fan_cfg_defaults(FanConfig *cfg);
const char *fan_cfg_mode_key(unsigned mode);
// Returns true when loaded from file; false when missing/unreadable (defaults still applied).
bool fan_cfg_load(const char *path, FanConfig *cfg);
bool fan_cfg_save(const char *path, const FanConfig *cfg);
// Copies the effective 5-point percentage curve for Quiet/Balanced/Loud/Custom (Fixed fills all).
void fan_cfg_effective_curve(const FanConfig *cfg, uint8_t out_pct[FAN_CURVE_POINTS]);
// Returns target fan level in [0.20f, 1.00f], or < 0.0f for FanMode_Auto (stock curve).
// Enforces mandatory thermal fail-safe: >=75C SoC / >=52C Skin -> >=85%; >=80C / >=55C -> 100%.
float fan_cfg_target_level(const FanConfig *cfg, int32_t soc_mc, int32_t skin_mc);
