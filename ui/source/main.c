// dockperf-ui: DockPerf's frontend, a text console NRO started from hbmenu. Screens: status, the
// games DockPerf has seen and their exceptions, [default], the in-game module and kaihen.ini's
// whitelist, and the log. NRO and game never run together, so a change applies at the game's next
// launch; a kaihen.ini change at the next reboot and Kaihen run.
#include <stdarg.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <switch.h>
#include <kaihen.h>

#include "client.h"
#include "games.h"
#include "installed.h"
#include "kaihen_ini.h"
#include "module.h"
#include "rates.h"
#include "fan_cfg.h"
#include "telemetry.h"
#include "ui_strings.h"
#ifndef DOCKPERF_LANG
#define DOCKPERF_LANG 0
#endif
#if DOCKPERF_LANG == 1
#include "font_ru.h"
static ConsoleFont dockperf_custom_font = { dockperf_font_ru, 0, 256, 16, 16 };
#define T(en, ru, es) (ru)
#elif DOCKPERF_LANG == 2
#include "font_es.h"
static ConsoleFont dockperf_custom_font = { dockperf_font_es, 0, 256, 16, 16 };
#define T(en, ru, es) (es)
#else
#define T(en, ru, es) (en)
#endif

#define SEEN_PATH "sdmc:/kaihen/config/dockperf-seen.ini"
#define KAIHEN_INI_PATH "sdmc:/kaihen/config/kaihen.ini"
#define LOG_PATH "sdmc:/kaihen/logs/dockperf.log"
#define VESPER_ROOT "sdmc:/ns2jb-modloader"
// The console's size in characters, read at start; ROWS excludes the final blank row.
static int screen_columns = 80, screen_rows = 45;
static PrintConsole *ui_console;
static bool allow_footer_row;
#define COLUMNS screen_columns
#define ROWS (screen_rows - 1)

// The module this frontend installs: hook/build/subsdk, bundled by source/module_blob.s.
extern const uint8_t dockperf_module_start[], dockperf_module_end[];

typedef enum { ScreenMenu, ScreenStatus, ScreenGames, ScreenBuilds, ScreenEditor, ScreenFan, ScreenModule, ScreenLog } Screen;

// One field of a profile in the editor. For an exception, -1 means "from [default]".
enum { FieldMode, FieldNotify, FieldCpu, FieldGpu, FieldMem, FieldCount };

typedef struct {
    bool is_default;
    int game; // index into games, -1 for [default]
    DockPerfKey key;
    bool exists;       // the exception is in the file
    int64_t value[FieldCount]; // -1: from [default] (exceptions only)
    int whitelist;     // kaihen.ini: 1 / 0, -1 when the program cannot have the module
    int whitelist_saved;
    bool dirty;
    int row;
    int activity_log;
} Editor;

static struct {
    Screen screen;
    int menu_row;
    Client client;
    DockPerfProfile defaults;
    DockPerfGlobal global;
    Game games[GAMES_MAX];
    InstalledProgram installed[INSTALLED_MAX];
    unsigned installed_count;
    unsigned game_count;
    int game_row, game_top;
    uint64_t game_program_id;
    int build_row, build_top;
    Editor editor;
    Screen editor_return_screen;
    char *kaihen_ini; // the file's text, "" when missing
    ModuleInfo module;
    int module_row, module_top;
    char *log_lines[256];
    unsigned log_count;
    int log_top;
    char message[160];
    bool redraw;
    bool kaihen_ini_readable;
    FanConfig fan_cfg;
    int fan_row;
    bool fan_dirty;
    bool ovl_running;
} app;

//----------------------------------------------------------------------------- helpers

static void say(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(app.message, sizeof(app.message), format, args);
    va_end(args);
}

static void hex(const uint8_t *bytes, unsigned size, char *out)
{
    for (unsigned i = 0; i < size; i++)
        sprintf(out + i * 2, "%02X", bytes[i]);
}

static bool row_warning_enabled(void)
{
    static bool initialized;
    static bool enabled;
    if (!initialized) {
        Config config;
        ConfigReport report;
        config_load(DOCKPERF_CONFIG_PATH, &config, &report);
        enabled = config.global.log_quiet == 0;
        initialized = true;
    }
    return enabled;
}

static unsigned visible_length(const char *text)
{
    unsigned length = 0;
    while (*text && *text != '\n' && *text != '\r') {
        if ((unsigned char)*text == 0x1b) {
            text++;
            while (*text && *text != 'm')
                text++;
            if (*text)
                text++;
        } else {
            if ((unsigned char)*text >= 0x20 && (unsigned char)*text != 0x7f)
                length++;
            else if (*text == '\t')
                length++;
            text++;
        }
    }
    return length;
}

static void copy_visible_range(char *out, size_t size, const char *text,
                               unsigned start, unsigned count)
{
    unsigned visible = 0;
    size_t used = 0;
    char style[32] = "";
    const unsigned end = start + count;
    while (*text && *text != '\n' && *text != '\r') {
        if ((unsigned char)*text == 0x1b) {
            const char *escape = text++;
            while (*text && *text != 'm')
                text++;
            if (*text)
                text++;
            const size_t length = (size_t)(text - escape);
            if (visible < start) {
                if (length < sizeof(style)) {
                    memcpy(style, escape, length);
                    style[length] = '\0';
                }
            } else if (visible < end && length < size - used) {
                memcpy(out + used, escape, length);
                used += length;
            }
            continue;
        }
        const unsigned char c = (unsigned char)*text++;
        if (c < 0x20 || c == 0x7f)
            continue;
        if (visible >= start && visible < end && used + 1 < size)
            out[used++] = (char)c;
        visible++;
        if (visible >= end)
            break;
    }
    if (style[0] && start && used + strlen(style) < size) {
        memmove(out + strlen(style), out, used);
        memcpy(out, style, strlen(style));
        used += strlen(style);
    }
    out[used] = '\0';
}

static void short_id(const uint8_t *bytes, unsigned size, char *out, unsigned out_size)
{
    char full[DOCKPERF_BUILD_ID_SIZE * 2 + 1];
    if (size > DOCKPERF_BUILD_ID_SIZE)
        size = DOCKPERF_BUILD_ID_SIZE;
    hex(bytes, size, full);
    if (size <= 8) {
        snprintf(out, out_size, "%s", full);
        return;
    }
    snprintf(out, out_size, "%.8s...%s", full, full + size * 2 - 8);
}

static void wrap_text(const char *text, const char *continuation, unsigned first_column, bool indent_first)
{
    const unsigned columns = COLUMNS < 80 ? (unsigned)COLUMNS : 80;
    const int width = columns > 1 ? (int)columns - 1 : 1;
    const unsigned indent = (unsigned)strlen(continuation);
    unsigned column = first_column;
    if (indent_first) {
        for (unsigned i = 0; i < first_column; i++)
            putchar(' ');
    }
    const char *p = text;
    while (*p) {
        if (ui_console && ui_console->cursorY >= screen_rows - 2)
            break;
        while (*p == ' ' || *p == '\t' || *p == '\r')
            p++;
        if (*p == '\n') {
            putchar('\n');
            printf("%s", continuation);
            column = indent;
            p++;
            continue;
        }
        if (!*p)
            break;
        const char *word = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
            p++;
        unsigned length = (unsigned)(p - word);
        const unsigned base = indent_first && column == first_column ? first_column : indent;
        if (column > base && column + 1 + length > (unsigned)width) {
            putchar('\n');
            printf("%s", continuation);
            column = indent;
        } else if (column > base && column + 1 < (unsigned)width) {
            putchar(' ');
            column++;
        }
        while (length) {
            unsigned available = column < (unsigned)width ? (unsigned)width - column : 0;
            if (!available) {
                putchar('\n');
                printf("%s", continuation);
                column = indent;
                available = column < (unsigned)width ? (unsigned)width - column : 1;
            }
            unsigned chunk = length < available ? length : available;
            printf("%.*s", (int)chunk, word);
            word += chunk;
            length -= chunk;
            column += chunk;
            if (length) {
                putchar('\n');
                printf("%s", continuation);
                column = indent;
            }
        }
    }
    putchar('\n');
}

static void wrapped_text(const char *text, const char *continuation, unsigned first_column)
{
    wrap_text(text, continuation, first_column, true);
}

static int ui_selfcheck_rows;
static int ui_selfcheck_max_len;
static int ui_selfcheck_overlaps;

static void fixed_row(bool selected, const char *text)
{
    char row[1024];
    const unsigned columns = COLUMNS < 80 ? (unsigned)COLUMNS : 80;
    const unsigned limit = columns > 1 ? columns - 1 : 1;
    const unsigned indent = 1;
    const unsigned content_limit = limit > indent ? limit - indent : 0;
    const unsigned full_length = visible_length(text);
    ui_selfcheck_rows++;
    if ((int)full_length > ui_selfcheck_max_len)
        ui_selfcheck_max_len = (int)full_length;
    unsigned used = 0;
    static bool warned;
    if (ui_console && ui_console->cursorY >= screen_rows - 2 && !allow_footer_row)
        return;
    if (selected) {
        used = (unsigned)snprintf(row, sizeof(row), " ");
        memcpy(row + used, "\033[7m", 4);
        used += 4;
    } else {
        row[0] = ' ';
        used = indent;
    }

    if (full_length > content_limit) {
        const unsigned retained = content_limit > 3 ? content_limit - 3 : 0;
        const unsigned left = retained / 2;
        const unsigned right = retained - left;
        char part[768];
        copy_visible_range(part, sizeof(part), text, 0, left);
        const size_t part_length = strlen(part);
        memcpy(row + used, part, part_length);
        used += (unsigned)part_length;
        if (content_limit >= 3) {
            memcpy(row + used, "\033[0m", sizeof("\033[0m") - 1);
            used += sizeof("\033[0m") - 1;
            memcpy(row + used, "...", 3);
            used += 3;
        }
        if (right) {
            copy_visible_range(part, sizeof(part), text, full_length - right, right);
            const size_t suffix_length = strlen(part);
            memcpy(row + used, part, suffix_length);
            used += (unsigned)suffix_length;
        }
        if (!warned && row_warning_enabled()) {
            fprintf(stderr, "dockperf-ui: warning: console row truncated to %u columns\n", columns);
            warned = true;
        }
    } else {
        copy_visible_range(row + used, sizeof(row) - used, text, 0, full_length);
        used += (unsigned)strlen(row + used);
    }
    memcpy(row + used, "\033[0m", sizeof("\033[0m"));
    const int before = ui_console ? ui_console->cursorY : -1;
    printf("%s\n", row);
    if (ui_console)
        assert(ui_console->cursorY == before + 1);
}

static void fixed_rowf(bool selected, const char *format, ...)
{
    char text[768];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    fixed_row(selected, text);
}

static char *read_text(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        if (errno == ENOENT) {
            char backup[256];
            snprintf(backup, sizeof(backup), "%s.bak", path);
            if (access(backup, F_OK) == 0) {
                if (rename(backup, path) == 0)
                    file = fopen(path, "rb");
                else {
                    app.kaihen_ini_readable = false;
                    return strdup("");
                }
            }
        }
        if (!file) {
            app.kaihen_ini_readable = errno == ENOENT;
            return strdup("");
        }
    }
    app.kaihen_ini_readable = true;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        app.kaihen_ini_readable = false;
        return strdup("");
    }
    const long size = ftell(file);
    if (size < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        app.kaihen_ini_readable = false;
        return strdup("");
    }
    char *text = malloc(size > 0 ? (size_t)size + 1 : 1);
    if (!text) {
        fclose(file);
        app.kaihen_ini_readable = false;
        return strdup("");
    }
    const size_t read = size > 0 ? fread(text, 1, (size_t)size, file) : 0;
    text[read] = '\0';
    if (ferror(file))
        app.kaihen_ini_readable = false;
    fclose(file);
    return text;
}

// Writes path.tmp, then swaps through path.bak so a failed rename can restore the old file.
static bool write_text(const char *path, const char *text)
{
    char temp[256], backup[256];
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    snprintf(backup, sizeof(backup), "%s.bak", path);
    FILE *file = fopen(temp, "wb");
    if (!file)
        return false;
    const size_t size = strlen(text);
    bool ok = fwrite(text, 1, size, file) == size;
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        unlink(temp);
        return false;
    }
    if (access(path, F_OK) != 0) {
        if (access(backup, F_OK) == 0) {
            unlink(temp);
            return false;
        }
        if (rename(temp, path) == 0)
            return true;
        unlink(temp);
        return false;
    }
    if (access(backup, F_OK) == 0 || rename(path, backup) != 0) {
        unlink(temp);
        return false;
    }
    if (rename(temp, path) != 0) {
        rename(backup, path);
        unlink(temp);
        return false;
    }
    unlink(backup);
    return true;
}

