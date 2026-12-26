# kaiDockPerf (Custom Fork v1.0.3.2 — EN / RU / ES)

> **Нумерация версий форка:** `v1.0.3.1` — первая правка (добавлен 4-й слот частоты в `dockperf-ui.nro`); `v1.0.3.2` — текущая сборка (3 языка `EN/RU/ES`, переключатель `Нестанд. частоты`, шрифт `2×2` в стиле `libnx`, фикс `Д/д` и `И/и`, обновлённый бэкенд и `dockperf.nsp`).

**Неофициальный форк** плагина [bokalmaga/kaiDockPerf](https://github.com/bokalmaga/kaiDockPerf) для **Nintendo Switch 2 (`kaiHEN`)**.

Позволяет вручную управлять частотами **CPU, GPU и RAM** (как **повышать**, так и **понижать**) и подменять режим консоли (**Док / Портатив / Портатив+**), включая работу в доке, в портативе на батарее и на зарядке. Доступен сразу на **3 языках**: **английский (`EN`)**, **русский (`RU`)** и **испанский (`ES`)**.

> [!CAUTION]
> **Используйте на свой страх и риск.** Это неофициальное ПО для `kaiHEN`. Оно может вызвать вылет игры, потерю несохранённого прогресса или нагрев консоли. **Всегда делайте бэкап сохранений и оригинальных файлов `kaiHEN` перед установкой.** Не используйте онлайн.

---

## Что нового в этом форке

1. **Управление частотами в обоих направлениях (вверх и вниз):**
   - Работает в режимах **`Docked` (Док)**, **`Handheld` (Портатив)** и **`Handheld+` (Портатив+)**.
   - Можно не только разгонять, но и **снижать** частоты (экономия батареи / меньше нагрева).
2. **Переключатель экспериментальных частот (`Exp. clocks` / `Нестанд. частоты` / `Frec. experim.`):**
   - **ВЫКЛ (по умолчанию)** — только **4 базовых безопасных значения**:
     - CPU: `system (0)`, `998.4 МГц`, `1523.2 МГц`, `1702.4 МГц`
     - GPU: `system (0)`, `561 МГц`, `1007.25 МГц`, `1389.75 МГц`
     - RAM: `system (0)`, `2133 МГц`, `3200 МГц`, `3750 МГц`
   - **ВКЛ** — открываются все **10 шагов** на каждый домен (с предупреждением и пометкой **`[EXP]`** на нестандартных частотах). Эти дополнительные частоты **не проверялись на долгую стабильность** и могут вызывать вылеты, зависания или перегрев.
   - Настройка общая для приложения и оверлея, сохраняется в `sdmc:/kaihen/config/dockperf-exp.cfg`.
3. **3 языка интерфейса:** `EN`, `RU` (чёткий шрифт `CP866` в стиле стандартного `libnx`), `ES` (`Latin-1`).
4. **Автоматическая защита от перегрева:** по умолчанию при `75 °C` частоты сбрасываются до системных и возвращаются при остывании до `65 °C`.

---

## Что за какой файл отвечает (куда копировать на SD-карту)

| Файл в архиве | За что отвечает | Куда класть на SD-карту |
| --- | --- | --- |
| `sd/kaihen/plugins/dockperf.nso` | **Главный плагин (бэкенд).** Работает в фоне, держит частоты и следит за температурой. | `sd:/kaihen/plugins/dockperf/dockperf.nso` *(для свежих версий `kaiHEN`, например `20261219.1`)* **или** `sd:/kaihen/plugins/dockperf.nso` *(для старых версий)* |
| `languages/EN/dockperf-ui.nro` | **Приложение-настройщик (EN)** из `hbmenu`. | `sd:/switch/dockperf-ui.nro` |
| `languages/RU/dockperf-ui-ru.nro` | **Приложение-настройщик (RU)** из `hbmenu`. | `sd:/switch/dockperf-ui-ru.nro` |
| `languages/ES/dockperf-ui-es.nro` | **Приложение-настройщик (ES)** из `hbmenu`. | `sd:/switch/dockperf-ui-es.nro` |
| `languages/EN/dockperf.ovl` | **Быстрый оверлей (EN)** прямо поверх игры (Tesla / Ultrahand). | `sd:/switch/.overlays/dockperf.ovl` |
| `languages/RU/dockperf-ru.ovl` | **Быстрый оверлей (RU)** прямо поверх игры. | `sd:/switch/.overlays/dockperf-ru.ovl` |
| `languages/ES/dockperf-es.ovl` | **Быстрый оверлей (ES)** прямо поверх игры. | `sd:/switch/.overlays/dockperf-es.ovl` |
| `module/subsdk` | **Внутриигровой хук** (нужен, чтобы игра видела режим «Док» в портативе). | **Не копируйте вручную**, если не знаете зачем — приложение ставит его само с бэкапом оригинала в разделе **Поддержка игр**. |

> [!TIP]
> Можно скопировать только нужный язык (например, `RU`) **или все три сразу** — они не мешают друг другу, но используют одни и те же настройки и один общий бэкенд `dockperf.nso`.

---

## Как установить и запустить (пошагово)

### Шаг 1. Подготовьте бэкап
Сохраните копию вашей папки `sd:/kaihen/` на ПК (особенно `sd:/kaihen/config/kaihen.ini` и `sd:/kaihen/bin/attach/subsdk`).

### Шаг 2. Скопируйте файлы на SD-карту
1. Положите `dockperf.nso` в `sd:/kaihen/plugins/dockperf/dockperf.nso` *(для актуального `SeanHeuc/kaihen`)*.
   > [!IMPORTANT]
   > **Если в `sd:/kaihen/plugins/dockperf/` уже лежит старый файл `dockperf.nsp` — ОБЯЗАТЕЛЬНО удалите или замените его!** В актуальном `kaiHEN` это кэшированный пакет запуска плагина: если оставить старый `dockperf.nsp`, консоль продолжит грузить **старый бэкенд**, даже когда вы обновили `dockperf.nso`.
2. Скопируйте нужный `dockperf-ui*.nro` в `sd:/switch/`.
3. По желанию скопируйте нужный `dockperf*.ovl` в `sd:/switch/.overlays/`.

### Шаг 3. Проверьте `kaihen.ini` (ВАЖНО!)
Откройте `sd:/kaihen/config/kaihen.ini` и убедитесь, что стоит режим **белого списка**:
```ini
[modules]
attach = 0
```
> [!WARNING]
> **НИКОГДА не включайте хук (`attach = 1`) для игры, через которую запускаете сам `kaiHEN`** (например, Civilization VII)! Иначе `kaiHEN` может перестать загружаться.

### Шаг 4. Перезагрузите консоль и запустите `kaiHEN`
После запуска `kaiHEN` откройте **`hbmenu` → `dockperf-ui`** (или `dockperf-ui-ru` / `dockperf-ui-es`).
Вверху должно быть написано: **`DockPerf 1.0  Подключено`** (зелёным).

### Шаг 5. Настройте частоту и игры
1. Зайдите в **`Поддержка игр` (`Game support`)**:
   - Нажмите **`Установить / обновить хук DockPerf`** — приложение сделает бэкап стокового `subsdk` и поставит хук.
   - Поставьте галочку **`[X]`** **только** на те игры, которым нужна подмена режима «Док».
   - Для применения изменений `kaihen.ini` нужна перезагрузка и повторный запуск `kaiHEN`.
2. Зайдите в **`Настройки по умолчанию`** (для всех игр) или **`Игры`** (для конкретной игры / билда):
   - Выберите **Режим**: `система` (ничего не трогать) / `док` / `портатив` / `портатив+`.
   - Задайте **CPU**, **GPU**, **RAM** (`system` = авто).
   - Если нужны дополнительные (непроверенные!) шаги — переключите **`Нестанд. частоты`**.
   - Нажмите **`[ Сохранить ]`**.
3. Закройте приложение кнопкой **`+`** и запустите игру. Настройки применяются **при старте игры**.

---

## Что означает каждый пункт главного меню

- **`Статус` (`Status`)** — текущие частоты CPU/GPU/RAM, температура SoC, источник питания (зарядка/батарея), активен ли хук и почему частоты удерживаются или на паузе.
- **`Игры` (`Games`)** — список игр и билдов (`Build ID`), которые уже запускались. Здесь можно задать личные частоты для конкретной игры/билда или удалить старый билд (`X`).
- **`Настройки по умолчанию` (`Default settings`)** — общие частоты для всех игр без личного профиля + переключатели **`Нестанд. частоты`** и **`Журнал событий`**.
- **`Поддержка игр` (`Game support`)** — установка/обновление внутриигрового хука (`subsdk`) и белый список игр, которым разрешено подменять режим «Док».
- **`Журнал событий` (`Activity log`)** — просмотр и очистка лога `sd:/kaihen/logs/dockperf.log` (полезно, если что-то не сработало).

---

## Совместимость с `nx2-flow`

Если вы запускаете игру через **`nx2-flow`**, **не включайте два регулятора частот одновременно**:
- В **`nx2-flow`** выключите **`Docked speeds in handheld` (`handheldboost=off`)** и поставьте **`CPU boost: Game's own`**.
- Режим картинки (`Console mode`), `FSR`, лимит FPS и `VRR` в `nx2-flow` можно оставлять включёнными — они с `kaiDockPerf` не конфликтуют.
- **Важно про список игр:** игра, запущенная через `nx2-flow`, появляется внутри игры-донора как **отдельный `Build ID` вверху списка билдов** (самый свежий запуск всегда первый). Настраивайте профиль именно для нужного `Build ID`.

---

## Как откатить обратно

1. Удалите `dockperf.nso` из `sd:/kaihen/plugins/dockperf/` (или `sd:/kaihen/plugins/`), а также `dockperf-ui*.nro` и `dockperf*.ovl`.
2. Если ставили хук — верните сохранённый стоковый `subsdk` в `sd:/kaihen/bin/attach/subsdk` и восстановите `sd:/kaihen/config/kaihen.ini` из бэкапа.
3. Перезагрузите консоль.

---

## Благодарности / Credits

- Оригинальный плагин: [bokalmaga/kaiDockPerf](https://github.com/bokalmaga/kaiDockPerf)
- Среда и загрузчик плагинов: `kaiHEN` / `SeanHeuc/kaihen`
- Лицензия: [LICENSE](LICENSE)

---

# Short English Summary

**Unofficial fork** of [bokalmaga/kaiDockPerf](https://github.com/bokalmaga/kaiDockPerf) for Nintendo Switch 2 (`kaiHEN`).

- **Raise or lower** CPU, GPU, and RAM clocks in **Docked**, **Handheld**, and **Handheld+** modes.
- **Experimental clocks toggle** (`Exp. clocks`, saved in `sdmc:/kaihen/config/dockperf-exp.cfg`):
  - **OFF (default):** 4 baseline values per domain (`CPU: 0, 998.4, 1523.2, 1702.4 MHz`; `GPU: 0, 561, 1007.25, 1389.75 MHz`; `RAM: 0, 2133, 3200, 3750 MHz`).
  - **ON:** unlocks all 10 steps with an explicit warning and `[EXP]` badges (untested; risk of crashes/overheating/throttling).
- **3 languages included:** `EN`, `RU` (crisp `CP866` `libnx`-matched bitmap font), and `ES` (`Latin-1`).
- **Quick install:** copy `sd/kaihen/plugins/dockperf.nso` → `sd:/kaihen/plugins/dockperf/dockperf.nso` (new `kaiHEN`, **and remove any old cached `dockperf.nsp` there so the new backend actually loads!**), desired `languages/<LANG>/dockperf-ui*.nro` → `sd:/switch/`, and optional `dockperf*.ovl` → `sd:/switch/.overlays/`. Keep `[modules] attach = 0` in `kaihen.ini` and **never** whitelist the game you use to start `kaiHEN`.
- **Using with `nx2-flow`:** set `handheldboost=off` and `CPU boost: Game's own` in `nx2-flow` so both tools do not fight over clocks. Keep `Console mode`, `FSR`, `FPS limit`, and `VRR` as desired.
