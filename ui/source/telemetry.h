// Strictly READ-ONLY live Switch 2 sensors (SoC, PCB, Skin, Fan %, Battery %).
// Safe to open directly from dockperf-ui.nro and dockperf.ovl without IPC changes.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool has_soc;
    bool has_pcb;
    bool has_skin;
    bool has_fan;
    bool has_battery;
    float soc_c;
    float pcb_c;
    float skin_c;
    float fan_pct;      // 0..100
    uint32_t battery_pct; // 0..100
} LiveTelemetry;

bool telemetry_open(void);
void telemetry_read(LiveTelemetry *out);
void telemetry_close(void);