static const char *mode_name(int64_t mode)
{
    return mode == DockPerfMode_Docked ? T("docked", "\244\256\252", "dock") :
           mode == DockPerfMode_Handheld ? T("handheld", "\257\256\340\342\240\342\250\242", "port\341til") :
           mode == DockPerfMode_HandheldPlus ? T("handheld+", "\257\256\340\342\240\342\250\242+", "port\341til+") :
           mode == DockPerfMode_DockedPlus ? T("docked+", "\244\256\252+", "dock+") : T("system", "\341\250\341\342\245\254\240", "sistema");
}

static void field_text(int field, int64_t value, char *out, unsigned size)
{
    switch (field) {
        case FieldMode: snprintf(out, size, "%s", mode_name(value)); break;
        case FieldNotify: snprintf(out, size, "%s", value ? ui_str(S_VALUE_ON) : ui_str(S_VALUE_OFF)); break;
        default: rates_format((uint32_t)value, out, size); break;
    }
}

static int64_t profile_field(const DockPerfProfile *profile, int field)
{
    switch (field) {
        case FieldMode: return profile->mode;
        case FieldNotify: return profile->notify;
        case FieldCpu: return profile->cpu_hz;
        case FieldGpu: return profile->gpu_hz;
        default: return profile->mem_hz;
    }
}

static const uint32_t field_bit[FieldCount] = {
    DockPerfField_Mode, DockPerfField_Notify, DockPerfField_Cpu, DockPerfField_Gpu, DockPerfField_Mem,
};

static int find_game(const uint8_t *build_id)
{
    for (unsigned i = 0; i < app.game_count; i++) {
        if (!memcmp(app.games[i].build_id, build_id, DOCKPERF_BUILD_ID_SIZE))
            return (int)i;
    }
    return -1;
}

static DockPerfKey build_key(const Game *game)
{
    DockPerfKey key = { .kind = DockPerfKey_Build };
    memcpy(key.key, game->build_id, DOCKPERF_BUILD_ID_SIZE);
    return key;
}

static DockPerfKey program_key(uint64_t program_id)
{
    DockPerfKey key = { .kind = DockPerfKey_Program };
    memcpy(key.key, &program_id, sizeof(program_id));
    return key;
}

static void profile_overlay(DockPerfProfile *to, const DockPerfProfile *from)
{
    if (from->set_mask & DockPerfField_Mode)
        to->mode = from->mode;
    if (from->set_mask & DockPerfField_Notify)
        to->notify = from->notify;
    if (from->set_mask & DockPerfField_Cpu)
        to->cpu_hz = from->cpu_hz;
    if (from->set_mask & DockPerfField_Gpu)
        to->gpu_hz = from->gpu_hz;
    if (from->set_mask & DockPerfField_Mem)
        to->mem_hz = from->mem_hz;
}

static void requested_clocks(const DockPerfStatus *status, DockPerfProfile *out)
{
    *out = app.defaults;
    DockPerfProfile profile;
    const DockPerfKey program = program_key(status->program_id);
    if (client_get_profile(&app.client, &program, &profile))
        profile_overlay(out, &profile);
    DockPerfKey build = { .kind = DockPerfKey_Build };
    memcpy(build.key, status->build_id, DOCKPERF_BUILD_ID_SIZE);
    if (client_get_profile(&app.client, &build, &profile))
        profile_overlay(out, &profile);
}

static void clock_actual(uint32_t hz, bool holding, char *out, unsigned size)
{
    if (!holding && !hz) {
        snprintf(out, size, "%s", ui_str(S_CLOCK_PAUSED));
        return;
    }
    rates_format(hz, out, size);
}

static const char *clock_status(bool holding, uint32_t actual_hz, uint32_t requested_hz)
{
    if (!holding)
        return ui_str(S_CLOCK_PAUSED);
    if (actual_hz < requested_hz && requested_hz - actual_hz > 5000000u)
        return "Reset by system";
    if (!requested_hz)
        return ui_str(S_VALUE_SYSTEM);
    return ui_str(S_CLOCK_ON);
}

// Names the games KaiVesper's folders did not from the system's titles. A host's title is not the
// game it ran, so do not use a KaiVesper host's title as a game name.
static void name_from_system(void)
{
    for (unsigned g = 0; g < app.game_count; g++) {
        Game *game = &app.games[g];
        for (unsigned i = 0; i < app.installed_count && !game->name[0]; i++) {
            const InstalledProgram *p = &app.installed[i];
            if (p->program_id == game->program_id && !p->vesper_host && p->name[0])
                snprintf(game->name, sizeof(game->name), "%s", p->name);
        }
    }
}

static void reload(void)
{
    if (!client_get_profile(&app.client, &(DockPerfKey){ .kind = DockPerfKey_Default }, &app.defaults))
        memset(&app.defaults, 0, sizeof(app.defaults));
    if (!client_get_global(&app.client, &app.global))
        memset(&app.global, 0, sizeof(app.global));
    const GamesPaths paths = { .seen = SEEN_PATH, .vesper_root = VESPER_ROOT,
                               .vesper_config = "sdmc:/vesper", .kaihen_contents = "sdmc:/kaihen/contents" };
    app.game_count = games_load(&paths, app.games, GAMES_MAX);
    app.installed_count = installed_load(app.installed, INSTALLED_MAX);
    name_from_system();
    free(app.kaihen_ini);
    app.kaihen_ini = read_text(KAIHEN_INI_PATH);
    module_inspect(MODULE_DIR, dockperf_module_start + 0x40, &app.module);
}

//----------------------------------------------------------------------------- drawing

static void header(const char *title)
{
    (void)title;
    consoleClear();
    const char *connection = app.client.state == ClientOnline ? T("Connected", "\217\256\244\252\253\356\347\245\255\256", "Conectado") : T("Not connected", "\215\245\342 \341\242\357\247\250", "Sin conexi\363n");
    const bool paused = app.screen == ScreenMenu || app.screen == ScreenEditor ||
                        app.screen == ScreenGames || app.screen == ScreenBuilds ||
                        app.screen == ScreenFan || app.screen == ScreenModule || app.screen == ScreenLog;
    const char *boost = app.client.state != ClientOnline ? T("Boost OFF", "\201\343\341\342 \202\233\212\213", "Boost APAG.") :
                        paused ? T("Boost Paused", "\201\343\341\342 \217\240\343\247\240", "Boost Pausa") : app.global.enabled ? T("Boost ON", "\201\343\341\342 \202\212\213", "Boost ACT.") : T("Boost OFF", "\201\343\341\342 \202\233\212\213", "Boost APAG.");
    UiColor boost_role = app.client.state != ClientOnline ? COL_BAD :
                         paused ? COL_WARN : app.global.enabled ? COL_GOOD : COL_BAD;
    char title_row[256];
    title_row[0] = '\0';
    ui_append_colored(title_row, sizeof(title_row), "DockPerf 1.0", COL_TITLE);
    ui_append_colored(title_row, sizeof(title_row), " - ", COL_NEUTRAL);
    ui_append_colored(title_row, sizeof(title_row), connection,
                      app.client.state == ClientOnline ? COL_GOOD : COL_BAD);
    ui_append_colored(title_row, sizeof(title_row), " - ", COL_NEUTRAL);
    ui_append_colored(title_row, sizeof(title_row), boost, boost_role);
    fixed_row(false, title_row);
    char separator[80];
    const unsigned columns = COLUMNS < 80 ? (unsigned)COLUMNS : 80;
    const unsigned length = columns > 3 ? columns - 3 : 1;
    memset(separator, '-', length);
    separator[length] = '\0';
    fixed_row(false, separator);
}

// Keep the combined context and keys on the reserved row above the final blank row.
static void footer(const char *keys)
{
    char controls[512];
    if (ui_console) {
        ui_console->cursorX = 0;
        ui_console->cursorY = screen_rows - 2;
    }
    controls[0] = '\0';
    if (app.message[0]) {
        ui_append_colored(controls, sizeof(controls), app.message, COL_WARN);
        ui_append_colored(controls, sizeof(controls), "  ", COL_NEUTRAL);
    }
    ui_append_colored(controls, sizeof(controls), keys, COL_TITLE);
    ui_append_colored(controls, sizeof(controls), "   ", COL_TITLE);
    ui_append_colored(controls, sizeof(controls), ui_str(S_KEY_EXIT), COL_TITLE);
    allow_footer_row = true;
    fixed_row(false, controls);
    allow_footer_row = false;
}


static bool ovl_is_running(void)
{
    Service ro, hen;
    if (R_FAILED(kaihenGetRoSession(&ro)))
        return false;
    if (R_FAILED(kaihenOpenHomebrewSession(&ro, &hen)))
        return false;
    HenPluginName name = { 0 };
    snprintf(name.name, sizeof(name.name), "%s", "nx-ovlloader");
    HenPluginProcess proc = { 0 };
    const Result rc = henGetPluginProcess(&hen, &name, &proc);
    serviceClose(&hen);
    return R_SUCCEEDED(rc) && proc.process_id != 0;
}

static void ovl_toggle(void)
{
    Service ro, hen;
    if (R_FAILED(kaihenGetRoSession(&ro)) || R_FAILED(kaihenOpenHomebrewSession(&ro, &hen))) {
        say("%s", T("kaiHEN session unavailable.", "\215\245\342 \341\242\357\247\250 \341 kaiHEN.", "Sin sesi\363n kaiHEN."));
        return;
    }
    HenPluginName name = { 0 };
    snprintf(name.name, sizeof(name.name), "%s", "nx-ovlloader");
    HenPluginProcess proc = { 0 };
    const bool running = R_SUCCEEDED(henGetPluginProcess(&hen, &name, &proc)) && proc.process_id != 0;
    const HenPluginAction act = running ? HenPluginAction_Stop : HenPluginAction_Start;
    const Result rc = henRunPluginAction(&hen, &name, act);
    serviceClose(&hen);
    if (R_SUCCEEDED(rc)) {
        app.ovl_running = !running;
        say("%s", running
            ? T("Ultrahand stopping...", "\216\242\245\340\253\245\251 \242\353\252\253\356\347\240\245\342\341\357...", "Deteniendo Ultrahand...")
            : T("Ultrahand starting...", "\216\242\245\340\253\245\251 \247\240\257\343\341\252\240\245\342\341\357...", "Iniciando Ultrahand..."));
    } else {
        say(T("Overlay action failed (0x%08X).", "\216\350\250\241\252\240 \256\242\245\340\253\245\357 (0x%08X).", "Error overlay (0x%08X)."), (unsigned)rc);
    }
}

static void draw_menu(void)
{
    header(ui_str(S_SCREEN_HOME));
    char ovl_item[96];
    snprintf(ovl_item, sizeof(ovl_item), "%s: %s",
             T("Overlay (Ultrahand)", "\216\242\245\340\253\245\251 (Ultrahand)", "Overlay (Ultrahand)"),
             app.ovl_running ? T("ON", "\202\212\213", "S\315") : T("OFF", "\202\233\212\213", "NO"));
    const char *const items[] = { T("Status", "\221\342\240\342\343\341", "Estado"), T("Games", "\210\243\340\353", "Juegos"), T("Default settings", "\215\240\341\342\340\256\251\252\250 \257\256 \343\254\256\253\347\240\255\250\356", "Ajustes por defecto"),
                                    T("Fan control", "\202\245\255\342\250\253\357\342\256\340", "Ventilador"),
                                    T("Game support", "\217\256\244\244\245\340\246\252\240 \250\243\340", "Soporte de juegos"), T("Activity log", "\206\343\340\255\240\253 \341\256\241\353\342\250\251", "Registro"),
                                    ovl_item };
    for (int i = 0; i < 7; i++) {
        fixed_row(app.menu_row == i, items[i]);
    }
    printf("\n");
    wrapped_text(T("Changes apply when a game starts. Close the game before opening this app.", "\210\247\254\245\255\245\255\250\357 \257\340\250\254\245\255\357\356\342\341\357 \257\340\250 \341\342\240\340\342\245 \250\243\340\353. \207\240\252\340\256\251\342\245 \250\243\340\343 \257\245\340\245\244 \255\240\341\342\340\256\251\252\256\251.", "Los cambios se aplican al iniciar el juego. Cierra el juego antes de abrir esto."), "  ", 2);
    if (app.client.state == ClientOffline)
        wrapped_text("The settings service did not answer. Changes save directly to the settings file.",
                     "  ", 2);
    if (!app.kaihen_ini_readable)
        wrapped_text("Warning: kaihen.ini could not be read. Module whitelist changes are disabled.",
                     "  ", 2);
    char menu_footer[128];
    snprintf(menu_footer, sizeof(menu_footer), "%s   %s", ui_str(S_KEY_NAV), ui_str(S_KEY_OPEN));
    footer(menu_footer);
}

