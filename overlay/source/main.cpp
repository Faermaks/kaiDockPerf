// DockPerf overlay: live clocks, temperature and power; pick Mode / CPU / GPU / MEM, then press "Apply & Save".
#define TESLA_INIT_IMPL
#include <tesla.hpp>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef APP_VERSION
#define APP_VERSION "1.0.6-oc"
#endif
#ifndef DOCKPERF_LANG
#define DOCKPERF_LANG 0
#endif
#if DOCKPERF_LANG == 1
#define TR(en, ru, es) (ru)
#elif DOCKPERF_LANG == 2
#define TR(en, ru, es) (es)
#else
#define TR(en, ru, es) (en)
#endif

namespace ult {
    size_t DOWNLOAD_READ_BUFFER{65536};
    size_t DOWNLOAD_WRITE_BUFFER{65536};
    size_t UNZIP_READ_BUFFER{65536};
    size_t UNZIP_WRITE_BUFFER{65536};
}

extern "C" {
#include "client.h"
#include "rates.h"
#include "fan_cfg.h"
#include "telemetry.h"
#include <sys/stat.h>
}

namespace {

const char* fanModeName(uint8_t mode) {
    switch (mode) {
        case FanMode_Auto:     return TR("Auto", "Авто", "Auto");
        case FanMode_Quiet:    return TR("Quiet", "Тихий", "Silenc.");
        case FanMode_Balanced: return TR("Balanced", "Баланс", "Equilib.");
        case FanMode_Loud:     return TR("Loud", "Громкий", "Fuerte");
        case FanMode_Fixed:    return TR("Fixed %", "Фикс %", "Fijo %");
        case FanMode_Custom:   return TR("Custom", "Своя", "Propia");
        default:               return "?";
    }
}

const char* modeName(uint8_t mode) {
    switch (mode) {
        case DockPerfMode_System:       return TR("System", "Система", "Sistema");
        case DockPerfMode_Docked:       return TR("Docked", "Док", "Dock");
        case DockPerfMode_Handheld:     return TR("Handheld", "Портатив", "Portátil");
        case DockPerfMode_HandheldPlus: return TR("Handheld+ [EXP]", "Портатив+ [EXP]", "Portátil+ [EXP]");
        case DockPerfMode_DockedPlus:   return TR("Docked+ [EXP]", "Док+ [EXP]", "Dock+ [EXP]");
        default:                        return TR("Unknown", "Неизвестно", "Desconocido");
    }
}

uint8_t nextMode(uint8_t mode) {
    return (mode + 1) % 5;
}

bool hasBuildId(const uint8_t id[DOCKPERF_BUILD_ID_SIZE]) {
    for (int i = 0; i < DOCKPERF_BUILD_ID_SIZE; ++i) {
        if (id[i] != 0) return true;
    }
    return false;
}

// The next rate to offer after currentHz. The range comes from the backend: the rates are
// limited by it, and a missing range (all zeros) is handled by rates_offered.
uint32_t nextOfferedRate(Client* client, int clockIdx, uint32_t currentHz) {
    DockPerfClockRange range;
    std::memset(&range, 0, sizeof(range));
    client_clock_range(client, clockIdx, &range);
    uint32_t opts[RATES_MAX] = {0};
    const unsigned count = rates_offered(clockIdx, &range, opts);
    if (count == 0) return 0;
    for (unsigned i = 0; i < count; ++i) {
        if (opts[i] == currentHz) {
            return opts[(i + 1) % count];
        }
    }
    return opts[0];
}

void formatRateLabel(uint32_t hz, char* out, size_t outSize) {
    if (hz == 0) {
        std::snprintf(out, outSize, "%s", TR("System (Auto)", "Система (Авто)", "Sistema (Auto)"));
    } else {
        rates_format(hz, out, outSize);
    }
}

#ifdef DOCKPERF_STATUS_REASON_SHIFT   // newer backends also say why clocks are not held
// Why clocks are or are not held, indexed by DockPerfReason (index 0 = an older backend).
const char* const kReasonLabels[DockPerfReason_Count] = {
    TR("Standby", "Ожидание", "En espera"),
    TR("Holding custom clocks", "Частоты удерживаются", "Frecuencias fijadas"),
    TR("No game running", "Игра не запущена", "Sin juego activo"),
    TR("DockPerf is off", "DockPerf выключен", "DockPerf apagado"),
    TR("This mode does not hold clocks", "Режим не держит частоты", "Este modo no fija"),
    TR("Cannot find the game", "Игра не найдена", "Juego no encontrado"),
    TR("Game not in focus", "Игра свёрнута", "Juego sin foco"),
    TR("Plug in the charger", "Подключите зарядку", "Conecta el cargador"),
    TR("Power mode unknown", "Питание неизвестно", "Energía desconocida"),
    TR("Docked: system clocks", "Док: авточастоты", "Dock: auto"),
    TR("Battery below floor", "Низкий заряд", "Batería baja"),
    TR("No temperature reading", "Нет данных темп.", "Sin lectura temp."),
    TR("Too hot: cooling down", "Перегрев: охлаждение", "Muy caliente"),
    TR("Clock change failed", "Ошибка смены частот", "Fallo de reloj"),
    TR("Waiting to start", "Подготовка...", "Esperando..."),
};
#endif

// "MEM 2133", or "MEM 2133\u21923200" while the saved rate is not the live one yet.
void formatClock(const char* name, uint32_t liveHz, uint32_t savedHz, char* out, size_t outSize) {
    const unsigned live = liveHz / 1000000u;
    const unsigned saved = savedHz / 1000000u;
    if (saved && saved != live) {
        std::snprintf(out, outSize, "%s %u\u2192%u", name, live, saved);
    } else {
        std::snprintf(out, outSize, "%s %u", name, live);
    }
}

// The next lower temperature limit offered, wrapping back to the highest.
uint32_t lowerTempLimit(uint32_t current) {
    static const uint32_t limits[] = { 75, 70, 65, 60, 55, 50 };
    for (uint32_t limit : limits) {
        if (limit < current) return limit;
    }
    return limits[0];
}

bool sameKey(const DockPerfKey& a, const DockPerfKey& b) {
    return a.kind == b.kind && std::memcmp(a.key, b.key, sizeof(a.key)) == 0;
}

} // namespace

