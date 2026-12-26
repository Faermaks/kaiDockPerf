#include "policy.h"

void policy_report(ReportState *state, const ReportInput *input, uint8_t *op, uint8_t *perf)
{
    *op = *perf = DOCKPERF_REPORT_PASSTHROUGH;
    if (!input->enabled) {
        state->docked_report = false;
        return;
    }
    switch (input->test->force) {
        case ForceDocked:
            *op = DOCKPERF_OP_CONSOLE;
            *perf = DOCKPERF_PERF_BOOST;
            break;
        case ForceHandheld:
            *op = DOCKPERF_OP_HANDHELD;
            *perf = DOCKPERF_PERF_NORMAL;
            break;
        default:
            switch (input->profile->mode) {
                case DockPerfMode_Handheld:
                case DockPerfMode_HandheldPlus:
                    // System handheld mode (Handheld+ simply skips the battery/power guard).
                    state->docked_report = false;
                    *op = DOCKPERF_OP_HANDHELD;
                    *perf = DOCKPERF_PERF_NORMAL;
                    break;
                case DockPerfMode_Docked:
                    // Smart power guard ON: only spoof docked when on a strong charger or in dock.
                    if (!input->real_known || (!input->plugged && !input->real_docked) ||
                        input->hot || input->failed)
                        state->docked_report = false;
                    else if (input->registering || input->holding)
                        state->docked_report = true;
                    if (state->docked_report) {
                        *op = DOCKPERF_OP_CONSOLE;
                        *perf = DOCKPERF_PERF_BOOST;
                    }
                    break;
                case DockPerfMode_DockedPlus:
                    // Experimental: spoof docked with power guard OFF (works on battery too).
                    if (!input->real_known || input->hot || input->failed)
                        state->docked_report = false;
                    else if (input->registering || input->holding)
                        state->docked_report = true;
                    if (state->docked_report) {
                        *op = DOCKPERF_OP_CONSOLE;
                        *perf = DOCKPERF_PERF_BOOST;
                    }
                    break;
                default:
                    state->docked_report = false;
                    break;
            }
            break;
    }
    if (!input->test->spoof_op)
        *op = DOCKPERF_REPORT_PASSTHROUGH;
    if (!input->test->spoof_perf)
        *perf = DOCKPERF_REPORT_PASSTHROUGH;
}

bool policy_hold_eligible(bool enabled, const DockPerfProfile *profile, bool focus, bool plugged,
                          bool real_known, bool real_docked)
{
    if (!enabled || !focus || !real_known)
        return false;
    switch (profile->mode) {
        case DockPerfMode_Docked:
        case DockPerfMode_Handheld:
            // Smart power guard: prevent Switch 2's battery/weak-charger /2 CPU throttle.
            return plugged || real_docked;
        case DockPerfMode_HandheldPlus:
        case DockPerfMode_DockedPlus:
            // Experimental modes: power guard intentionally OFF.
            return true;
        default:
            return false;
    }
}