static void section_row(const char *title)
{
    char buf[128];
    buf[0] = '\0';
    ui_append_colored(buf, sizeof(buf), title, COL_TITLE);
    fixed_row(false, buf);
}

static void aligned_row(bool selected, const char *left, UiColor lcol, const char *right, UiColor rcol)
{
    char row[512], spaces[80];
    row[0] = '\0';
    int pad = 76 - (int)visible_length(left) - (int)visible_length(right);
    if (pad < 2) pad = 2;
    if (pad >= (int)sizeof(spaces)) pad = (int)sizeof(spaces) - 1;
    memset(spaces, ' ', (size_t)pad);
    spaces[pad] = '\0';

    ui_append_colored(row, sizeof(row), left, lcol);
    ui_append_colored(row, sizeof(row), spaces, COL_LABEL);
    ui_append_colored(row, sizeof(row), right, rcol);
    fixed_row(selected, row);
}

static void kv_row(const char *key, const char *val, UiColor vcol)
{
    char left[128];
    snprintf(left, sizeof(left), "  %s", key);
    aligned_row(false, left, COL_LABEL, val, vcol);
}

static void draw_status(void)
{
    header(ui_str(S_SCREEN_STATUS));
    if (app.client.state != ClientOnline) {
        wrapped_text("Live status is unavailable while the settings service is offline.", "  ", 2);
        if (app.client.state == ClientMismatch)
            wrapped_text("The app and service are incompatible. Update both together.", "  ", 2);
        footer(T("B back", "B \255\240\247\240\244", "B volver"));
        return;
    }
    DockPerfStatus s;
    DockPerfLogInfo log;
    const bool ok = client_status(&app.client, &s);
    client_log_info(&app.client, &log);
    if (!ok) {
        fixed_row(false, "Could not read the current status. Return and try again.");
        footer(T("B back", "B \255\240\247\240\244", "B volver"));
        return;
    }
    char game_label[GAME_NAME_SIZE] = "No game";
    const int pill_game = find_game(s.build_id);
    if (pill_game >= 0)
        games_label(&app.games[pill_game], game_label, sizeof(game_label));
    char pill[512];
    pill[0] = '\0';
    ui_append_colored(pill, sizeof(pill), "  Boost: ", COL_LABEL);
    ui_append_colored(pill, sizeof(pill),
                      s.flags & DockPerfStatus_Holding ? "ON" : "Paused",
                      s.flags & DockPerfStatus_Holding ? COL_GOOD : COL_WARN);
    ui_append_colored(pill, sizeof(pill), "      Temp: ", COL_LABEL);
    char temp_text[64];
    snprintf(temp_text, sizeof(temp_text), "%d C ",
             s.soc_mc == INT32_MIN ? 0 : s.soc_mc / 1000);
    ui_append_colored(pill, sizeof(pill), temp_text, COL_LABEL);
    const char *temp_state = s.soc_mc == INT32_MIN ? "Unknown" :
                             s.soc_mc / 1000 >= s.soc_limit_mc / 1000 ? "Too hot" :
                             s.soc_mc / 1000 >= s.soc_limit_mc / 1000 - 10 ? "Warm" : "Safe";
    UiColor temp_role = s.soc_mc == INT32_MIN ? COL_LABEL :
                        s.soc_mc / 1000 >= s.soc_limit_mc / 1000 ? COL_BAD :
                        s.soc_mc / 1000 >= s.soc_limit_mc / 1000 - 10 ? COL_WARN : COL_GOOD;
    ui_append_colored(pill, sizeof(pill), temp_state, temp_role);
    ui_append_colored(pill, sizeof(pill), "      Game: ", COL_LABEL);
    ui_append_colored(pill, sizeof(pill), game_label, COL_TITLE);
    fixed_row(false, pill);

    fixed_row(false, "");
    section_row("// SYSTEM & SPOOFING");

    kv_row("Power",
           s.flags & DockPerfStatus_Plugged ? "Plugged in" : "On battery",
           s.flags & DockPerfStatus_Plugged ? COL_GOOD : COL_WARN);

    if (s.soc_mc != INT32_MIN) {
        char t_buf[64];
        snprintf(t_buf, sizeof(t_buf), "%.1f C / %.1f C limit (%s)",
                 s.soc_mc / 1000.0f, s.soc_limit_mc / 1000.0f, temp_state);
        kv_row("Temperature", t_buf, temp_role);
    } else {
        kv_row("Temperature", "Unknown", COL_LABEL);
    }

    {
        LiveTelemetry t;
        telemetry_read(&t);
        if (t.has_pcb || t.has_skin) {
            char st_buf[64];
            snprintf(st_buf, sizeof(st_buf), "PCB: %.1f C   Skin: %.1f C",
                     t.has_pcb ? (double)t.pcb_c : 0.0,
                     t.has_skin ? (double)t.skin_c : 0.0);
            kv_row("PCB / Skin", st_buf, COL_LABEL);
        }
        if (t.has_fan || t.has_battery) {
            char fb_buf[64];
            snprintf(fb_buf, sizeof(fb_buf), "%s: %.0f%%   %s: %u%%",
                     T("Fan", "\212\343\253\245\340", "Vent."), t.has_fan ? (double)t.fan_pct : 0.0,
                     T("Bat", "\201\240\342.", "Bat."), (unsigned)(t.has_battery ? t.battery_pct : 0));
            kv_row(T("Fan / Battery", "\212\343\253\245\340 / \201\240\342\240\340\245\357", "Vent. / Bater\355a"), fb_buf, COL_TITLE);
        }
    }

    kv_row("Boost",
           s.flags & DockPerfStatus_Holding ? "ON" : "Paused",
           s.flags & DockPerfStatus_Holding ? COL_GOOD : COL_WARN);

        const bool hold_active = (s.flags & DockPerfStatus_Holding) != 0;
    kv_row("Docked mode spoof",
           (s.flags & DockPerfStatus_Module) ? "Active" :
           hold_active ? "Off (enable in Game support)" : "Paused (menu open)",
           (s.flags & DockPerfStatus_Module) ? COL_GOOD : COL_BAD);

    fixed_row(false, "");
        section_row("// FOREGROUND GAME");


    char id[33], pid[24], cpu[24], gpu[24], mem[24];
    short_id(s.build_id, DOCKPERF_BUILD_ID_SIZE, id, sizeof(id));
    snprintf(pid, sizeof(pid), "%016llX", (unsigned long long)s.program_id);
    const int game = find_game(s.build_id);
    char label[GAME_NAME_SIZE] = "Name unavailable";
    if (game >= 0)
        games_label(&app.games[game], label, sizeof(label));

    kv_row("Title", label, COL_TITLE);
    kv_row("Program ID", pid, COL_LABEL);
    kv_row("Build ID", id, COL_LABEL);
    kv_row("Preset",
           s.mode == DockPerfMode_Docked ? "Default -> Docked" :
           s.mode == DockPerfMode_HandheldPlus ? "Default -> Handheld+" :
           s.mode == DockPerfMode_System ? "Default -> system" : "Default -> Handheld",
           s.mode == DockPerfMode_System ? COL_WARN : COL_LABEL);
    kv_row("Game sees",
           !hold_active ? "Handheld (system reset)" :
           s.mode == DockPerfMode_HandheldPlus ? "Handheld, Boosted" : "Docked, Boosted",
           hold_active ? COL_GOOD : COL_BAD);

    fixed_row(false, "");
        section_row("// CLOCKS");

    clock_actual(s.cpu_hz, hold_active, cpu, sizeof(cpu));
    clock_actual(s.gpu_hz, hold_active, gpu, sizeof(gpu));
    clock_actual(s.mem_hz, hold_active, mem, sizeof(mem));
    DockPerfProfile requested;
    requested_clocks(&s, &requested);
    char cpu_req[24], gpu_req[24], mem_req[24];
    rates_format(requested.cpu_hz, cpu_req, sizeof(cpu_req));
    rates_format(requested.gpu_hz, gpu_req, sizeof(gpu_req));
    rates_format(requested.mem_hz, mem_req, sizeof(mem_req));

        section_row("  Domain             Now                   Target                Result");

    const struct { const char *domain; const char *now; const char *target; unsigned now_hz; unsigned target_hz; } clock_rows[] = {
        { "CPU", cpu, cpu_req, s.cpu_hz, requested.cpu_hz },
        { "GPU", gpu, gpu_req, s.gpu_hz, requested.gpu_hz },
        { "Memory", mem, mem_req, s.mem_hz, requested.mem_hz },
    };
    for (unsigned i = 0; i < 3; i++) {
        const char *result = i == 0 ? (hold_active ? "ON" : "Normal") :
                             clock_status(hold_active, clock_rows[i].now_hz, clock_rows[i].target_hz);
        const bool is_locked = strcmp(result, "ON") == 0 || strcmp(result, ui_str(S_CLOCK_ON)) == 0;
        UiColor now_role = is_locked ? COL_GOOD :
                           strcmp(result, "Paused") == 0 ? COL_WARN :
                           strcmp(result, "Reset by system") == 0 ? COL_BAD : COL_LABEL;
        char c_row[256], col1[32], col2[32], col3[32];
        c_row[0] = '\0';
        snprintf(col1, sizeof(col1), "  %-19s", clock_rows[i].domain);
        snprintf(col2, sizeof(col2), "%-22s", clock_rows[i].now);
        snprintf(col3, sizeof(col3), "%-22s", clock_rows[i].target);
        ui_append_colored(c_row, sizeof(c_row), col1, COL_LABEL);
        ui_append_colored(c_row, sizeof(c_row), col2, now_role);
        ui_append_colored(c_row, sizeof(c_row), col3, COL_LABEL);
        ui_append_colored(c_row, sizeof(c_row), result, now_role);
        fixed_row(false, c_row);
    }

    fixed_row(false, "");
        char msg[256];
    msg[0] = '\0';
    ui_append_colored(msg, sizeof(msg),
                      hold_active ? "  [ BOOST ACTIVE ] Custom clocks are applied and locked." :
                                    "  [ BOOST PAUSED ] Menu is open - boost resumes when you return.",
                      hold_active ? COL_GOOD : COL_WARN);
    fixed_row(false, msg);
    if (s.flags & DockPerfStatus_Hot) {
        msg[0] = '\0';
        ui_append_colored(msg, sizeof(msg),
                          "  [ ! ] Temperature safety cutoff active. Clocks released.", COL_WARN);
        fixed_row(false, msg);
    }

    fixed_row(false, "");
    fixed_rowf(false, "  %s; %u lines lost",
               log.enabled ? ui_str(S_LOG_ON) : ui_str(S_LOG_OFF), (unsigned)log.lost);
    footer(T("B back   (status refreshes every second)", "B \255\240\247\240\244   (\256\241\255\256\242\253\357\245\342\341\357 \252\240\246\244\343\356 \341\245\252\343\255\244\343)", "B volver   (se actualiza cada segundo)"));
}
static int game_groups(GameEntry *grouped);

static void draw_games(void)