class DockPerfHudGui : public tsl::Gui {
private:
    Client* client = nullptr;
    FanConfig* fanCfg = nullptr;
    DockPerfStatus status{};
    bool hasStatus = false;
    LiveTelemetry telem{};
    u64 lastTick = 0;
    u16 origLayerX = 0;
    u16 origLayerY = 0;

    char lineTitle[96] = "DockPerf";
    char lineClocks[96] = "CPU ---  GPU ---  MEM --- MHz";
    char lineTemps[96] = "SoC --  PCB --  Skin -- C";
    char lineFanBat[96] = "Fan --%  Bat --%  --";
    bool tempHot = false;
    bool tempWarn = false;

    void refreshHud() {
        if (client) hasStatus = client_status(client, &status);
        telemetry_read(&telem);

        const uint8_t mode = hasStatus ? status.mode : DockPerfMode_System;
        const uint8_t fmode = fanCfg ? fanCfg->mode : FanMode_Auto;
        std::snprintf(lineTitle, sizeof(lineTitle), "DockPerf | %s | %s: %s",
                      modeName(mode),
                      TR("Fan", "Кулер", "Vent."),
                      fanModeName(fmode));

        if (hasStatus && (status.cpu_hz || status.gpu_hz || status.mem_hz)) {
            std::snprintf(lineClocks, sizeof(lineClocks), "CPU %.0f  GPU %.0f  MEM %.0f MHz",
                          status.cpu_hz / 1000000.0,
                          status.gpu_hz / 1000000.0,
                          status.mem_hz / 1000000.0);
        } else {
            std::snprintf(lineClocks, sizeof(lineClocks), "CPU ---  GPU ---  MEM --- MHz");
        }

        const float socC = telem.has_soc ? telem.soc_c :
            (hasStatus && status.soc_mc != INT32_MIN ? status.soc_mc / 1000.0f : -1.0f);
        tempHot = (socC >= 75.0f) || (telem.has_skin && telem.skin_c >= 52.0f);
        tempWarn = !tempHot && ((socC >= 70.0f) || (telem.has_skin && telem.skin_c >= 48.0f));
        std::snprintf(lineTemps, sizeof(lineTemps), "SoC %.1f  PCB %.1f  Skin %.1f C",
                      socC >= 0.0f ? socC : 0.0f,
                      telem.has_pcb ? telem.pcb_c : 0.0f,
                      telem.has_skin ? telem.skin_c : 0.0f);

        const char* pwrStr = hasStatus
            ? ((status.flags & DockPerfStatus_Plugged)
                ? TR("Chg", "Зар.", "Crg")
                : TR("Bat", "Бат.", "Bat"))
            : "--";
        std::snprintf(lineFanBat, sizeof(lineFanBat), "%s %.0f%%   %s %u%%   %s",
                      TR("Fan", "Кулер", "Vent."), telem.has_fan ? telem.fan_pct : 0.0f,
                      TR("Bat", "Бат.", "Bat."), static_cast<unsigned>(telem.has_battery ? telem.battery_pct : 0),
                      pwrStr);
    }

public:
    DockPerfHudGui(Client* c, FanConfig* f) : client(c), fanCfg(f) {
        origLayerX = tsl::cfg::LayerPosX;
        origLayerY = tsl::cfg::LayerPosY;
        tsl::overrideBackButton = true;
        tsl::disableHiding = true;
        tsl::hlp::requestForeground(false);
        tsl::gfx::Renderer::get().setLayerPos(0, 0);
        refreshHud();
    }

