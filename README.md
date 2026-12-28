# kaiDockPerf (Custom Fork v1.0.3.6 / v1.0.3.7-beta — EN / RU / ES)

**Неофициальный форк** плагина [bokalmaga/kaiDockPerf](https://github.com/bokalmaga/kaiDockPerf) для **Nintendo Switch 2 (`kaiHEN`)**.

> **Версии форка:**
> - **`v1.0.3.1`** — первая правка (добавлен 4-й слот частоты в `dockperf-ui.nro`).
> - **`v1.0.3.6` (Latest Stable)** — основной релиз: **3 языка (`EN/RU/ES`)**, умная защита питания, режимы `портатив+ [EXP]` / `док+ [EXP]`, 4 базовых / 10 экспериментальных шагов частот, **управление вентилятором** (6 режимов + 5-точечная кривая `40/50/60/70/75 °C` с защитой от перегрева), **живая телеметрия** и **прозрачный `Мини-HUD (поверх игры)`** в **Ultrahand Overlay**.
> - **`v1.0.3.7-beta` (Pre-release)** — всё из `v1.0.3.6` **+** в режиме **«Нестанд. частоты»** открываются **все аппаратные шаги частот** (`CPU 115.2–1702.4 МГц` с шагом `12.8`, `GPU 306–1389.75 МГц` с шагом `12.75`, `RAM 204–3750 МГц`) + быстрый шаг `L / R` (±10) в редакторе.

> [!CAUTION]
> **Используйте на свой страх и риск.** Неофициальное ПО для `kaiHEN`. Возможны вылеты, зависания, нагрев или потеря несохранённого прогресса. **Всегда делайте бэкап сохранений и `sd:/kaihen/`.** Не используйте онлайн.

---

## Проверенная совместимость (`kaiHEN` и загрузчик)

> [!IMPORTANT]
> **Работа проверена ТОЛЬКО на следующей связке (Nintendo Switch 2, прошивка `23.0.1`):**
> - **`kaiHEN`:** [`SeanHeuc/kaihen 20261219.1`](https://github.com/SeanHeuc/kaihen) *(с новой структурой папок `sd:/kaihen/plugins/dockperf/`)*
> - **Загрузчик:** [`SeanHeuc/Civ-Autoloader v1.6.1-beta`](https://github.com/SeanHeuc/Civ-Autoloader) *(`Civ-Autoloader-S2.nro`, `3 314 444` Б, SHA-256 `98AC941E538E35DC…`)*

### Почему НЕ работает на старом / стандартном `kaiHEN` и `CivSwitchFS-kaiHEN`

При установке внутриигрового хука из меню **«Поддержка игр»** приложение заменяет файл `sd:/kaihen/bin/attach/subsdk` (`1 203` Б → `7 860` Б, оригинал сохраняется в `subsdk.kaihen`).

Старый загрузчик **`s8n/CivSwitchFS-kaiHEN v6`** (и стандартные сборки с жёстким манифестом размеров `SD_MANIFEST`) проверяют точный размер `subsdk` (`1 203` Б) и **перестают запускать `kaiHEN`** с ошибкой:

```text
KH: FAILED at stage 'sd-verify': KH: required SD files failed verification: attach(size)
```

*(Чтобы вернуть запуск на старом загрузчике, нужно восстановить `subsdk.kaihen` → `subsdk`, либо перейти на `SeanHeuc/kaihen 20261219.1` + `Civ-Autoloader v1.6.1-beta`. Версия `Civ-Autoloader v1.7.0-beta` на тестовой консоли не прошла `candidate readback did not confirm the alias`.)*

---

## Все 5 режимов работы — за что отвечает каждый

| Режим | Что видит игра | Умная защита питания (`charger=1 enough=1` или док) | Пометка | Когда использовать |
| --- | --- | --- | --- | --- |
| **`система`** (`system`) | Системный | Плагин выключен, частоты не трогает | — | Обычная игра без вмешательства |
| **`док`** (`docked`) | **Док** (`CONSOLE`, `BOOST`) | **ВКЛ** — держит профиль **только на мощной зарядке или в доке** | — | Основной безопасный режим для доковой картинки и частот |
| **`портатив`** (`handheld`) | **Портатив** (`HANDHELD`, `NORMAL`) | **ВКЛ** — держит профиль **только на мощной зарядке или в доке** | — | Безопасная настройка частот в портативном качестве |
| **`портатив+`** (`handheld+`) | **Системный портатив** (`HANDHELD`, `NORMAL`) | **ВЫКЛ** — защита снята, работает и **на батарее / слабом USB** | жёлтый **`[EXP]`** | Эксперименты без подмены в док (напр. тесты андерклока CPU от батареи) |
| **`док+`** (`docked+`) | **Док** (`CONSOLE`, `BOOST`) | **ВЫКЛ** — защита снята, работает и **на батарее / слабом USB** | жёлтый **`[EXP]`** | Эксперименты с доковым режимом без зарядки |

### Зачем нужна «умная защита питания» и какие бывают проблемы

- **Главная аппаратная особенность Switch 2 (`23.0.1`):** если консоль работает **от батареи (`charger=0`) или слабой зарядки / USB ПК (`enough=0`)**, и при этом запрашиваются доковые частоты (`GPU > 561 МГц`, `RAM > 2133 МГц`) или `APM_MODE_BOOST`, **сама система аппаратно делит реальную частоту CPU ровно пополам (`÷2`)**!
  - Например: в настройках выбрано `512 МГц` → реально CPU работает на **`256 МГц`**; выбрано `716.8 МГц` → реально **`358 МГц`**.
  - При этом регистр `clkrst` всё равно показывает `512`/`716.8`, а реальный замер в `nx2-flow` видит половинную частоту.
- **Что отключают `портатив+ [EXP]` и `док+ [EXP]`:** только **проверку питания (`plugged || real_docked`)**. Температурная защита (`75 °C` пауза / `65 °C` возврат) и проверка фокуса игры остаются включёнными.
- **Возможные проблемы в `[EXP]` режимах и на нестандартных частотах:**
  - Деление CPU `÷2` и заметная просадка FPS на батарее / слабом кабеле.
  - Повышенный нагрев, быстрый разряд батареи, троттлинг.
  - Вылет или зависание игры на непроверенных промежуточных частотах (особенно **RAM**).

---

## Переключатель «Нестанд. частоты» (`Exp. clocks`)

Общий флаг хранится в `sdmc:/kaihen/config/dockperf-exp.cfg` (`0` / `1`) и синхронизируется между приложением и оверлеем.

- **ВЫКЛ (по умолчанию)** — строго **4 базовых значения**:
  - CPU: `system (0)`, `998.4 МГц`, `1523.2 МГц`, `1702.4 МГц`
  - GPU: `system (0)`, `561 МГц`, `1007.25 МГц`, `1389.75 МГц`
  - RAM: `system (0)`, `2133 МГц`, `3200 МГц`, `3750 МГц`
- **ВКЛ** — открываются дополнительные шаги (**10** в `v1.0.3.3` stable; **все аппаратные шаги** в `v1.0.3.4-beta`: **126** CPU, **87** GPU, **22** RAM), нестандартные значения помечаются жёлтым **`[EXP]`**.

---

## Примеры использования

- **Игры для Switch 1 (экономия батареи и выше FPS/графика):**
  На Switch 1 играх часто можно спокойно **понижать CPU** (например, `716.8–998.4 МГц` вместо `1100.8–1523.2`) и при этом **повышать GPU и RAM** (до `1007.25 МГц` / `3200–3750 МГц`). Консоль меньше греется и лучше держит стабильный FPS.
  - **Нюанс:** из-за сниженного CPU **загрузки уровней будут идти дольше** (автоматического кратковременного буста CPU на время загрузок в плагине пока нет).
- **Тяжёлые игры Switch 2 на мощной зарядке:**
  Режим **`док`** (с умной защитой) + `CPU: system` или `1523.2`, `GPU: 1007.25`, `RAM: 3200 / 3750`. Пока зарядка мощная (`charger=1 enough=1`) — делитель `÷2` не срабатывает.
- **Тихий / холодный портатив:**
  Режим **`портатив`** (или `портатив+ [EXP]` для тестов от батареи) с пониженными CPU/GPU, без подъёма GPU выше `561` и RAM выше `2133`.

---

## Совместимость с `nx2-flow`

- **Не включайте два регулятора частот одновременно:** для игр под управлением `kaiDockPerf` в `nx2-flow` ставьте **`Docked speeds in handheld: Off` (`handheldboost=off`)** и **`CPU boost: Game's own`**.
- Режим картинки (`Console mode`), `FSR`, лимит FPS и `VRR` в `nx2-flow` можно оставлять как удобно.
- **Билды в меню:** игра, запущенная через `nx2-flow` (LayeredFS), появляется внутри игры-донора как **отдельный `Build ID` в самом верху списка билдов**. Настраивайте профиль именно для нужного `Build ID`.

---

## Установка и обновление (понятно и по шагам)

В каждом релизе лежат **3 отдельных архива — по одному на язык**, чтобы не путаться:

| Архив в Releases | Язык интерфейса |
| --- | --- |
| **`kaiDockPerf-<версия>-RU.zip`** | Русский (`dockperf-ui-ru.nro` + `dockperf-ru.ovl`) |
| **`kaiDockPerf-<версия>-EN.zip`** | English (`dockperf-ui.nro` + `dockperf.ovl`) |
| **`kaiDockPerf-<версия>-ES.zip`** | Español (`dockperf-ui-es.nro` + `dockperf-es.ovl`) |

### Что внутри каждого архива (уже разложено по нужным папкам SD-карты!)
- `kaihen/plugins/dockperf/dockperf.nso` — главный плагин (бэкенд)
- `kaihen/plugins/dockperf/dockperf.nsp` — кэшированный пакет запуска для `SeanHeuc/kaihen`
- `switch/dockperf-ui*.nro` — приложение настройки (запускается из `hbmenu`)
- `switch/.overlays/dockperf*.ovl` — быстрый оверлей поверх игры (Tesla / Ultrahand)
- `module/subsdk` — внутриигровой хук (**вручную копировать не нужно** — приложение ставит его само с бэкапом в разделе **«Поддержка игр»**)

### Как установить (за 30 секунд)
1. Скачайте **ОДИН** архив нужного языка (например, **`-RU.zip`**) из [Releases](https://github.com/Faermaks/kaiDockPerf/releases).
2. **Распакуйте содержимое архива прямо в корень SD-карты** с заменой файлов *(папки `kaihen/` и `switch/` сольются с вашими)*.
   - *Если у вас старый `kaiHEN` (без подпапок плагинов):* положите `dockperf.nso` в `sd:/kaihen/plugins/dockperf.nso`.
3. > [!IMPORTANT]
   > **Критично при обновлении на `SeanHeuc/kaihen`:** убедитесь, что **старый `dockperf.nsp`** в `sd:/kaihen/plugins/dockperf/` **заменён новым** (или удалён)! Иначе `kaiHEN` продолжит грузить старый бэкенд, даже если вы обновили `dockperf.nso`.

### Безопасный старт
1. Сделайте бэкап `sd:/kaihen/` (особенно `kaihen.ini` и `bin/attach/subsdk`).
2. Проверьте в `sd:/kaihen/config/kaihen.ini`:
   ```ini
   [modules]
   attach = 0
   ```
   > [!WARNING]
   > **НИКОГДА не включайте хук (`attach = 1`) для игры, через которую запускаете сам `kaiHEN`** (например, Civilization VII)!
3. Перезагрузите Switch 2 и заново запустите `kaiHEN`.
4. Откройте `dockperf-ui-ru.nro` (или `EN`/`ES`), настройте **Поддержка игр** (белый список) и профиль, нажмите **`[ Сохранить ]`**, закройте кнопкой `+` и запустите игру.

### Откат
Удалите `dockperf.nso`, `dockperf.nsp`, `dockperf-ui*.nro`, `dockperf*.ovl`, верните стоковый `subsdk` и `kaihen.ini` из бэкапа и перезагрузите консоль.

---

## Управление вентилятором и живая телеметрия (`v1.0.3.5-beta+`)

Проверено на реальной Nintendo Switch 2 (`23.0.1`): работают и смена режимов, и своя кривая оборотов. Настройки хранятся в **`sd:/kaihen/config/dockperf-fan.cfg`** и подхватываются бэкендом автоматически (раз в ~2 с).

### Режимы работы кулера

| Режим | Ключ в конфиге | Поведение |
| --- | --- | --- |
| **Авто (сток)** | `auto` | По умолчанию. Штатная кривая Nintendo **не отключается** и не трогается. |
| **Тихий** | `quiet` | Мягкая кривая: `40°C → 20%`, `50°C → 25%`, `60°C → 35%`, `70°C → 55%`, `75°C → 85%` |
| **Баланс** | `balanced` | Сбалансированная: `40°C → 25%`, `50°C → 35%`, `60°C → 50%`, `70°C → 70%`, `75°C → 90%` |
| **Громкий** | `loud` | Агрессивная: `40°C → 40%`, `50°C → 60%`, `60°C → 80%`, `70°C → 95%`, `75°C → 100%` |
| **Фикс %** | `fixed` | Фиксированная скорость **`20–100%`** (с учётом защиты от перегрева ниже) |
| **Своя кривая** | `custom` | Все **5 стандартных точек (`40 / 50 / 60 / 70 / 75 °C`)** задаются вручную в `dockperf-ui*.nro → Вентилятор` с шагом `5%` |

> [!WARNING]
> **Неотключаемая термозащита (fail-safe):** в любом режиме (включая `Тихий`, `Фикс 20%` и `Свою кривую`):
> - минимум скорости — **`20%`**;
> - при **`SoC >= 78 °C`** или **`Skin >= 65 °C`** обороты принудительно поднимаются минимум до **`85%`** (гистерезис `3 °C`: отпускает при `<=75 / <=62 °C`);
> - при **`SoC >= 83 °C`** или **`Skin >= 70 °C`** — принудительно **`100%`** (отпускает при `<=79 / <=66 °C`).
> - В обычном диапазоне скорость меняется плавно (не быстрее `+8%` / `-3%` за секунду).

### Живая телеметрия

Только безопасное чтение системных сенсоров (`ts`, `tc`, `fan`, `psm` — без `pcvInitialize()` и без записи низкоуровневых регистров):
- **`SoC °C`** — температура чипа (`LocationExternal`);
- **`PCB °C`** — температура платы (`LocationInternal`);
- **`Skin °C`** — температура корпуса (`tcGetSkinTemperatureMilliC`);
- **`Кулер %`** — фактическая скорость вращения вентилятора;
- **`Бат. %`** — заряд батареи и статус питания.

Показывается в **`dockperf-ui*.nro`** (разделы **`Статус`** и **`Вентилятор`**, обновление раз в 1 с) и прямо поверх игры в **`dockperf*.ovl`**.

---

## Ultrahand Overlay и `Мини-HUD` (`v1.0.3.6-beta+`)

Чтобы открывать **`dockperf*.ovl`** поверх любой игры, нужны **`nx-ovlloader`** и **`Ultrahand Overlay`** для Switch 2 (`kaiHEN`):
- загрузчик: **`bokalmaga/nx-ovlloader v2.0.4-nx2`** (`nx-ovlloader-ounce.zip`)
- меню оверлеев: **`bokalmaga/Ultrahand-Overlay v2.6.6-nx2`** (`ovlmenu.ovl`)

### Куда класть файлы на SD-карту

```text
sd:/
├── kaihen/
│   └── plugins/
│       └── nx-ovlloader/
│           ├── nx-ovlloader.nso
│           └── toolbox.json   (с "auto_start": false — см. ниже!)
└── switch/
    ├── Ultrahand-Reload/
    │   └── Ultrahand-Reload.nro
    └── .overlays/
        ├── ovlmenu.ovl
        └── dockperf-ru.ovl   (или dockperf.ovl / dockperf-es.ovl)
```

### Управление
- **Открыть Ultrahand:** **`ZL + ZR + Вниз`** *(если не открылся — стандартное Tesla-комбо **`L + Вниз + R-стик`**)* → выбрать **`DockPerf`**.
- **В меню `DockPerf`:** сверху живая карточка (`CPU / GPU / MEM`, `SoC / PCB / Skin`, `Кулер %`, `Бат. %`), ниже — выбор профиля/частот, **`Режим кулера`**, **`Фикс кулера %`**, **`Применить и сохранить`**.
- **Прозрачный `Мини-HUD (поверх игры)`:** пункт внизу меню `DockPerf`.
  - Сворачивается в компактную полупрозрачную карточку в левом верхнем углу экрана (режим, пресет кулера, `CPU / GPU / MEM`, `SoC / PCB / Skin` с жёлтой/красной подсветкой от `70 / 75 °C`, `Кулер %`, `Бат. %`, питание).
  - Возвращает управление в игру (`requestForeground(false)`) — кнопки не перехватываются.
  - **Вернуться обратно в меню оверлея:** зажать **`L + R + Вниз`**.
- **Обновление с `v1.0.3.5-beta` до `v1.0.3.6-beta`:** меняется только `dockperf*.ovl`, поэтому **перезагружать `kaiHEN` не нужно** — достаточно запустить `hbmenu → Ultrahand-Reload`.

> [!TIP]
> **Если с установленным `nx-ovlloader` появляется чёрный экран / зависание на первом `hbmenu` (`R + A`):**
> Проверено на Switch 2 (`23.0.1`): автозапуск `nx-ovlloader` при старте `kaiHEN` конфликтует с первым перехватом `hbmenu`, а без него `hbmenu` открывается идеально с 1-го раза.
>
> **Решение (штатная настройка `SeanHeuc/kaihen`):** положите рядом с `nx-ovlloader.nso` файл `sd:/kaihen/plugins/nx-ovlloader/toolbox.json`:
> ```json
> {
>   "name": "nx-ovlloader",
>   "tid": "420000000007E51A",
>   "requires_reboot": false,
>   "auto_start": false,
>   "version": "2.0.4-nx2"
> }
> ```
> При старте `kaiHEN` плагин не автозапустится, `hbmenu` откроется с 1-го раза, а **Ultrahand** можно включать уже после этого из `hbmenu` (через `Ultrahand-Reload` / `OunceShell`).

> [!NOTE]
> **Про FPS в `Мини-HUD`:** внешний оверлей не имеет доступа к кадровому конвейеру произвольной игры (`nvnQueuePresentTexture`), поэтому показывает всю телеметрию железа без инжекта в процесс игры. Для просмотра FPS/разрешения используйте встроенный оверлей `nx2-flow` (при запуске через *Game loader*, ценой ~13 МБ ОЗУ игры).

---

## Важный нюанс с `nx2-flow`: жёсткая привязка донора (`hbmenu`)

> [!WARNING]
> **Донор привязывается к ПЕРВОЙ игре, через которую вы открыли `hbmenu` после старта `kaiHEN`!**
>
> При запуске игр через `nx2-flow` (`start=loader`) он всегда работает внутри текущего процесса `hbmenu`. На практике на Switch 2 (`23.0.1`) после возврата в HOME **первая открытая игра-хост остаётся в фоне** (`focus=exit` в `dockperf.log`), и переключить донор на другую игру **в рамках одной сессии `kaiHEN` не получается** — все последующие запуски (например, Spyro) продолжают цепляться к первому донору.
>
> **Как делать правильно:**
> 1. **Сразу после запуска `kaiHEN`** первым делом открывайте `hbmenu` (`R + A`) **именно поверх той игры, для которой включён `attach = 1` в `kaihen.ini`** (например, Cyberpunk 2077 `0400DDB020648000`).
> 2. Если случайно открыли `hbmenu` поверх другой игры (без `attach = 1`) — **полностью перезагрузите консоль и `kaiHEN`**, чтобы сбросить привязку донора.
> 3. Для игр в режиме `LayeredFS` дополнительно проверьте `sd:/nx2-flow/<title id>/game.cfg` — там может быть вручную закреплён параметр `donor=<16 hex>`.

---

## Credits & License
- Original plugin: [bokalmaga/kaiDockPerf](https://github.com/bokalmaga/kaiDockPerf)
- Runtime: `kaiHEN` / `SeanHeuc/kaihen`
- License: [LICENSE](LICENSE)

---

# Short English Summary

> **Verified ONLY on:** Switch 2 (`23.0.1`) + **`SeanHeuc/kaihen 20261219.1`** + **`SeanHeuc/Civ-Autoloader v1.6.1-beta`**. Older/stock loaders such as `s8n/CivSwitchFS-kaiHEN v6` enforce a hardcoded `subsdk` size check (`1203` B) and **fail to boot** after installing the DockPerf hook (`7860` B): `KH: required SD files failed verification: attach(size)`.

**Unofficial fork** of [bokalmaga/kaiDockPerf](https://github.com/bokalmaga/kaiDockPerf) for Switch 2 (`kaiHEN`), available in **EN / RU / ES**.

- **5 modes:** `system` (off), `docked` (dock spoof + smart power guard ON), `handheld` (handheld + smart power guard ON), `handheld+ [EXP]` (system handheld, guard OFF), `docked+ [EXP]` (dock spoof, guard OFF).
- **Why smart guard exists:** on Switch 2 (`23.0.1`), requesting docked clocks / `APM_MODE_BOOST` on battery (`charger=0`) or a weak USB charger (`enough=0`) makes the OS **halve real CPU speed (`÷2`)** while `clkrst` still reports the unhalved target. `docked` and `handheld` prevent this; `[EXP]` modes disable the guard with a yellow warning.
- **Experimental clocks toggle (`dockperf-exp.cfg`):** OFF = 4 safe baseline steps; ON = 10 steps (`v1.0.3.6` stable) or **all hardware steps** (`v1.0.3.7-beta`: 126 CPU `115.2–1702.4 MHz` / 87 GPU `306–1389.75 MHz` / 22 RAM `204–3750 MHz`, with `L/R` ±10 fast-step in UI).
- **Switch 1 games tip:** lowering CPU while raising GPU/RAM works nicely for battery/thermals/FPS, though **loading times will be longer** (no automatic load-time CPU boost yet).
- **Quick install:** download the single archive for your language (`-RU.zip`, `-EN.zip`, or `-ES.zip`), **extract straight to the root of your SD card** (replacing any old `dockperf.nsp` in `sd:/kaihen/plugins/dockperf/`), reboot Switch 2, and start `kaiHEN`.
- **Fan curve & modes (`v1.0.3.5-beta+`, hardware verified):** 6 modes (`auto`, `quiet`, `balanced`, `loud`, `fixed`, `custom` 5-point curve at `40/50/60/70/75 °C`) saved in `sd:/kaihen/config/dockperf-fan.cfg`. Mandatory fail-safe: min `20%`, `>=75°C SoC / >=52°C Skin -> >=85%`, `>=80°C / >=55°C -> 100%`. Default is `auto` (stock curve untouched).
- **Live telemetry & Ultrahand Mini-HUD (`v1.0.3.6-beta+`):** read-only `SoC`, `PCB`, `Skin`, `Fan %`, and `Battery %` in both `dockperf-ui*.nro` and `dockperf*.ovl`. Requires `bokalmaga/nx-ovlloader v2.0.4-nx2` + `bokalmaga/Ultrahand-Overlay v2.6.6-nx2`. Open Ultrahand with `ZL + ZR + Down` (or `L + Down + R-stick`), pick **`DockPerf → Mini-HUD (in-game)`**; hold `L + R + Down` to return to menu. Upgrading `v1.0.3.5-beta -> v1.0.3.6-beta` only replaces `dockperf*.ovl` (no `kaiHEN` reboot needed; run `Ultrahand-Reload`). **First-`hbmenu` freeze tip:** if auto-starting `nx-ovlloader` freezes the first `R + A` launch, add `toolbox.json` with `"auto_start": false` in `sd:/kaihen/plugins/nx-ovlloader/` and start it manually after opening `hbmenu`.
- **With `nx2-flow`:** set `handheldboost=off` and `CPU boost: Game's own`. Keep `Console mode`, `FSR`, `FPS limit`, and `VRR` as desired. **Donor note:** after booting `kaiHEN`, open `hbmenu` (`R + A`) **first** over your whitelisted donor title (`attach = 1`, e.g. `0400DDB020648000`); the first host stays bound in background (`focus=exit`) and switching donors mid-session requires rebooting `kaiHEN`.