{
    header(ui_str(S_SCREEN_GAMES));
    if (!app.game_count) {
        wrapped_text("No games yet. A game appears here after its first launch.", "  ", 2);
        footer(T("B back", "B \255\240\247\240\244", "B volver"));
        return;
    }
    GameEntry grouped[GAMES_MAX];
    int grouped_count = game_groups(grouped);
    const int rows_for_groups = screen_rows - 3 - 2 - 1;
    const int visible = rows_for_groups / 4 > 0 ? rows_for_groups / 4 : 1;
    if (app.game_row < app.game_top)
        app.game_top = app.game_row;
    if (app.game_row >= app.game_top + visible)
                app.game_top = app.game_row - visible + 1;
    for (int i = app.game_top; i < grouped_count && i < app.game_top + visible; i++) {
        const GameEntry *entry = &grouped[i];
        char label[256];
        if (entry->extra_builds) {
            if (entry->extra_builds == 1)
                snprintf(label, sizeof(label), "%s %s", entry->title, ui_str(S_GAMES_BUILD_ONE));
            else {
                snprintf(label, sizeof(label), "%s ", entry->title);
                const size_t tlen = strlen(label);
                snprintf(label + tlen, sizeof(label) - tlen, ui_str(S_GAMES_BUILD_MANY), entry->extra_builds);
            }
        } else
            snprintf(label, sizeof(label), "%s", entry->title);
        char title_row[256];
        title_row[0] = '\0';
        ui_append_colored(title_row, sizeof(title_row), label,
                          app.game_row == i ? COL_HIGHLIGHT : COL_LABEL);
        fixed_row(false, title_row);
        if (app.game_row == i) {
            fixed_rowf(false, "  Program ID : %016llX", (unsigned long long)entry->program_id);
            char id[33];
            hex(entry->build_id, DOCKPERF_BUILD_ID_SIZE, id);
            id[32] = '\0';
            fixed_rowf(false, "  Build ID   : %s", id);
        } else {
            fixed_rowf(false, "  Program ID : %04llX...%04llX",
                       (unsigned long long)(entry->program_id >> 48),
                       (unsigned long long)(entry->program_id & 0xffff));
            char id[33];
            short_id(entry->build_id, DOCKPERF_BUILD_ID_SIZE, id, sizeof(id));
            fixed_rowf(false, "  Build ID   : %s", id);
        }
        const char *module = entry->module_allowed ? ui_str(S_APPROVED_YES) : ui_str(S_APPROVED_NO);
        char preset_row[256];
        preset_row[0] = '\0';
        ui_append_colored(preset_row, sizeof(preset_row), "  ", COL_LABEL);
        ui_append_colored(preset_row, sizeof(preset_row), ui_str(S_GAME_PRESET), COL_LABEL);
        ui_append_colored(preset_row, sizeof(preset_row), " : ", COL_ACCENT);
        ui_append_colored(preset_row, sizeof(preset_row), ui_str(S_GAME_PRESET_DEFAULT), COL_NEUTRAL);
        ui_append_colored(preset_row, sizeof(preset_row), "          ", COL_NEUTRAL);
        ui_append_colored(preset_row, sizeof(preset_row), ui_str(S_SUPPORT_LABEL), COL_LABEL);
        ui_append_colored(preset_row, sizeof(preset_row), ": ", COL_LABEL);
        ui_append_colored(preset_row, sizeof(preset_row), module,
                          entry->module_allowed ? COL_GOOD : COL_BAD);
        fixed_row(false, preset_row);
    }
    if (app.kaihen_ini_readable) {
        unsigned allowed = 0;
        for (int i = 0; i < grouped_count; i++)
            allowed += grouped[i].module_allowed;
        fixed_rowf(false, ui_str(S_GAMES_TOTAL_FMT), grouped_count, allowed,
                   (unsigned)grouped_count - allowed);
        char counter[64];
        snprintf(counter, sizeof(counter), T("%u / %d enabled", "%u / %d \242\252\253.", "%u / %d act."), allowed, grouped_count);
        char right[96];
        const unsigned len = (unsigned)strlen(counter);
        const unsigned columns = COLUMNS < 80 ? (unsigned)COLUMNS : 80;
        const unsigned spaces = columns > len ? columns - len : 0;
        snprintf(right, sizeof(right), "%*s%s", (int)spaces, "", counter);
        fixed_row(false, right);
    } else {
        fixed_rowf(false, "Total: %d groups (%u builds); module permission state unknown",
                   grouped_count, app.game_count);
    }
    footer(T("Up/Down move   A edit   B back", "\202\242\245\340\345/\202\255\250\247  A \250\247\254\245\255\250\342\354  B \255\240\247\240\244", "Arriba/Abajo  A editar  B volver"));
}

static int game_groups(GameEntry *grouped)
{
    int count = 0;
    for (unsigned i = 0; i < app.game_count; i++) {
        grouped[count].program_id = app.games[i].program_id;
        memcpy(grouped[count].build_id, app.games[i].build_id, DOCKPERF_BUILD_ID_SIZE);
        grouped[count].module_allowed =
            app.kaihen_ini_readable && kaihen_ini_attaches(app.kaihen_ini, app.games[i].program_id);
        grouped[count].extra_builds = 0;
        games_label(&app.games[i], grouped[count].title, sizeof(grouped[count].title));
        count++;
    }
    return ui_group_games(grouped, count);
}

static bool delete_seen_build(const uint8_t *build_id)
{
    char target_hex[DOCKPERF_BUILD_ID_SIZE * 2 + 1], section[80];
    hex(build_id, DOCKPERF_BUILD_ID_SIZE, target_hex);
    snprintf(section, sizeof(section), "[build.%s]", target_hex);

    char *ini = read_text(SEEN_PATH);
    if (!ini)
        return false;
    char *out = malloc(strlen(ini) + 1);
    if (!out) {
        free(ini);
        return false;
    }

    size_t used = 0;
    bool skip = false;
    for (const char *p = ini; *p; ) {
        const char *eol = strchr(p, '\n');
        const size_t line_len = eol ? (size_t)(eol - p + 1) : strlen(p);
        if (p[0] == '[') {
            char hdr[80];
            size_t n = line_len < sizeof(hdr) - 1 ? line_len : sizeof(hdr) - 1;
            memcpy(hdr, p, n);
            while (n > 0 && (hdr[n - 1] == '\n' || hdr[n - 1] == '\r' || hdr[n - 1] == ' '))
                n--;
            hdr[n] = '\0';
            skip = strcasecmp(hdr, section) == 0;
        }
        if (!skip) {
            memcpy(out + used, p, line_len);
            used += line_len;
        }
        p += line_len;
    }
    out[used] = '\0';

    const bool ok = write_text(SEEN_PATH, out);
    free(out);
    free(ini);
    if (ok) {
        DockPerfKey key = { .kind = DockPerfKey_Build };
        memcpy(key.key, build_id, DOCKPERF_BUILD_ID_SIZE);
        client_delete_profile(&app.client, &key);
        reload();
    }
    return ok;
}

static void draw_builds(void)
{
    char title[GAME_NAME_SIZE];
    snprintf(title, sizeof(title), "Game builds");
    for (unsigned i = 0; i < app.game_count; i++) {
        if (app.games[i].program_id == app.game_program_id) {
            games_label(&app.games[i], title, sizeof(title));
            break;
        }
    }
    header(title);
    fixed_rowf(false, "Program ID: %016llX", (unsigned long long)app.game_program_id);
    int count = 0;
    for (unsigned i = 0; i < app.game_count; i++)
        count += app.games[i].program_id == app.game_program_id;
    const int visible = ROWS > 6 ? ROWS - 6 : 1;
    if (app.build_row < app.build_top)
        app.build_top = app.build_row;
    if (app.build_row >= app.build_top + visible)
        app.build_top = app.build_row - visible + 1;
    int row = 0;
    for (unsigned i = 0; i < app.game_count; i++) {
        if (app.games[i].program_id != app.game_program_id)
            continue;
        char id[33], label[96];
        short_id(app.games[i].build_id, DOCKPERF_BUILD_ID_SIZE, id, sizeof(id));
        snprintf(label, sizeof(label), T("Build ID: %s (%u launches)", "Build ID: %s (\247\240\257\343\341\252\256\242: %u)", "Build ID: %s (%u inicios)"), id, app.games[i].launches);
        if (row >= app.build_top && row < app.build_top + visible)
            fixed_row(app.build_row == row, label);
        row++;
    }
    fixed_rowf(false, T("Showing %d-%d of %d builds", "\217\256\252\240\247\240\255\256 %d-%d \250\247 %d \241\250\253\244\256\242", "Mostrando %d-%d de %d versiones"),
               count ? app.build_top + 1 : 0,
               count < app.build_top + visible ? count : app.build_top + visible, count);
        footer(T("Up/Down move   A edit   X delete   B back", "\202\242\245\340\345/\202\255\250\247  A \250\247\254\245\255\250\342\354  X \343\244\240\253\250\342\354  B \255\240\247\240\244", "Arriba/Abajo  A editar  X borrar  B volver"));
}