    ~DockPerfHudGui() override {
        tsl::disableHiding = false;
        tsl::overrideBackButton = false;
        tsl::gfx::Renderer::get().setLayerPos(origLayerX, origLayerY);
        tsl::hlp::requestForeground(true);
    }

    tsl::elm::Element* createUI() override {
        return new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w, s32 h) {
            (void)x; (void)y; (void)w; (void)h;
            renderer->fillScreen(tsl::Color(0, 0, 0, 0));
            const s32 bx = 8, by = 8, bw = 314, bh = 112;
            renderer->drawRect(bx, by, bw, bh, tsl::Color(0x0, 0x0, 0x0, 0xA));
            renderer->drawRect(bx, by, 3, bh, tempHot ? tsl::Color(0xF, 0x3, 0x3, 0xF) : tsl::Color(0x2, 0xD, 0xF, 0xF));

            const tsl::Color cTitle(0xF, 0xF, 0xF, 0xF);
            const tsl::Color cClock(0x4, 0xE, 0xF, 0xF);
            const tsl::Color cTemp = tempHot ? tsl::Color(0xF, 0x4, 0x4, 0xF)
                                   : tempWarn ? tsl::Color(0xF, 0xC, 0x2, 0xF)
                                              : tsl::Color(0xE, 0xE, 0xE, 0xF);
            const tsl::Color cDim(0x9, 0x9, 0x9, 0xD);

            renderer->drawString(lineTitle,  false, bx + 12, by + 20, 14, cTitle);
            renderer->drawString(lineClocks, false, bx + 12, by + 40, 15, cClock);
            renderer->drawString(lineTemps,  false, bx + 12, by + 60, 14, cTemp);
            renderer->drawString(lineFanBat, false, bx + 12, by + 80, 14, cTitle);
            renderer->drawString(TR("L+R+Down: back to menu", "L+R+Вниз: назад в меню", "L+R+Abajo: volver"),
                                 false, bx + 12, by + 100, 12, cDim);
        });
    }

    void update() override {
        const u64 now = armTicksToNs(armGetSystemTick());
        if (now - lastTick >= 500000000ULL) {
            lastTick = now;
            refreshHud();
        }
    }

    bool handleInput(u64 keysDown, u64 keysHeld, const HidTouchState& touchPos,
                     HidAnalogStickState joyStickPosLeft, HidAnalogStickState joyStickPosRight) override {
        (void)touchPos; (void)joyStickPosLeft; (void)joyStickPosRight;
        constexpr u64 kExitCombo = HidNpadButton_L | HidNpadButton_R | HidNpadButton_AnyDown;
        if ((keysHeld & kExitCombo) == kExitCombo && keysDown != 0) {
            tsl::goBack();
            return true;
        }
        return false;
    }
};

