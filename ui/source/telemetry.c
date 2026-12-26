#include "telemetry.h"

#include <string.h>

#ifdef __SWITCH__
#include <switch.h>

static struct {
    bool ts_ok;
    bool soc_ok;
    bool pcb_ok;
    bool tc_ok;
    bool fan_ok;
    bool fan_ctrl_ok;
    bool psm_ok;
    TsSession soc_sess;
    TsSession pcb_sess;
    FanController fan_ctrl;
} g_t;

bool telemetry_open(void)
{
    memset(&g_t, 0, sizeof(g_t));
    if (R_SUCCEEDED(tsInitialize())) {
        g_t.ts_ok = true;
        g_t.soc_ok = R_SUCCEEDED(tsOpenSession(&g_t.soc_sess, TsDeviceCode_LocationExternal));
        g_t.pcb_ok = R_SUCCEEDED(tsOpenSession(&g_t.pcb_sess, TsDeviceCode_LocationInternal));
    }
    if (R_SUCCEEDED(tcInitialize()))
        g_t.tc_ok = true;
    if (R_SUCCEEDED(fanInitialize())) {
        g_t.fan_ok = true;
        g_t.fan_ctrl_ok = R_SUCCEEDED(fanOpenController(&g_t.fan_ctrl, 0x3D000001u));
    }
    if (R_SUCCEEDED(psmInitialize()))
        g_t.psm_ok = true;
    return g_t.soc_ok || g_t.pcb_ok || g_t.tc_ok || g_t.fan_ctrl_ok || g_t.psm_ok;
}

void telemetry_read(LiveTelemetry *out)
{
    memset(out, 0, sizeof(*out));
    if (g_t.soc_ok) {
        float c = 0.0f;
        if (R_SUCCEEDED(tsSessionGetTemperature(&g_t.soc_sess, &c))) {
            out->has_soc = true;
            out->soc_c = c;
        }
    }
    if (g_t.pcb_ok) {
        float c = 0.0f;
        if (R_SUCCEEDED(tsSessionGetTemperature(&g_t.pcb_sess, &c))) {
            out->has_pcb = true;
            out->pcb_c = c;
        }
    }
    if (g_t.tc_ok) {
        s32 mc = 0;
        if (R_SUCCEEDED(tcGetSkinTemperatureMilliC(&mc))) {
            out->has_skin = true;
            out->skin_c = (float)mc / 1000.0f;
        }
    }
    if (g_t.fan_ctrl_ok) {
        float lvl = 0.0f;
        if (R_SUCCEEDED(fanControllerGetRotationSpeedLevel(&g_t.fan_ctrl, &lvl))) {
            out->has_fan = true;
            out->fan_pct = lvl * 100.0f;
        }
    }
    if (g_t.psm_ok) {
        u32 pct = 0;
        if (R_SUCCEEDED(psmGetBatteryChargePercentage(&pct))) {
            out->has_battery = true;
            out->battery_pct = pct;
        }
    }
}

void telemetry_close(void)
{
    if (g_t.soc_ok) tsSessionClose(&g_t.soc_sess);
    if (g_t.pcb_ok) tsSessionClose(&g_t.pcb_sess);
    if (g_t.ts_ok) tsExit();
    if (g_t.tc_ok) tcExit();
    if (g_t.fan_ctrl_ok) fanControllerClose(&g_t.fan_ctrl);
    if (g_t.fan_ok) fanExit();
    if (g_t.psm_ok) psmExit();
    memset(&g_t, 0, sizeof(g_t));
}
#else
bool telemetry_open(void) { return false; }
void telemetry_read(LiveTelemetry *out) { memset(out, 0, sizeof(*out)); }
void telemetry_close(void) {}
#endif