static void draw_editor(void)
{
    Editor *e = &app.editor;
    char title[96];
    if (e->is_default)
        snprintf(title, sizeof(title), "%s", ui_str(S_SCREEN_SETTINGS));
    else {
        char label[GAME_NAME_SIZE];
        games_label(&app.games[e->game], label, sizeof(label));
        snprintf(title, sizeof(title), "%s", label);
    }
    header(title);
    char warning[256];
    warning[0] = '\0';
    ui_append_colored(warning, sizeof(warning), "[ ! ] ", COL_WARN);
    ui_append_colored(warning, sizeof(warning), ui_str(S_SETTINGS_WARN), COL_WARN);
    fixed_row(false, warning);
    printf("\n");
    const char *const names[FieldCount] = {
        T("Mode", "\220\245\246\250\254", "Modo"), T("Notifications", "\223\242\245\244\256\254\253\245\255\250\357", "Notificaciones"), "CPU", "GPU", "RAM",
    };
    int row = 0;
    for (int f = 0; f < FieldCount; f++) {
        char value[48];
        if (e->value[f] < 0) {
            char inherited[24];
            field_text(f, profile_field(&app.defaults, f), inherited, sizeof(inherited));
            snprintf(value, sizeof(value), T("default (%s)", "\343\254\256\253\347. (%s)", "defecto (%s)"), inherited);
        } else {
            field_text(f, e->value[f], value, sizeof(value));
        }
        const bool is_exp_mode = f == FieldMode &&
                                 (e->value[f] == DockPerfMode_HandheldPlus || e->value[f] == DockPerfMode_DockedPlus);
        const bool is_exp_hz = f >= FieldCpu && e->value[f] > 0 &&
                               rates_is_experimental_hz(f - FieldCpu, (uint32_t)e->value[f]);
        const bool is_warn = is_exp_mode || is_exp_hz;
        if (is_warn) {
            const size_t len = strlen(value);
            if (len + 7 < sizeof(value))
                snprintf(value + len, sizeof(value) - len, " [EXP]");
        }
        char setting_row[512];
        setting_row[0] = '\0';
        ui_append_colored(setting_row, sizeof(setting_row), " ", COL_LABEL);
        char name_col[32];
        snprintf(name_col, sizeof(name_col), "%-18s", names[f]);
        ui_append_colored(setting_row, sizeof(setting_row), name_col, is_exp_mode ? COL_WARN : COL_LABEL);
        ui_append_colored(setting_row, sizeof(setting_row), "< ", COL_ACCENT);
        ui_append_colored(setting_row, sizeof(setting_row), value, is_warn ? COL_WARN : COL_TITLE);
        ui_append_colored(setting_row, sizeof(setting_row), " >", COL_ACCENT);
        fixed_row(e->row == row, setting_row);
        if (is_exp_mode) {
            char mwarn[256];
            mwarn[0] = '\0';
            ui_append_colored(mwarn, sizeof(mwarn), "  [ ! ] ", COL_WARN);
            ui_append_colored(mwarn, sizeof(mwarn),
                              T("Power guard OFF! On battery CPU may drop to /2.", "\207\240\351\250\342\240 \257\250\342\240\255\250\357 \202\233\212\213! \215\240 \241\240\342\240\340\245\245 CPU \254\256\246\245\342 \244\245\253\250\342\354\341\357 /2.", "Sin protecci\363n! En bater\355a la CPU puede bajar /2."),
                              COL_WARN);
            fixed_row(false, mwarn);
        }
        const char *description = ui_str(f == FieldMode ? S_DESC_MODE :
                                         f == FieldNotify ? S_DESC_NOTIFY :
                                         f == FieldCpu ? S_DESC_CPU :
                                         f == FieldGpu ? S_DESC_GPU : S_DESC_RAM);
        char desc[256];
        desc[0] = '\0';
        ui_append_colored(desc, sizeof(desc), "                    ", COL_NEUTRAL);
        char description_short[64];
        if (strlen(description) > 50)
            snprintf(description_short, sizeof(description_short), "%.47s...", description);
        else
            snprintf(description_short, sizeof(description_short), "%s", description);
        ui_append_colored(desc, sizeof(desc), description_short, COL_NEUTRAL);
        fixed_row(false, desc);
        row++;
    }
    {
        const bool exp_on = rates_get_experimental();
        char setting_row[512];
        setting_row[0] = '\0';
        ui_append_colored(setting_row, sizeof(setting_row), " ", COL_LABEL);
        char name_col[32];
        snprintf(name_col, sizeof(name_col), "%-18s", T("Exp. clocks", "\215\245\341\342\240\255\244. \347\240\341\342\256\342\353", "Frec. experim."));
        ui_append_colored(setting_row, sizeof(setting_row), name_col, exp_on ? COL_WARN : COL_LABEL);
        ui_append_colored(setting_row, sizeof(setting_row), "< ", COL_ACCENT);
        ui_append_colored(setting_row, sizeof(setting_row),
                          exp_on ? T("ON (EXPERIM.!)", "\202\212\213 (\235\212\221\217\205\220.!)", "S\315 (EXPERIM.!)")
                                 : T("OFF (4 safe)", "\202\233\212\213 (4 \241\240\247\256\242.)", "NO (4 seguras)"),
                          exp_on ? COL_WARN : COL_TITLE);
        ui_append_colored(setting_row, sizeof(setting_row), " >", COL_ACCENT);
        fixed_row(e->row == row, setting_row);
        if (exp_on) {
            char warn1[256], warn2[256];
            warn1[0] = warn2[0] = '\0';
            ui_append_colored(warn1, sizeof(warn1), "  [ ! ] ", COL_WARN);
            ui_append_colored(warn1, sizeof(warn1),
                              T("Extra clocks are UNTESTED & highly experimental!", "\235\342\250 \347\240\341\342\256\342\353 \215\205 \217\220\216\202\205\220\205\215\233 \250 \256\347\245\255\354 \355\252\341\257\245\340\250\254\245\255\342\240\253\354\255\353!", "Estas frecuencias NO est\341n probadas (muy experim.)!"),
                              COL_WARN);
            fixed_row(false, warn1);
            ui_append_colored(warn2, sizeof(warn2), "        ", COL_WARN);
            ui_append_colored(warn2, sizeof(warn2),
                              T("Risk of crash, freeze, overheating or throttling.", "\220\250\341\252 \242\353\253\245\342\240, \247\240\242\250\341\240\255\250\357, \257\245\340\245\243\340\245\242\240 \250\253\250 \342\340\256\342\342\253\250\255\243\240.", "Riesgo de fallo, cuelgue, calor o throttling."),
                              COL_WARN);
            fixed_row(false, warn2);
        } else {
            char desc[256];
            desc[0] = '\0';
            ui_append_colored(desc, sizeof(desc), "                    ", COL_NEUTRAL);
            ui_append_colored(desc, sizeof(desc),
                              T("4 baseline values; ON unlocks ALL (beta)", "4 \241\240\247\256\242\353\245; \202\212\213 \256\342\252\340\256\245\342 \202\221\205 (\241\355\342\240)", "4 seguras; S\315 desbloquea TODAS (beta)"),
                              COL_NEUTRAL);
            fixed_row(false, desc);
        }
        row++;
    }
    if (e->is_default) {
        char setting_row[512];
        setting_row[0] = '\0';
        ui_append_colored(setting_row, sizeof(setting_row), " ", COL_LABEL);
        char name_col[32];
        snprintf(name_col, sizeof(name_col), "%-18s", ui_str(S_SETTING_ACTIVITY_LOG));
        ui_append_colored(setting_row, sizeof(setting_row), name_col, COL_LABEL);
        ui_append_colored(setting_row, sizeof(setting_row), "< ", COL_ACCENT);
        ui_append_colored(setting_row, sizeof(setting_row),
                          e->activity_log ? ui_str(S_VALUE_ON) : ui_str(S_VALUE_OFF), COL_TITLE);
        ui_append_colored(setting_row, sizeof(setting_row), " >", COL_ACCENT);
        fixed_row(e->row == row, setting_row);
        char desc[256];
        desc[0] = '\0';
        ui_append_colored(desc, sizeof(desc), "                    ", COL_NEUTRAL);
        char description_short[64];
        const char *description = ui_str(S_DESC_ACTIVITY_LOG);
        if (strlen(description) > 50)
            snprintf(description_short, sizeof(description_short), "%.47s...", description);
        else
            snprintf(description_short, sizeof(description_short), "%s", description);
        ui_append_colored(desc, sizeof(desc), description_short, COL_NEUTRAL);
        fixed_row(false, desc);
        row++;
    }
    if (!e->is_default) {
        char field_line[96];
        if (e->whitelist < 0)
            snprintf(field_line, sizeof(field_line), "%s", T("Module access unavailable", "\204\256\341\342\343\257 \252 \254\256\244\343\253\356 \255\245\244\256\341\342\343\257\245\255", "Acceso al m\363dulo no disponible"));
        else
            snprintf(field_line, sizeof(field_line), T("Module access %s", "\204\256\341\342\343\257 \252 \254\256\244\343\253\356: %s", "Acceso al m\363dulo: %s"),
                     e->whitelist ? ui_str(S_APPROVED_YES) : ui_str(S_APPROVED_NO));
        fixed_row(e->row == row, field_line);
        row++;
    }
    fixed_row(false, "");
    char save[128];
    save[0] = '\0';
    ui_append_colored(save, sizeof(save), T("[ Save Changes ]", "[ \221\256\345\340\240\255\250\342\354 ]", "[ Guardar cambios ]"),
                      e->row == row ? COL_HIGHLIGHT : COL_LABEL);
    fixed_row(false, save);
    row++;
    if (!e->is_default && e->exists) {
        fixed_row(e->row == row, T("[ Remove custom settings ]", "[ \221\241\340\256\341\250\342\354 \255\240\341\342\340\256\251\252\250 ]", "[ Quitar ajustes ]"));
        row++;
    }
    fixed_row(false, "  --------------------------------------------------------------------------");
    const char *const field_help[FieldCount] = {
        T("Docked, handheld or handheld+ profile", "\217\340\256\344\250\253\354: \244\256\252, \257\256\340\342\240\342\250\242 \250\253\250 \257\256\340\342\240\342\250\242+", "Perfil: dock, port\341til o port\341til+"),
        T("Show on-screen toast", "\217\256\252\240\247\353\242\240\342\354 \343\242\245\244\256\254\253\245\255\250\245", "Mostrar aviso en pantalla"),
        T("Target CPU clock (up or down)", "\227\240\341\342\256\342\240 CPU (\242\242\245\340\345 \250 \242\255\250\247)", "Frecuencia CPU (subir o bajar)"),
        T("Target GPU clock (up or down)", "\227\240\341\342\256\342\240 GPU (\242\242\245\340\345 \250 \242\255\250\247)", "Frecuencia GPU (subir o bajar)"),
        T("Target RAM clock (up or down)", "\227\240\341\342\256\342\240 RAM (\242\242\245\340\345 \250 \242\255\250\247)", "Frecuencia RAM (subir o bajar)"),
    };
    char context[256];
    if (e->row < FieldCount)
        snprintf(context, sizeof(context), "%s: %s. %s", T("Selected", "\202\353\241\340\240\255\256", "Elegido"), names[e->row], field_help[e->row]);
    else if (e->row == FieldCount)
        snprintf(context, sizeof(context), "%s",
                 T("WARNING: extra clocks are untested, saved immediately for UI & overlay.", "\202\215\210\214\200\215\210\205: \244\256\257. \347\240\341\342\256\342\353 \255\245 \257\340\256\242\245\340\245\255\353, \341\256\345\340\240\255\357\356\342\341\357 \341\340\240\247\343.", "AVISO: frecuencias extra sin probar, se guardan al instante."));
    else if (e->is_default && e->row == FieldCount + 1)
        snprintf(context, sizeof(context), "%s", ui_str(S_DESC_ACTIVITY_LOG));
    else if (!e->is_default && e->row == FieldCount + 1)
        snprintf(context, sizeof(context), "%s", T("Module access applies after reboot and starting kaiHEN.", "\204\256\341\342\343\257 \252 \254\256\244\343\253\356: \257\256\341\253\245 \257\245\340\245\247\240\243\340\343\247\252\250 \250 kaiHEN.", "Acceso al m\363dulo: tras reiniciar e iniciar kaiHEN."));
    else
        snprintf(context, sizeof(context), "%s", T("Selected: Save Changes.", "\202\353\241\340\240\255\256: \221\256\345\340\240\255\250\342\354.", "Elegido: Guardar cambios."));
    fixed_row(false, context);
    footer(e->dirty ? T("Up/Down move   Left/Right change   A select   B back drops unsaved changes", "\202\242\245\340\345/\202\255\250\247  \202\253\245\242\256/\202\257\340\240\242\256  A \242\353\241\256\340  B \242\353\345\256\244 (\241\245\247 \341\256\345\340\240\255\245\255\250\357)", "Arriba/Abajo  Izq/Der  A elegir  B volver (sin guardar)")
                    : T("Up/Down move   Left/Right change   A select   B back", "\202\242\245\340\345/\202\255\250\247  \202\253\245\242\256/\202\257\340\240\242\256  A \242\353\241\256\340  B \255\240\247\240\244", "Arriba/Abajo  Izq/Der  A elegir  B volver"));
}

#define CANDIDATES_MAX (KAIHEN_INI_MAX_GAMES + GAMES_MAX + INSTALLED_MAX)

static void add_candidate(uint64_t *out, unsigned *count, unsigned max, uint64_t id)
{
    if (id >> 56 != 0x04 || *count >= max)
        return;
    for (unsigned i = 0; i < *count; i++) {
        if (out[i] == id)
            return;
    }
    out[(*count)++] = id;
}

// The program IDs the whitelist rows offer, each once: those kaihen.ini lists, the Switch 2 games
// seen, then the installed Switch 2 games and KaiVesper hosts not played yet.
static unsigned whitelist_candidates(uint64_t *out, unsigned max)
{
    unsigned count = kaihen_ini_attached_games(app.kaihen_ini, out, max);
    for (unsigned g = 0; g < app.game_count; g++)
        add_candidate(out, &count, max, app.games[g].program_id);
    for (unsigned i = 0; i < app.installed_count; i++)
        add_candidate(out, &count, max, app.installed[i].program_id);
    return count;
}

// The games seen under a program ID: the first one's name, and how many more there are.
static void program_label(uint64_t id, char *out, unsigned size)
{
    unsigned found = 0;
    char first[GAME_NAME_SIZE] = "";
    for (unsigned g = 0; g < app.game_count; g++) {
        if (app.games[g].program_id != id)
            continue;
        if (!found++)
            games_label(&app.games[g], first, sizeof(first));
    }
    if (found > 1) {
        snprintf(out, size, "%.40s (+%u variants)", first, found - 1);
        return;
    }
    if (found) {
        snprintf(out, size, "%s", first);
        return;
    }
    for (unsigned i = 0; i < app.installed_count; i++) {
        if (app.installed[i].program_id == id) {
            snprintf(out, size, "%.44s (not played yet)",
                     app.installed[i].name[0] ? app.installed[i].name : "Unknown installed game");
            return;
        }
    }
    snprintf(out, size, "Unknown game (not played yet)");
}