class DockPerfGui : public tsl::Gui {
private:
    Client client{};
    DockPerfStatus status{};
    DockPerfProfile profile{};   // the profile being edited; sent only by Apply & Save
    DockPerfProfile saved{};     // what the backend has stored, for the targets
    DockPerfKey key{};
    bool hasStatus = false;
    bool hasKey = false;
    bool targetingGame = false;
    bool dirty = false;          // the profile has changes that are not applied yet
    bool dockPerfOn = true;      // the global Enabled setting
    uint32_t tempLimit = 0;      // degrees C, 0 until read; sent only by Apply & Save
    bool limitDirty = false;
    FanConfig fanCfg{};
    bool fanDirty = false;
    LiveTelemetry telem{};
    u64 lastTick = 0;
    unsigned ticks = 0;

    char lineApp[80] = "App ID: None (Home)  Profile: System";
    char lineClocks[96] = "CPU ---  GPU ---  MEM --- MHz";
    char lineSensors[96] = "SoC --  PCB --  Skin -- C";
    char lineFanBat[96] = "Fan --%  Bat --%  Power: --";
    char lineStatus[80] = "Status: Standby";
    char applyNote[48] = "";

    tsl::elm::CategoryHeader* profileHeader = nullptr;
    tsl::elm::ListItem* modeItem = nullptr;
    tsl::elm::ListItem* cpuItem = nullptr;
    tsl::elm::ListItem* gpuItem = nullptr;
    tsl::elm::ListItem* memItem = nullptr;
    tsl::elm::ListItem* limitItem = nullptr;
    tsl::elm::ListItem* expItem = nullptr;
    tsl::elm::ListItem* fanModeItem = nullptr;
    tsl::elm::ListItem* fanSpeedItem = nullptr;
    tsl::elm::ListItem* applyItem = nullptr;
    tsl::elm::ListItem* hudItem = nullptr;

    // Reads the profile the backend has for the current key (the game's, or the default).
    void loadProfile() {
        if (!client_get_profile(&client, &key, &profile)) {
            std::memset(&profile, 0, sizeof(profile));
            profile.key = key;
            profile.mode = DockPerfMode_Docked;
            profile.set_mask = (key.kind == DockPerfKey_Default) ? DockPerfField_All : DockPerfField_Mode;
        }
        saved = profile;
        dirty = false;
    }

    void refreshData() {
        hasStatus = client_status(&client, &status);
        telemetry_read(&telem);
        DockPerfGlobal global;
        if ((ticks % 4) == 0 && client_get_global(&client, &global)) {
            dockPerfOn = global.enabled != 0;
            if (!limitDirty) {
                tempLimit = global.soc_limit_c;
            }
        }

        DockPerfKey wanted{};
        bool game = false;
        if (hasStatus && (status.flags & DockPerfStatus_Running) && hasBuildId(status.build_id)) {
            wanted.kind = DockPerfKey_Build;
            std::memcpy(wanted.key, status.build_id, DOCKPERF_BUILD_ID_SIZE);
            game = true;
        } else {
            wanted.kind = DockPerfKey_Default;
        }
        targetingGame = game;

        // A new game or a first read: start again from what the backend has, dropping any draft.
        // Otherwise, with nothing pending, pick up outside changes every few seconds.
        if (!hasKey || !sameKey(key, wanted)) {
            key = wanted;
            hasKey = true;
            loadProfile();
            applyNote[0] = '\0';
        } else if (!dirty && (ticks % 4) == 0) {
            loadProfile();
        }
        ++ticks;
    }

    uint32_t lastCpuHz = UINT32_MAX, lastGpuHz = UINT32_MAX, lastMemHz = UINT32_MAX;
    uint32_t lastTempLimit = UINT32_MAX;
    int lastExpOn = -1;
    bool lastExpCpu = false, lastExpGpu = false, lastExpMem = false;
    char lastApplyText[48] = {0};