#define MODULE_ACTIONS 2
static void draw_module(void)
{
    header(ui_str(S_SCREEN_SUPPORT));
    fixed_row(false, "");
    section_row("// MODULE & SPOOFING STATUS");

        const char *mod_txt = app.module.state == ModuleCurrent ? "Installed & active" :
                          app.module.state == ModuleMissing ? "Not installed" : "Update available";
    kv_row("DockPerf hook", mod_txt,
           app.module.state == ModuleCurrent ? COL_GOOD :
           app.module.state == ModuleMissing ? COL_BAD : COL_WARN);
    kv_row("Stock kaiHEN backup",
           app.module.backup ? "Saved (restorable)" : "Not saved",
           app.module.backup ? COL_GOOD : COL_BAD);

        const int global = kaihen_ini_global_attach(app.kaihen_ini);
    kv_row(T("Default spoof mode", "\220\245\246\250\254 \257\256\244\254\245\255\353", "Modo de hook"),
           !app.kaihen_ini_readable ? T("Unknown (kaihen.ini unreadable)", "\215\245\250\247\242\245\341\342\255\256 (\256\350\250\241\252\240 kaihen.ini)", "Desconocido (error kaihen.ini)") :
           global ? T("All Switch 2 games", "\202\341\245 \250\243\340\353 Switch 2", "Todos los juegos Switch 2") : T("Whitelist only (per-game)", "\222\256\253\354\252\256 \241\245\253\353\251 \341\257\250\341\256\252", "Solo lista permitida"),
           !app.kaihen_ini_readable ? COL_WARN : COL_GOOD);

    fixed_row(false, "");
    section_row(T("// SETUP ACTIONS", "// \223\221\222\200\215\216\202\212\200", "// CONFIGURACI\323N"));
    fixed_row(app.module_row == 0, T("  Install / update DockPerf hook", "  \223\341\342\240\255\256\242\250\342\354 / \256\241\255\256\242\250\342\354 \345\343\252 DockPerf", "  Instalar / actualizar hook DockPerf"));

    fixed_row(false, "");
    section_row(T("// GAMES USING DOCKED MODE SPOOF", "// \210\203\220\233 \221 \214\216\204\223\213\205\214 DOCKPERF", "// JUEGOS CON HOOK DOCKPERF"));

    static uint64_t ids[CANDIDATES_MAX];
    const unsigned count = whitelist_candidates(ids, CANDIDATES_MAX);
    if (!count) {
        wrapped_text("No eligible Switch 2 games found.", "  ", 2);
        footer("Up/Down move   A select   B back");
        return;
    }
    const int rows_for_hosts = screen_rows - 18;
    const int visible = rows_for_hosts > 0 ? rows_for_hosts : 0;
    const int selected = app.module_row - MODULE_ACTIONS;
    if (visible > 0) {
        if (selected >= 0 && selected < app.module_top) app.module_top = selected;
        if (selected >= app.module_top + visible) app.module_top = selected - visible + 1;
    }
    if (!visible) {
        fixed_row(false, "  Console too short to show game list.");
    } else {
        for (unsigned i = (unsigned)app.module_top; i < count && i < (unsigned)app.module_top + visible; i++) {
            const int on = app.kaihen_ini_readable ? kaihen_ini_game_attach(app.kaihen_ini, ids[i]) : -1;
            char label[128], left[128];
            program_label(ids[i], label, sizeof(label));
            snprintf(left, sizeof(left), "  %s %016llX  %.44s",
                     on == 1 ? "[X]" : "[ ]", (unsigned long long)ids[i], label);
            aligned_row(app.module_row == (int)i + MODULE_ACTIONS,
                        left, on == 1 ? COL_GOOD : COL_LABEL,
                        on == 1 ? "On" : on == 0 ? "Off" : "Unknown",
                        on == 1 ? COL_GOOD : on == 0 ? COL_WARN : COL_BAD);
        }
    }
    fixed_row(false, "");
    fixed_rowf(false, "  Showing %d-%u of %u   (Reboot Switch to apply changes)",
               app.module_top + 1,
               (unsigned)app.module_top + visible < count ? (unsigned)app.module_top + visible : count,
               count);
    footer(T("Up/Down move   A toggle on/off   B back", "\202\242\245\340\345/\202\255\250\247  A \242\252\253/\242\353\252\253  B \255\240\247\240\244", "Arriba/Abajo  A alternar  B volver"));
}

static int log_line_rows(const char *line)
{
    const int width = COLUMNS > 3 ? COLUMNS - 3 : 1;
    const int length = (int)strlen(line);
    return length ? (length + width - 1) / width : 1;
}

static int log_total_rows(void)
{
    int rows = 0;
    for (unsigned i = 0; i < app.log_count; i++)
        rows += log_line_rows(app.log_lines[i]);
    return rows;
}

static void clear_log_lines(void)
{
    for (unsigned i = 0; i < app.log_count; i++)
        free(app.log_lines[i]);
    app.log_count = 0;
}

static bool append_log_line(const char *line, size_t length)
{
    while (length && line[length - 1] == '\r')
        length--;
    char *copy = malloc(length + 1);
    if (!copy)
        return false;
    memcpy(copy, line, length);
    copy[length] = '\0';
    if (app.log_count == 256) {
        free(app.log_lines[0]);
        memmove(app.log_lines, app.log_lines + 1, sizeof(app.log_lines[0]) * 255);
        app.log_count--;
    }
    app.log_lines[app.log_count++] = copy;
    return true;
}

static void load_log(void)
{
    clear_log_lines();
    FILE *file = fopen(LOG_PATH, "rb");
    if (!file) {
        if (errno != ENOENT)
            say("Could not open the log (error code %d).", errno);
        return;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        say("Could not seek to the end of the log.");
        return;
    }
    const long size = ftell(file);
    if (size < 0) {
        fclose(file);
        say("Could not read the log size.");
        return;
    }
    const long start = size > 64 * 1024 ? size - 64 * 1024 : 0;
    if (fseek(file, start, SEEK_SET) != 0) {
        fclose(file);
        say("Could not read the log.");
        return;
    }
    long offset = start;
    if (start > 0) {
        int c;
        while (offset < size && (c = fgetc(file)) != EOF) {
            offset++;
            if (c == '\n')
                break;
        }
    }
    size_t capacity = 128, length = 0;
    char *line = malloc(capacity);
    if (!line) {
        fclose(file);
        say("Not enough memory to load the log.");
        return;
    }
    bool ok = true;
    while (offset < size) {
        const int c = fgetc(file);
        if (c == EOF) {
            ok = false;
            break;
        }
        offset++;
        if (c == '\n') {
            if (!append_log_line(line, length)) {
                ok = false;
                break;
            }
            length = 0;
            continue;
        }
        if (length + 1 >= capacity) {
            const size_t next_capacity = capacity * 2;
            char *next = realloc(line, next_capacity);
            if (!next) {
                ok = false;
                break;
            }
            line = next;
            capacity = next_capacity;
        }
        line[length++] = c == '\t' ? ' ' : (c >= 0x20 && c < 0x7f ? (char)c : '?');
    }
    if (ok && length && !append_log_line(line, length))
        ok = false;
    free(line);
    fclose(file);
    if (!ok) {
        clear_log_lines();
        say("Could not load the complete log (not enough memory or a read error).");
        return;
    }
    const int visible = ROWS > 5 ? ROWS - 5 : 1;
    app.log_top = app.log_count > (unsigned)visible ? app.log_count - (unsigned)visible : 0;
}

static void compact_log_line(const char *line, char *out, unsigned size)
{
    unsigned t_ms = 0;
    const char *t = strstr(line, "t_ms=");
    if (t)
        t_ms = (unsigned)strtoull(t + 5, NULL, 10);
    const unsigned seconds = (t_ms / 1000u) % 86400u;
    const unsigned hh = seconds / 3600u, mm = (seconds / 60u) % 60u, ss = seconds % 60u;
    char message[256] = "";
    if (strstr(line, "[WARN] GPU overridden"))
        snprintf(message, sizeof(message), "System reset GPU -> 561 MHz");
    else if (strstr(line, "hold_event=start"))
        snprintf(message, sizeof(message), "Game start");
    else if (strstr(line, "gpu_apply_observed_hz=")) {
        uint32_t gpu = 0;
        const char *gpu_field = strstr(line, "gpu_apply_observed_hz=");
        if (gpu_field)
            gpu = (uint32_t)strtoull(gpu_field + strlen("gpu_apply_observed_hz="), NULL, 10);
        snprintf(message, sizeof(message), "Boost ON    GPU %u MHz",
                 gpu ? gpu / 1000000u : 0u);
    } else if (strstr(line, " temp_c=")) {
        int temp = 0;
        const char *temp_field = strstr(line, "temp_c=");
        if (temp_field)
            temp = (int)strtol(temp_field + 7, NULL, 10);
        snprintf(message, sizeof(message), "Temp %d C", temp);
    } else {
        snprintf(message, sizeof(message), "%.120s", line);
    }
    snprintf(out, size, "%02u:%02u:%02u  %s", hh, mm, ss, message);
}

static void draw_log(void)
{
    header(ui_str(S_SCREEN_LOG));
    const int visible = ROWS > 5 ? ROWS - 5 : 1;
    if (!app.log_count)
        wrapped_text("No log is available yet.", "  ", 2);
    char position[64];
    snprintf(position, sizeof(position), ui_str(S_LOG_ROW_FMT),
             app.log_top + 1, log_total_rows() > 0 ? log_total_rows() : 1);
    fixed_row(false, position);
    int row = 0;
    int skipped = 0;
    for (unsigned i = 0; i < app.log_count && row < visible; i++) {
        const char *line = app.log_lines[i];
        if (skipped++ < app.log_top)
            continue;
        char compact[256];
        compact_log_line(line, compact, sizeof(compact));
        char log_row[512];
        log_row[0] = '\0';
        ui_append_colored(log_row, sizeof(log_row), " ", COL_LABEL);
        char timestamp[16];
        snprintf(timestamp, sizeof(timestamp), "%.8s", compact);
        ui_append_colored(log_row, sizeof(log_row), timestamp, COL_NEUTRAL);
        ui_append_colored(log_row, sizeof(log_row), "  ", COL_LABEL);
        const char *message = compact + 10;
        UiColor message_role = strstr(message, "System reset") ? COL_BAD :
                               strstr(message, "Boost ON") || strstr(message, "GPU ") ? COL_GOOD :
                               strstr(message, "Game start") ? COL_TITLE :
                               strstr(message, "Temp") ? COL_LABEL : COL_LABEL;
        ui_append_colored(log_row, sizeof(log_row), message, message_role);
        fixed_row(false, log_row);
        row++;
    }
    char log_footer[128];
    snprintf(log_footer, sizeof(log_footer), "%s   %s   %s",
             ui_str(S_KEY_NAV), ui_str(S_KEY_CLEAR), ui_str(S_KEY_BACK));
    footer(log_footer);
}


static const char *fan_mode_label(uint8_t mode)
{
    switch (mode) {
        case FanMode_Auto:     return T("Auto (stock)", "\200\242\342\256 (\341\342\256\252)", "Auto (stock)");
        case FanMode_Quiet:    return T("Quiet", "\222\250\345\250\251", "Silencioso");
        case FanMode_Balanced: return T("Balanced", "\201\240\253\240\255\341", "Equilibrado");
        case FanMode_Loud:     return T("Loud / Max", "\203\340\256\254\252\250\251", "Fuerte");
        case FanMode_Fixed:    return T("Fixed %", "\224\250\252\341 %", "Fijo %");
        case FanMode_Custom:   return T("Custom curve", "\221\242\256\357 \252\340\250\242\240\357", "Curva propia");
        default:               return "?";
    }
}

static void draw_fan(void)
{
    header(T("Fan control", "\202\245\255\342\250\253\357\342\256\340", "Ventilador"));
    LiveTelemetry t;
    telemetry_read(&t);
    char live[160];
    snprintf(live, sizeof(live), "SoC: %.1f C  PCB: %.1f C  Skin: %.1f C  %s: %.0f%%  %s: %u%%",
             t.has_soc ? (double)t.soc_c : 0.0,
             t.has_pcb ? (double)t.pcb_c : 0.0,
             t.has_skin ? (double)t.skin_c : 0.0,
             T("Fan", "\212\343\253\245\340", "Vent."), t.has_fan ? (double)t.fan_pct : 0.0,
             T("Bat", "\201\240\342.", "Bat."), (unsigned)(t.has_battery ? t.battery_pct : 0));
    fixed_row(false, live);
    fixed_row(false, "");

    uint8_t eff[FAN_CURVE_POINTS];
    fan_cfg_effective_curve(&app.fan_cfg, eff);

    // Row 0: Mode
    char rbuf[256];
    rbuf[0] = '\0';
    ui_append_colored(rbuf, sizeof(rbuf), " ", COL_LABEL);
    char ncol[32];
    snprintf(ncol, sizeof(ncol), "%-18s", T("Fan mode", "\220\245\246\250\254 \252\343\253\245\340\240", "Modo vent."));
    ui_append_colored(rbuf, sizeof(rbuf), ncol, COL_LABEL);
    ui_append_colored(rbuf, sizeof(rbuf), "< ", COL_ACCENT);
    ui_append_colored(rbuf, sizeof(rbuf), fan_mode_label(app.fan_cfg.mode), COL_TITLE);
    ui_append_colored(rbuf, sizeof(rbuf), " >", COL_ACCENT);
    fixed_row(app.fan_row == 0, rbuf);

    // Row 1: Fixed %
    rbuf[0] = '\0';
    ui_append_colored(rbuf, sizeof(rbuf), " ", COL_LABEL);
    snprintf(ncol, sizeof(ncol), "%-18s", T("Fixed speed", "\224\250\252\341. \341\252\256\340\256\341\342\354", "Veloc. fija"));
    ui_append_colored(rbuf, sizeof(rbuf), ncol, COL_LABEL);
    ui_append_colored(rbuf, sizeof(rbuf), "< ", COL_ACCENT);
    char vbuf[32];
    snprintf(vbuf, sizeof(vbuf), "%u%%", (unsigned)app.fan_cfg.fixed_pct);
    ui_append_colored(rbuf, sizeof(rbuf), vbuf, app.fan_cfg.mode == FanMode_Fixed ? COL_TITLE : COL_NEUTRAL);
    ui_append_colored(rbuf, sizeof(rbuf), " >", COL_ACCENT);
    fixed_row(app.fan_row == 1, rbuf);

    fixed_row(false, "");
    section_row(T("// CURVE POINTS (custom = editable)", "// \222\216\227\212\210 \212\220\210\202\216\211 (\341\242\256\357 = \254\256\246\255\256 \254\245\255\357\342\354)", "// PUNTOS DE CURVA (propia = editable)"));
    // Rows 2..6: 40, 50, 60, 70, 75 C
    for (int i = 0; i < FAN_CURVE_POINTS; i++) {
        rbuf[0] = '\0';
        ui_append_colored(rbuf, sizeof(rbuf), " ", COL_LABEL);
        char tlabel[32];
        snprintf(tlabel, sizeof(tlabel), "%d C", fan_curve_temps_c[i]);
        snprintf(ncol, sizeof(ncol), "%-18s", tlabel);
        ui_append_colored(rbuf, sizeof(rbuf), ncol, COL_LABEL);
        ui_append_colored(rbuf, sizeof(rbuf), "< ", COL_ACCENT);
        snprintf(vbuf, sizeof(vbuf), "%u%%", (unsigned)eff[i]);
        ui_append_colored(rbuf, sizeof(rbuf), vbuf, app.fan_cfg.mode == FanMode_Custom ? COL_TITLE : COL_NEUTRAL);
        ui_append_colored(rbuf, sizeof(rbuf), " >", COL_ACCENT);
        fixed_row(app.fan_row == 2 + i, rbuf);
    }

    fixed_row(false, "");
    // Row 7: Save
    char save[128];
    save[0] = '\0';
    ui_append_colored(save, sizeof(save), T("[ Save Changes ]", "[ \221\256\345\340\240\255\250\342\354 ]", "[ Guardar cambios ]"),
                      app.fan_row == 7 ? COL_HIGHLIGHT : COL_LABEL);
    fixed_row(false, save);
    fixed_row(false, "");
    char warn[160];
    warn[0] = '\0';
    ui_append_colored(warn, sizeof(warn), "  [ ! ] ", COL_WARN);
    ui_append_colored(warn, sizeof(warn),
                      T("Safety: >=75 C forces >=85%, >=80 C forces 100%.", "\207\240\351\250\342\240: >=75 C -> >=85%, >=80 C -> 100% \242\341\245\243\244\240.", "Protecci\363n: >=75 C -> >=85%, >=80 C -> 100%."),
                      COL_WARN);
    fixed_row(false, warn);
    footer(app.fan_dirty
        ? T("Up/Down move   Left/Right change   A save   B back (unsaved)", "\202\242\245\340\345/\202\255\250\247  \202\253\245\242\256/\202\257\340\240\242\256  A \341\256\345\340\240\255\250\342\354  B \242\353\345\256\244", "Arriba/Abajo  Izq/Der  A guardar  B volver")
        : T("Up/Down move   Left/Right change   A save   B back", "\202\242\245\340\345/\202\255\250\247  \202\253\245\242\256/\202\257\340\240\242\256  A \341\256\345\340\240\255\250\342\354  B \255\240\247\240\244", "Arriba/Abajo  Izq/Der  A guardar  B volver"));
}

static void fan_input(u64 down)
{
    const int rows = 8; // 0: mode, 1: fixed, 2..6: curve pts, 7: save
    if (down & HidNpadButton_AnyUp)
        app.fan_row = (app.fan_row + rows - 1) % rows;
    if (down & HidNpadButton_AnyDown)
        app.fan_row = (app.fan_row + 1) % rows;
    const int step = down & HidNpadButton_AnyRight ? 1 : down & HidNpadButton_AnyLeft ? -1 : 0;
    if (step) {
        if (app.fan_row == 0) {
            app.fan_cfg.mode = (uint8_t)((app.fan_cfg.mode + step + FanMode_Count) % FanMode_Count);
            app.fan_dirty = true;
        } else if (app.fan_row == 1) {
            int v = (int)app.fan_cfg.fixed_pct + step * 5;
            if (v < FAN_MIN_PCT) v = FAN_MIN_PCT;
            if (v > FAN_MAX_PCT) v = FAN_MAX_PCT;
            app.fan_cfg.fixed_pct = (uint8_t)v;
            app.fan_cfg.mode = FanMode_Fixed;
            app.fan_dirty = true;
        } else if (app.fan_row >= 2 && app.fan_row <= 6) {
            const int idx = app.fan_row - 2;
            if (app.fan_cfg.mode != FanMode_Custom) {
                uint8_t eff[FAN_CURVE_POINTS];
                fan_cfg_effective_curve(&app.fan_cfg, eff);
                memcpy(app.fan_cfg.custom_pct, eff, sizeof(eff));
                app.fan_cfg.mode = FanMode_Custom;
            }
            int v = (int)app.fan_cfg.custom_pct[idx] + step * 5;
            if (v < FAN_MIN_PCT) v = FAN_MIN_PCT;
            if (v > FAN_MAX_PCT) v = FAN_MAX_PCT;
            app.fan_cfg.custom_pct[idx] = (uint8_t)v;
            app.fan_dirty = true;
        }
    }
    if ((down & HidNpadButton_A) && app.fan_row == 7) {
        if (fan_cfg_save(DOCKPERF_FAN_PATH, &app.fan_cfg)) {
            app.fan_dirty = false;
            say("%s", T("Saved fan settings.", "\215\240\341\342\340\256\251\252\250 \252\343\253\245\340\240 \341\256\345\340\240\255\245\255\353.", "Ajustes guardados."));
        } else {
            say("%s", T("Could not save dockperf-fan.cfg.", "\216\350\250\241\252\240 \341\256\345\340\240\255\245\255\250\357 dockperf-fan.cfg.", "Error al guardar."));
        }
    }
    if (down & HidNpadButton_B)
        app.screen = ScreenMenu;
}

static void draw(void)
{
    ui_selfcheck_rows = 0;
    ui_selfcheck_max_len = 0;
    ui_selfcheck_overlaps = 0;
    switch (app.screen) {
        case ScreenMenu: draw_menu(); break;
        case ScreenStatus: draw_status(); break;
        case ScreenGames: draw_games(); break;
        case ScreenBuilds: draw_builds(); break;
        case ScreenEditor: draw_editor(); break;
        case ScreenFan: draw_fan(); break;
        case ScreenModule: draw_module(); break;
        case ScreenLog: draw_log(); break;
    }
    if (app.global.diag) {
        fprintf(stderr, "[UI][SELFCHECK] rows=%d max_len=%d overlaps=%d\n",
                ui_selfcheck_rows, ui_selfcheck_max_len, ui_selfcheck_overlaps);
        assert(ui_selfcheck_max_len <= 78);
        assert(ui_selfcheck_overlaps == 0);
    }
    // The key line ends without a newline: flush it, or it waits in stdout's buffer.
    fflush(stdout);
    consoleUpdate(NULL);
}

//----------------------------------------------------------------------------- the editor

static void open_editor(int game)
{
    Editor *e = &app.editor;
    memset(e, 0, sizeof(*e));
    app.editor_return_screen = app.screen;
    e->game = game;
    e->is_default = game < 0;
    e->whitelist = -1;
    DockPerfProfile profile;
    if (e->is_default) {
        e->key = (DockPerfKey){ .kind = DockPerfKey_Default };
        profile = app.defaults;
        e->activity_log = app.global.log_file;
        for (int f = 0; f < FieldCount; f++)
            e->value[f] = profile_field(&profile, f);
    } else {
        const Game *g = &app.games[game];
        e->key = build_key(g);
        e->exists = client_get_profile(&app.client, &e->key, &profile);
        for (int f = 0; f < FieldCount; f++)
            e->value[f] = e->exists && (profile.set_mask & field_bit[f]) ? profile_field(&profile, f) : -1;
        if (g->program_id >> 56 == 0x04 && app.kaihen_ini_readable)
            e->whitelist = kaihen_ini_game_attach(app.kaihen_ini, g->program_id) == 1;
    }
    e->whitelist_saved = e->whitelist;
    app.screen = ScreenEditor;
}

static int editor_rows(const Editor *e)
{
    return FieldCount + 3 + (!e->is_default && e->exists ? 1 : 0);
}

// Cycles a field through its values: "from [default]" first for an exception, then the modes,
// off/on, or the offered rates. A value not on the list (set by hand in the file) moves to the
// first or the last.
static void change_field(Editor *e, int field, int step)
{
    int64_t options[RATES_MAX + 4];
    int count = 0;
    if (!e->is_default)
        options[count++] = -1;
    if (field == FieldMode) {
        options[count++] = DockPerfMode_System;
        options[count++] = DockPerfMode_Docked;
        options[count++] = DockPerfMode_Handheld;
        options[count++] = DockPerfMode_HandheldPlus;
        options[count++] = DockPerfMode_DockedPlus;
    } else if (field == FieldNotify) {
        options[count++] = 0;
        options[count++] = 1;
    } else {
        DockPerfClockRange range;
        client_clock_range(&app.client, field - FieldCpu, &range);
        uint32_t offered[RATES_MAX];
        const unsigned rates = rates_offered(field - FieldCpu, &range, offered);
        for (unsigned i = 0; i < rates; i++)
            options[count++] = offered[i];
    }
    int index = -1;
    for (int i = 0; i < count; i++) {
        if (options[i] == e->value[field])
            index = i;
    }
    if (index < 0)
        index = step > 0 ? count - 1 : 0;
    e->value[field] = options[((index + step) % count + count) % count];
    e->dirty = true;
}

static bool save_whitelist(const Editor *e)
{
    if (!app.kaihen_ini_readable)
        return false;
    const Game *game = &app.games[e->game];
    char *next = kaihen_ini_set_game_attach(app.kaihen_ini, game->program_id, e->whitelist == 1);
    if (!next || !write_text(KAIHEN_INI_PATH, next)) {
        free(next);
        return false;
    }
    free(app.kaihen_ini);
    app.kaihen_ini = next;
    return true;
}

static void save_editor(void)
{
    Editor *e = &app.editor;
    if (!client_writable(&app.client)) {
        say("Read only: update the app and backend together.");
        return;
    }
    DockPerfProfile profile = { .key = e->key };
    for (int f = 0; f < FieldCount; f++) {
        if (e->value[f] < 0)
            continue;
        profile.set_mask |= field_bit[f];
        switch (f) {
            case FieldMode: profile.mode = (uint8_t)e->value[f]; break;
            case FieldNotify: profile.notify = (uint8_t)e->value[f]; break;
            case FieldCpu: profile.cpu_hz = (uint32_t)e->value[f]; break;
            case FieldGpu: profile.gpu_hz = (uint32_t)e->value[f]; break;
            case FieldMem: profile.mem_hz = (uint32_t)e->value[f]; break;
        }
    }
    Result rc = 0;
    if (!e->is_default && !profile.set_mask)
        rc = e->exists ? client_delete_profile(&app.client, &e->key) : 0;
    else
        rc = client_set_profile(&app.client, &profile);
    if (R_FAILED(rc)) {
        say("Could not save settings (error code 0x%08X).", (unsigned)rc);
        return;
    }
    if (e->is_default) {
        DockPerfGlobal global = app.global;
        global.log_file = (uint8_t)e->activity_log;
        Result global_rc = client_set_global(&app.client, &global);
        if (R_FAILED(global_rc)) {
            say("Could not save Activity log (error code 0x%08X).", (unsigned)global_rc);
            return;
        }
        app.global = global;
    }
    const bool whitelist_changed = !e->is_default && e->whitelist >= 0 && e->whitelist != e->whitelist_saved;
    const bool whitelist_ok = !whitelist_changed || save_whitelist(e);
    if (whitelist_changed && whitelist_ok)
        e->whitelist_saved = e->whitelist;
    if (e->is_default)
        client_get_profile(&app.client, &e->key, &app.defaults);
    else
        e->exists = profile.set_mask != 0;
    e->dirty = !whitelist_ok;
    if (!whitelist_ok)
        say("Settings saved, but the game permission list could not be updated. Check kaihen.ini.bak before retrying.");
    else if (whitelist_changed)
        say("Saved. Settings apply at the game's next launch; kaihen.ini after a reboot and Kaihen run.");
    else
        say("Saved. Settings apply at the game's next launch.");
    if (e->row >= editor_rows(e))
        e->row = editor_rows(e) - 1;
}