    void syncLabels() {
        const char* profStr = modeName(profile.mode);
        if (hasStatus && (status.flags & DockPerfStatus_Running) && status.program_id != 0) {
            std::snprintf(lineApp, sizeof(lineApp), TR("App: %016llX  Profile: %s", "Игра: %016llX  Режим: %s", "App: %016llX  Perfil: %s"),
                          static_cast<unsigned long long>(status.program_id), profStr);
        } else {
            std::snprintf(lineApp, sizeof(lineApp), TR("App ID: None (Home)  Profile: %s", "Игра: нет (Меню)  Режим: %s", "App: ninguna (Home)  Perfil: %s"), profStr);
        }

        if (hasStatus && (status.cpu_hz || status.gpu_hz || status.mem_hz)) {
            char cpu[32], gpu[32], mem[32];
            formatClock("CPU", status.cpu_hz, saved.cpu_hz, cpu, sizeof(cpu));
            formatClock("GPU", status.gpu_hz, saved.gpu_hz, gpu, sizeof(gpu));
            formatClock("MEM", status.mem_hz, saved.mem_hz, mem, sizeof(mem));
            std::snprintf(lineClocks, sizeof(lineClocks), "%s  %s  %s MHz", cpu, gpu, mem);
        } else {
            std::snprintf(lineClocks, sizeof(lineClocks), "CPU ---  GPU ---  MEM --- MHz");
        }

        const float socC = telem.has_soc ? telem.soc_c :
            (hasStatus && status.soc_mc != INT32_MIN ? status.soc_mc / 1000.0f : -1.0f);
        std::snprintf(lineSensors, sizeof(lineSensors), "SoC %.1f  PCB %.1f  Skin %.1f C",
                      socC >= 0.0f ? socC : 0.0f,
                      telem.has_pcb ? telem.pcb_c : 0.0f,
                      telem.has_skin ? telem.skin_c : 0.0f);
        const char* pwrStr = hasStatus
            ? ((status.flags & DockPerfStatus_Plugged) ? TR("Charger", "Зарядка", "Cargador") : TR("Battery", "Батарея", "Batería"))
            : "--";
        std::snprintf(lineFanBat, sizeof(lineFanBat), "%s %.0f%%   %s %u%%   %s",
                      TR("Fan", "Кулер", "Vent."), telem.has_fan ? telem.fan_pct : 0.0f,
                      TR("Bat", "Бат.", "Bat."), static_cast<unsigned>(telem.has_battery ? telem.battery_pct : 0),
                      pwrStr);

        const char* st = TR("Standby", "Ожидание", "En espera");
        if (client.state == ClientOffline) {
            st = TR("Offline (INI fallback)", "Офлайн (INI)", "Sin conexión (INI)");
        } else if (!hasStatus) {
            st = TR("Connecting to backend...", "Подключение...", "Conectando...");
        } else {
            // Say why clocks are not held, from the flags every backend sends.
            const uint32_t f = status.flags;
            if (!dockPerfOn) {
                st = TR("DockPerf is off", "DockPerf выключен", "DockPerf apagado");
            } else if (f & DockPerfStatus_Holding) {
                st = TR("Holding custom clocks", "Частоты удерживаются", "Frecuencias fijadas");
            } else if (!(f & DockPerfStatus_Running)) {
                st = TR("No game running", "Игра не запущена", "Sin juego activo");
            } else if (f & DockPerfStatus_Hot) {
                st = TR("Too hot: cooling down", "Перегрев: охлаждение", "Muy caliente");
            } else if (!(f & DockPerfStatus_Plugged)) {
                st = TR("Plug in the charger", "Подключите зарядку", "Conecta el cargador");
            } else if (f & DockPerfStatus_RealDocked) {
                st = TR("Docked: system clocks", "Док: авточастоты", "Dock: auto");
            } else if (!(f & DockPerfStatus_Focus)) {
                st = TR("Game not in focus", "Игра свёрнута", "Juego sin foco");
            } else if (f & DockPerfStatus_Failed) {
                st = TR("Failed: restart the game", "Ошибка: перезапустите игру", "Error: reinicia el juego");
            } else {
                st = TR("Waiting to start", "Подготовка...", "Esperando...");
            }
#ifdef DOCKPERF_STATUS_REASON_SHIFT
            const uint32_t reason = (status.flags >> DOCKPERF_STATUS_REASON_SHIFT) & 0xFFu;
            if (status.flags & DockPerfStatus_Warm) {
                st = TR("Warm: GPU stepped down", "Нагрев: GPU снижен", "Calor: GPU bajada");
            } else if (reason != 0 && reason < DockPerfReason_Count) {
                st = kReasonLabels[reason];
            }
#endif
        }
        std::snprintf(lineStatus, sizeof(lineStatus), TR("Status: %s", "Статус: %s", "Estado: %s"), st);

        if (profileHeader) {
            profileHeader->setText(targetingGame ? TR("Active Game Profile", "Профиль текущей игры", "Perfil del juego activo") : TR("Default Profile", "Профиль по умолчанию", "Perfil por defecto"));
        }
        if (modeItem) {
            modeItem->setValue(modeName(profile.mode));
        }
        char buf[48];
        const bool expCpu = rates_is_experimental_hz(RateCpu, profile.cpu_hz);
        const bool expGpu = rates_is_experimental_hz(RateGpu, profile.gpu_hz);
        const bool expMem = rates_is_experimental_hz(RateMem, profile.mem_hz);
        if (cpuItem && (profile.cpu_hz != lastCpuHz || expCpu != lastExpCpu)) {
            lastCpuHz = profile.cpu_hz; lastExpCpu = expCpu;
            formatRateLabel(profile.cpu_hz, buf, sizeof(buf));
            if (expCpu) std::strncat(buf, " [EXP]", sizeof(buf) - std::strlen(buf) - 1);
            cpuItem->setValue(buf);
        }
        if (gpuItem && (profile.gpu_hz != lastGpuHz || expGpu != lastExpGpu)) {
            lastGpuHz = profile.gpu_hz; lastExpGpu = expGpu;
            formatRateLabel(profile.gpu_hz, buf, sizeof(buf));
            if (expGpu) std::strncat(buf, " [EXP]", sizeof(buf) - std::strlen(buf) - 1);
            gpuItem->setValue(buf);
        }
        if (memItem && (profile.mem_hz != lastMemHz || expMem != lastExpMem)) {
            lastMemHz = profile.mem_hz; lastExpMem = expMem;
            formatRateLabel(profile.mem_hz, buf, sizeof(buf));
            if (expMem) std::strncat(buf, " [EXP]", sizeof(buf) - std::strlen(buf) - 1);
            memItem->setValue(buf);
        }
        if (fanModeItem) {
            fanModeItem->setValue(fanModeName(fanCfg.mode));
        }
        if (fanSpeedItem) {
            std::snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(fanCfg.fixed_pct));
            fanSpeedItem->setValue(buf);
        }
        if (applyItem) {
            const char *txt = (dirty || limitDirty || fanDirty)
                ? TR("Pending changes", "Есть изменения", "Cambios pendientes")
                : applyNote;
            if (std::strcmp(txt, lastApplyText) != 0) {
                std::snprintf(lastApplyText, sizeof(lastApplyText), "%s", txt);
                applyItem->setValue(lastApplyText);
            }
        }
        if (limitItem && tempLimit != lastTempLimit) { lastTempLimit = tempLimit;
            if (tempLimit) {
                std::snprintf(buf, sizeof(buf), "%u\u00B0C", static_cast<unsigned>(tempLimit));
            } else {
                std::snprintf(buf, sizeof(buf), "--");
            }
            limitItem->setValue(buf);
        }
        const int expOn = rates_get_experimental() ? 1 : 0;
        if (expItem && expOn != lastExpOn) {
            lastExpOn = expOn;
            expItem->setValue(expOn
                ? TR("ON (EXPERIM.!)", "ВКЛ (ЭКСПЕР.!)", "SÍ (EXPERIM.!)")
                : TR("OFF (4 safe)", "ВЫКЛ (4 базов.)", "NO (4 seguras)"));
        }
    }

    void edited() {
        dirty = true;
        noteCleared();
    }

    void noteCleared() {
        applyNote[0] = '\0';
        syncLabels();
    }

    // The temperature limit is a global setting; clocks resume 10 C under it.
    bool sendLimit() {
        DockPerfGlobal global;
        if (!client_get_global(&client, &global)) return false;
        global.soc_limit_c = tempLimit;
        global.soc_resume_c = tempLimit - 10;
        return R_SUCCEEDED(client_set_global(&client, &global));
    }

    void apply() {
        if (!dirty && !limitDirty && !fanDirty) {
            std::snprintf(applyNote, sizeof(applyNote), "%s", TR("Nothing to apply", "Нет изменений", "Sin cambios"));
        } else {
            bool ok = true;
            if (dirty) {
                if (R_SUCCEEDED(client_set_profile(&client, &profile))) {
                    loadProfile();
                } else {
                    ok = false;
                }
            }
            if (limitDirty) {
                if (sendLimit()) {
                    limitDirty = false;
                } else {
                    ok = false;
                }
            }
            if (fanDirty) {
                if (fan_cfg_save(DOCKPERF_FAN_PATH, &fanCfg)) {
                    fanDirty = false;
                } else {
                    ok = false;
                }
            }
            std::snprintf(applyNote, sizeof(applyNote), "%s", ok ? TR("Saved", "Сохранено", "Guardado") : TR("Failed", "Ошибка", "Error"));
        }
        syncLabels();
    }