static void remove_exception(void)
{
    Editor *e = &app.editor;
    const Result rc = client_delete_profile(&app.client, &e->key);
    if (R_FAILED(rc)) {
        say("Could not remove the custom settings (error code 0x%08X).", (unsigned)rc);
        return;
    }
    for (int f = 0; f < FieldCount; f++)
        e->value[f] = -1;
    e->exists = false;
    e->dirty = false;
    e->row = 0;
    say("Removed: the game uses the default settings from its next launch.");
}

static void toggle_experimental_clocks(void)
{
    const bool next = !rates_get_experimental();
    rates_set_experimental(next);
    if (!rates_save_experimental(DOCKPERF_EXP_PATH, next)) {
        say("%s", T("Warning: could not save dockperf-exp.cfg.", "\215\245 \343\244\240\253\256\341\354 \341\256\345\340\240\255\250\342\354 dockperf-exp.cfg.", "No se pudo guardar dockperf-exp.cfg."));
    } else if (next) {
        say("%s", T("WARNING: experimental clocks ON (untested, watch temps!).", "\202\215\210\214\200\215\210\205: \255\245\341\342\240\255\244. \347\240\341\342\256\342\353 \202\212\213 (\255\245 \257\340\256\242\245\340\245\255\256!).", "AVISO: frecuencias experimentales ACTIVADAS (sin probar)."));
    } else {
        say("%s", T("Experimental clocks OFF (4 baseline values only).", "\215\245\341\342\240\255\244. \347\240\341\342\256\342\353 \202\233\212\213 (\342\256\253\354\252\256 4 \241\240\247\256\242\353\345 \247\255\240\347\245\255\250\357).", "Frecuencias experim. DESACTIVADAS (4 seguras)."));
    }
}

static void editor_input(u64 down)
{
    Editor *e = &app.editor;
    const int rows = editor_rows(e);
    const int exp_row = FieldCount;
    const int activity_row = e->is_default ? FieldCount + 1 : -1;
    const int whitelist_row = e->is_default ? -1 : FieldCount + 1;
    const int save_row = FieldCount + 2;
    if (down & HidNpadButton_AnyUp)
        e->row = (e->row + rows - 1) % rows;
    if (down & HidNpadButton_AnyDown)
        e->row = (e->row + 1) % rows;
    const int step = down & HidNpadButton_R ? 10 : down & HidNpadButton_L ? -10 :
                     down & HidNpadButton_AnyRight ? 1 : down & HidNpadButton_AnyLeft ? -1 : 0;
    if (step && e->row < FieldCount)
        change_field(e, e->row, step);
    if (step && e->row == exp_row)
        toggle_experimental_clocks();
    if (step && e->row == activity_row) {
        e->activity_log = !e->activity_log;
        e->dirty = true;
    }
    if (step && e->row == whitelist_row && e->whitelist >= 0) {
        e->whitelist = !e->whitelist;
        e->dirty = true;
    }
    if (down & HidNpadButton_A) {
        if (e->row == save_row)
            save_editor();
        else if (e->row == save_row + 1)
            remove_exception();
        else if (e->row < FieldCount)
            change_field(e, e->row, 1);
        else if (e->row == exp_row)
            toggle_experimental_clocks();
        else if (e->row == activity_row) {
            e->activity_log = !e->activity_log;
            e->dirty = true;
        }
        else if (e->row == whitelist_row && e->whitelist >= 0) {
            e->whitelist = !e->whitelist;
            e->dirty = true;
        }
    }
    if (down & HidNpadButton_B)
        app.screen = e->is_default ? ScreenMenu : app.editor_return_screen;
}

//----------------------------------------------------------------------------- input

static void module_input(u64 down)
{
    static uint64_t ids[CANDIDATES_MAX];
    const unsigned count = whitelist_candidates(ids, CANDIDATES_MAX);
    const int rows = MODULE_ACTIONS + (int)count;
    if (app.module_row >= rows)
        app.module_row = rows - 1;
    if (down & HidNpadButton_AnyUp)
        app.module_row = (app.module_row + rows - 1) % rows;
    if (down & HidNpadButton_AnyDown)
        app.module_row = (app.module_row + 1) % rows;
    if ((down & HidNpadButton_A) && app.module_row >= MODULE_ACTIONS) {
        if (!app.kaihen_ini_readable) {
            say("kaihen.ini could not be read; no whitelist change was made.");
            return;
        }
        const uint64_t id = ids[app.module_row - MODULE_ACTIONS];
        const bool attach = kaihen_ini_game_attach(app.kaihen_ini, id) != 1;
        char *next = kaihen_ini_set_game_attach(app.kaihen_ini, id, attach);
        if (next && write_text(KAIHEN_INI_PATH, next)) {
            free(app.kaihen_ini);
            app.kaihen_ini = next;
            say("%s %016llX. Reboot and run Kaihen to apply.", attach ? "Added" : "Removed",
                (unsigned long long)id);
        } else {
            free(next);
            say("Could not update the game permission list. Check kaihen.ini.bak before retrying.");
        }
        return;
    }
    if (down & HidNpadButton_A) {
        const char *error = "";
        bool ok;
        if (app.module_row == 0)
            ok = module_install(MODULE_DIR, dockperf_module_start,
                                (size_t)(dockperf_module_end - dockperf_module_start), &error);
        else
            ok = module_restore(MODULE_DIR, &error);
        if (ok)
            say(app.module_row == 0 ? "Installed. Start the game again to load it."
                                    : "Restored kaiHEN's module.");
        else
            say("Failed: %s", error);
        module_inspect(MODULE_DIR, dockperf_module_start + 0x40, &app.module);
    }
    if (down & HidNpadButton_B)
        app.screen = ScreenMenu;
}

static void input(u64 down)
{
    if (down)
        app.message[0] = '\0';
    switch (app.screen) {
        case ScreenMenu:
            if (down & HidNpadButton_AnyUp)
                app.menu_row = (app.menu_row + 6) % 7;
            if (down & HidNpadButton_AnyDown)
                app.menu_row = (app.menu_row + 1) % 7;
            if (down & HidNpadButton_A) {
                if (app.menu_row == 6) {
                    ovl_toggle();
                } else {
                    static const Screen targets[] = { ScreenStatus, ScreenGames, ScreenEditor, ScreenFan, ScreenModule, ScreenLog };
                    if (targets[app.menu_row] == ScreenEditor)
                        open_editor(-1);
                    else if (targets[app.menu_row] == ScreenFan) {
                        fan_cfg_load(DOCKPERF_FAN_PATH, &app.fan_cfg);
                        app.fan_dirty = false;
                        app.fan_row = 0;
                        app.screen = ScreenFan;
                    } else
                        app.screen = targets[app.menu_row];
                    if (app.screen == ScreenLog)
                        load_log();
                }
            }
            break;
        case ScreenStatus:
            if (down & HidNpadButton_B)
                app.screen = ScreenMenu;
            break;
        case ScreenGames:
            {
                GameEntry grouped[GAMES_MAX];
                const int count = game_groups(grouped);
                if (count && (down & HidNpadButton_AnyUp))
                    app.game_row = (app.game_row + count - 1) % count;
                if (count && (down & HidNpadButton_AnyDown))
                    app.game_row = (app.game_row + 1) % count;
                if (count && (down & HidNpadButton_A)) {
                    const uint64_t id = grouped[app.game_row].program_id;
                    int builds = 0, first = -1;
                    for (unsigned i = 0; i < app.game_count; i++) {
                        if (app.games[i].program_id == id) {
                            if (first < 0)
                                first = (int)i;
                            builds++;
                        }
                    }
                    if (builds > 1) {
                        app.game_program_id = id;
                        app.build_row = app.build_top = 0;
                        app.screen = ScreenBuilds;
                    } else if (first >= 0) {
                        open_editor(first);
                    }
                }
            }
            if (down & HidNpadButton_B)
                app.screen = ScreenMenu;
            break;
        case ScreenBuilds: {
            int count = 0;
            for (unsigned i = 0; i < app.game_count; i++)
                count += app.games[i].program_id == app.game_program_id;
            if (count && (down & HidNpadButton_AnyUp))
                app.build_row = (app.build_row + count - 1) % count;
            if (count && (down & HidNpadButton_AnyDown))
                app.build_row = (app.build_row + 1) % count;
                   if (count && (down & (HidNpadButton_A | HidNpadButton_X))) {
           int row = 0;
           for (unsigned i = 0; i < app.game_count; i++) {
               if (app.games[i].program_id != app.game_program_id || row++ != app.build_row)
                   continue;
               if (down & HidNpadButton_A) {
                   open_editor((int)i);
               } else if (delete_seen_build(app.games[i].build_id)) {
                   say("Removed old build.");
                   if (--count <= 1) {
                       app.game_row = 0;
                       app.screen = ScreenGames;
                   } else if (app.build_row >= count) {
                       app.build_row = count - 1;
                   }
               } else {
                   say("Could not remove build.");
               }
               break;
           }
       }

            if (down & HidNpadButton_B)
                app.screen = ScreenGames;
            break;
        }
        case ScreenEditor: editor_input(down); break;
        case ScreenFan: fan_input(down); break;
        case ScreenModule: module_input(down); break;
        case ScreenLog: {
            const int visible = ROWS - 5;
            const int bottom = app.log_count > (unsigned)visible ?
                               (int)app.log_count - visible : 0;
            if ((down & HidNpadButton_AnyUp) && app.log_top > 0)
                app.log_top = app.log_top > 10 ? app.log_top - 10 : 0;
            if ((down & HidNpadButton_AnyDown) && app.log_top < bottom)
                app.log_top = app.log_top + 10 < bottom ? app.log_top + 10 : bottom;
            if (down & HidNpadButton_X) {
                FILE *file = fopen(LOG_PATH, "wb");
                if (file) {
                    fclose(file);
                    clear_log_lines();
                    app.log_top = 0;
                    say("Log cleared.");
                } else {
                    say("Could not clear the log.");
                }
                load_log();
            }
            if (down & HidNpadButton_B)
                app.screen = ScreenMenu;
            break;
        }
    }
}

int main(void)
{
    ui_console = consoleInit(NULL);
#if DOCKPERF_LANG != 0
    if (ui_console) consoleSetFont(ui_console, &dockperf_custom_font);
#endif
    if (ui_console && ui_console->windowWidth >= 40 && ui_console->windowHeight >= 20) {
        screen_columns = ui_console->windowWidth;
        screen_rows = ui_console->windowHeight;
    }
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    rates_load_experimental(DOCKPERF_EXP_PATH);
    fan_cfg_load(DOCKPERF_FAN_PATH, &app.fan_cfg);
    telemetry_open();
    client_open(&app.client);
    app.ovl_running = ovl_is_running();
    reload();
    draw();
    u64 last_refresh = armGetSystemTick();
    while (appletMainLoop()) {
        padUpdate(&pad);
        const u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus)
            break;
        input(down);
        const u64 now = armGetSystemTick();
        const u64 interval = (app.screen == ScreenStatus || app.screen == ScreenFan) ? armGetSystemTickFreq() :
                             5 * armGetSystemTickFreq();
        const bool refresh = now - last_refresh >= interval;
        if (down || refresh) {
            if (refresh)
                last_refresh = now;
            draw();
        }
        svcSleepThread(16 * 1000000LL);
    }
    client_close(&app.client);
    telemetry_close();
    free(app.kaihen_ini);
    clear_log_lines();
    consoleExit(NULL);
    return 0;
}