public:
    DockPerfGui() {
        rates_load_experimental(DOCKPERF_EXP_PATH);
        fan_cfg_load(DOCKPERF_FAN_PATH, &fanCfg);
        telemetry_open();
        client_open(&client);
        refreshData();
        syncLabels();
    }

    ~DockPerfGui() override {
        client_close(&client);
        telemetry_close();
    }

    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("DockPerf", APP_VERSION);
        auto* list = new tsl::elm::List();

        list->addItem(new tsl::elm::CustomDrawer([this](tsl::gfx::Renderer* renderer, s32 x, s32 y, s32 w, s32 h) {
            (void)w; (void)h;
            renderer->drawString(lineApp, false, x + 10, y + 16, 15, renderer->a(tsl::style::color::ColorText));
            renderer->drawString(lineClocks, false, x + 10, y + 33, 15, renderer->a(tsl::style::color::ColorHighlight));
            renderer->drawString(lineSensors, false, x + 10, y + 50, 14, renderer->a(tsl::style::color::ColorText));
            renderer->drawString(lineFanBat, false, x + 10, y + 67, 14, renderer->a(tsl::style::color::ColorText));
            renderer->drawString(lineStatus, false, x + 10, y + 84, 14, renderer->a(tsl::style::color::ColorDescription));
            const bool expMode = profile.mode == DockPerfMode_HandheldPlus ||
                                 profile.mode == DockPerfMode_DockedPlus;
            if (expMode) {
                renderer->drawString(
                    TR("! [EXP] Power guard OFF (battery CPU /2 risk)",
                       "! [EXP] Защита ВЫКЛ (на батарее CPU /2)",
                       "! [EXP] Sin protección (batería CPU /2)"),
                    false, x + 10, y + 101, 13, renderer->a(tsl::style::color::ColorHighlight));
            } else if (rates_get_experimental()) {
                renderer->drawString(
                    TR("! UNTESTED experim. clocks (crash/heat risk)",
                       "! НЕ ПРОВЕРЕНО: риск вылета / перегрева",
                       "! SIN PROBAR: riesgo de fallo / calor"),
                    false, x + 10, y + 101, 13, renderer->a(tsl::style::color::ColorHighlight));
            }
        }), 110);

        profileHeader = new tsl::elm::CategoryHeader(targetingGame ? TR("Active Game Profile", "Профиль текущей игры", "Perfil del juego activo") : TR("Default Profile", "Профиль по умолчанию", "Perfil por defecto"));
        list->addItem(profileHeader);

        modeItem = new tsl::elm::ListItem(TR("Mode", "Режим", "Modo"), TR("Docked", "Док", "Dock"));
        modeItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                profile.mode = nextMode(profile.mode);
                profile.set_mask |= DockPerfField_Mode;
                edited();
                return true;
            }
            return false;
        });
        list->addItem(modeItem);

        cpuItem = new tsl::elm::ListItem("CPU", "System (Auto)");
        cpuItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                profile.cpu_hz = nextOfferedRate(&client, RateCpu, profile.cpu_hz);
                profile.set_mask |= DockPerfField_Cpu;
                edited();
                return true;
            }
            return false;
        });
        list->addItem(cpuItem);

        gpuItem = new tsl::elm::ListItem("GPU", "System (Auto)");
        gpuItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                profile.gpu_hz = nextOfferedRate(&client, RateGpu, profile.gpu_hz);
                profile.set_mask |= DockPerfField_Gpu;
                edited();
                return true;
            }
            return false;
        });
        list->addItem(gpuItem);

        memItem = new tsl::elm::ListItem("MEM", "System (Auto)");
        memItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                profile.mem_hz = nextOfferedRate(&client, RateMem, profile.mem_hz);
                profile.set_mask |= DockPerfField_Mem;
                edited();
                return true;
            }
            return false;
        });
        list->addItem(memItem);

        limitItem = new tsl::elm::ListItem(TR("Temp Limit", "Лимит темп.", "Límite temp."), "--");
        limitItem->setClickListener([this](u64 keys) {
            if ((keys & HidNpadButton_A) && tempLimit) {
                tempLimit = lowerTempLimit(tempLimit);
                limitDirty = true;
                noteCleared();
                syncLabels();
                return true;
            }
            return false;
        });
        list->addItem(limitItem);

        expItem = new tsl::elm::ListItem(TR("Exp. Clocks", "Нестанд. частоты", "Frec. experim."), "");
        expItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                const bool next = !rates_get_experimental();
                rates_set_experimental(next);
                const bool ok = rates_save_experimental(DOCKPERF_EXP_PATH, next);
                if (!ok) {
                    std::snprintf(applyNote, sizeof(applyNote), "%s",
                        TR("Exp save failed", "Ошибка сохранения", "Error al guardar"));
                } else if (next) {
                    std::snprintf(applyNote, sizeof(applyNote), "%s",
                        TR("EXP ON: untested!", "ЭКСП. ВКЛ: осторожно!", "EXP SÍ: ¡sin probar!"));
                } else {
                    std::snprintf(applyNote, sizeof(applyNote), "%s",
                        TR("Safe 4-step mode", "Базовые 4 шага", "Modo seguro (4)"));
                }
                syncLabels();
                return true;
            }
            return false;
        });
        list->addItem(expItem);

        fanModeItem = new tsl::elm::ListItem(TR("Fan Mode", "Режим кулера", "Modo vent."), "");
        fanModeItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                fanCfg.mode = static_cast<uint8_t>((fanCfg.mode + 1) % FanMode_Count);
                fanDirty = true;
                noteCleared();
                return true;
            }
            return false;
        });
        list->addItem(fanModeItem);

        fanSpeedItem = new tsl::elm::ListItem(TR("Fan Fixed %", "Фикс кулера %", "Vent. fijo %"), "");
        fanSpeedItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                int next = static_cast<int>(fanCfg.fixed_pct) + 10;
                if (next > FAN_MAX_PCT) next = FAN_MIN_PCT;
                fanCfg.fixed_pct = static_cast<uint8_t>(next);
                fanCfg.mode = FanMode_Fixed;
                fanDirty = true;
                noteCleared();
                return true;
            }
            return false;
        });
        list->addItem(fanSpeedItem);

        applyItem = new tsl::elm::ListItem(TR("Apply & Save", "Применить и сохранить", "Aplicar y guardar"), "");
        applyItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                apply();
                return true;
            }
            return false;
        });
        list->addItem(applyItem);

        hudItem = new tsl::elm::ListItem(TR("Mini-HUD (in-game)", "Мини-HUD (поверх игры)", "Mini-HUD (en juego)"), "L+R+v");
        hudItem->setClickListener([this](u64 keys) {
            if (keys & HidNpadButton_A) {
                tsl::changeTo<DockPerfHudGui>(&client, &fanCfg);
                return true;
            }
            return false;
        });
        list->addItem(hudItem);

        auto* unloadItem = new tsl::elm::ListItem(TR("Disable overlay", "Выключить оверлей", "Desactivar overlay"), "OFF");
        unloadItem->setClickListener([](u64 keys) {
            if (keys & HidNpadButton_A) {
                mkdir("sdmc:/config", 0777);
                mkdir("sdmc:/config/nx-ovlloader", 0777);
                if (FILE* f = std::fopen("sdmc:/config/nx-ovlloader/exit_flag.bin", "wb")) {
                    const uint8_t one = 1;
                    std::fwrite(&one, 1, 1, f);
                    std::fclose(f);
                }
                tsl::Overlay::get()->close();
                return true;
            }
            return false;
        });
        list->addItem(unloadItem);

        syncLabels();
        frame->setContent(list);
        return frame;
    }

    void update() override {
        const u64 now = armTicksToNs(armGetSystemTick());
        if (now - lastTick >= 500000000ULL) {
            lastTick = now;
            refreshData();
            syncLabels();
        }
    }
};

class DockPerfOverlay : public tsl::Overlay {
public:
    std::unique_ptr<tsl::Gui> loadInitialGui() override {
        return initially<DockPerfGui>();
    }
};

int main(int argc, char** argv) {
    return tsl::loop<DockPerfOverlay>(argc, argv);
}
