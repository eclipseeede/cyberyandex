# Yandex Wave («Моя волна») — Cyberpunk 2077 2.50

Нативная радиостанция **«Моя волна» (Яндекс Музыка)** для **Cyberpunk 2077 2.50** внутри процесса игры: нативный C++ плагин для RED4ext (`YandexWave.dll`) + локальный MP3-поток для RadioXL/AudioXL + встроенная панель управления в колесе радио и хоткеи на ходу (`F6` / `F7` / `F8`). Без внешнего компаньона и без CET.

*[English Quick-Start below](#english-quick-start)*

---

## Требования

- **Cyberpunk 2077 `2.50`**
- **RED4ext** `v1.31.1` (или совместимая версия)
- **Codeware** `v1.21.6`
- **RadioXL** `v0.11.0`
- **AudioXL** `v0.11.1`
- **redscript** (актуальная версия для `2.50`)
- Активная подписка **Яндекс Плюс** и OAuth-токен Яндекс Музыки

> **Cyber Engine Tweaks (CET)** и **RadioExt** **не требуются**.

---

## Установка

### Вариант A: из релизного архива (`YandexWave-v0.1.0.zip`)

Распакуйте содержимое архива в корневую папку `Cyberpunk 2077` (совместимо с Vortex / MO2 / ручной установкой):

```text
Cyberpunk 2077/
├── archive/pc/mod/YandexWave.archive
├── red4ext/plugins/YandexWave/
│   ├── YandexWave.dll
│   └── config.example.json
├── red4ext/plugins/RadioXL/stations/YandexWave/
│   └── station.json
└── r6/scripts/YandexWave/
    ├── YandexWaveBridge.reds
    ├── YandexWaveHudToast.reds
    ├── YandexWaveRadioSync.reds
    └── YandexWaveRadioPanel.reds
```

### Вариант B: из исходников (скрипт локальной установки)

После сборки `build-release/YandexWave.dll` выполните:

```powershell
powershell -ExecutionPolicy Bypass -File tools/install_local.ps1 -GameDir "C:\Games\Cyberpunk 2077"
```

Скрипт копирует все 8 файлов мода в указанную папку игры и **никогда не перезаписывает** существующий `red4ext/plugins/YandexWave/config.json`.

---

## Обязательная настройка `AudioXL.ini` (`127.0.0.1`)

AudioXL по умолчанию блокирует локальные HTTP-потоки. Мод **не изменяет** чужие конфиги автоматически — проверьте файл `Cyberpunk 2077/red4ext/plugins/AudioXL/AudioXL.ini` и убедитесь, что в секции `[Network]` прописаны строки:

```ini
[Network]
allowHttpConnections = true
allowedHost = 127.0.0.1
```

Без этого станция «Моя волна» будет отображаться в меню, но звука в игре не будет.

---

## Настройка OAuth-токена (один раз)

### Автоматически через helper-скрипт (рекомендуется)

Скрипт проверяет токен через `https://api.music.yandex.net/account/status`, проверяет наличие подписки Яндекс Плюс (`hasPlus == true`), не выводит токен в консоль и сохраняет `config.json`, сохраняя остальные настройки (если файл уже есть):

```powershell
python tools/get_yandex_token.py --game-dir "C:\Games\Cyberpunk 2077"
```

- При запуске без `--token-file` скрипт запросит токен скрытым вводом (`getpass`).
- Также можно передать `--token-file path\to\token.txt` или `--config path\to\config.json`.

### Вручную

1. Скопируйте `red4ext/plugins/YandexWave/config.example.json` в `red4ext/plugins/YandexWave/config.json`.
2. Впишите ваш токен в поле `"oauth_token"`.

Параметры `config.json`:

| Поле | По умолчанию | Описание |
|---|---|---|
| `oauth_token` | `""` | OAuth-токен Яндекс Музыки (никогда не публикуйте этот файл!) |
| `stream_port` | `47321` | Локальный порт loopback HTTP-потока (`127.0.0.1`). Если меняете порт, обновите также `tracks[0].url` в `red4ext/plugins/RadioXL/stations/YandexWave/station.json`. |
| `preferred_bitrate_kbps` | `192` | Предпочитаемый битрейт MP3 (`192` или `320`) |
| `pause_when_inactive` | `true` | Ставить волну на паузу, когда радио выключено или выбрана другая станция |
| `station_name` | `"Моя волна"` | Название станции в уведомлениях/конфиге |

---

## Управление в игре

### Меню радио и режим фокуса (slow-mo)

1. Откройте колесо/меню радио в машине или карманном радиопорте и выберите станцию **«Моя волна» (`104.9`)**.
2. Справа от списка станций появится панель с текущим треком, исполнителем, статусом и настройками волны. Пока вы просто листаете станции, список ведёт себя как стандартное радио.
3. **Вход в фокус панели:** нажмите `→` / `Tab` / `D-Pad Right` / `X` (на геймпаде) или кликните мышью по любой кнопке панели:
   - включается замедление времени (`0.15x`, ключ `YandexWaveMenu`);
   - в фокусе работают клики мышью и навигация стрелками / D-Pad + `Enter` / `F` / `A` (на геймпаде).
4. Доступные кнопки панели:
   - **Действия:** `♥ Лайк`, `✕ Дизлайк`, `⏭ Скип`
   - **НАСТРОЕНИЕ:** `Всё`, `Бодрое`, `Весёлое`, `Спокойное`, `Грустное`
   - **ХАРАКТЕР:** `Обычный`, `Любимое`, `Популярное`, `Незнакомое`
   - **ЯЗЫК:** `Любой`, `Русский`, `Иностранный`
5. **Выход из фокуса:** `←` (на первом столбце) / `Tab` / `Esc` / `B` (или переключение станции/вкладки/закрытие меню) — нормальная скорость игры восстанавливается немедленно.

### Быстрые хоткеи на ходу

Работают во время езды и пешком (когда меню закрыты и активна станция «Моя волна»):

| Клавиша | Действие |
|---|---|
| `F6` | Поставить / снять **♥ Лайк** текущему треку |
| `F7` | **✕ Дизлайк** и мгновенный переход к следующему треку |
| `F8` | **⏭ Скип** (следующий трек) |

При смене трека и при нажатии `F6`/`F7`/`F8` на экране появляется короткое нативное уведомление.

---

## Сборка из исходников и упаковка релиза

Требуются Visual Studio (MSVC C++20, `vcvars64.bat`), CMake `>= 3.20`, Ninja и Python 3. В `third_party/` должны быть зависимости (`nlohmann_json`, `Catch2`, `RED4ext.SDK`, `RedLib`) либо доступ к сети для `FetchContent`.

```powershell
# 1. C++ юнит-тесты
cmd /c '"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" && cmake -B build -S . -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build --target yandex_wave_tests && ctest --test-dir build --output-on-failure'

# 2. Сборка Release-плагина YandexWave.dll
cmd /c '"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" && cmake -B build-release -S . -G Ninja -DCMAKE_BUILD_TYPE=Release -DYANDEX_WAVE_BUILD_PLUGIN=ON && cmake --build build-release --target YandexWave yandex_wave_tests'

# 3. Python-тесты (helper токена и .archive иконки)
python -m unittest tests/test_token_helper.py tests/test_icon_archive.py -v

# 4. Сборка релизного архива dist/YandexWave-v0.1.0.zip (проверяет отсутствие config.json и *.log)
powershell -ExecutionPolicy Bypass -File tools/package_release.ps1
```

---

## Диагностика и логи

- **Лог плагина:** `Cyberpunk 2077/red4ext/plugins/YandexWave/YandexWave.log` (OAuth-токен автоматически заменяется на `[REDACTED]`).
- **Лог RED4ext:** `Cyberpunk 2077/red4ext/logs/red4ext.log`
- **Лог компиляции Redscript:** `Cyberpunk 2077/r6/logs/redscript_rCURRENT.log`

Типичные проблемы:
- **Статус `НУЖЕН ТОКЕН`:** отсутствует `red4ext/plugins/YandexWave/config.json` или пустой `oauth_token`. Запустите `tools/get_yandex_token.py`.
- **Статус `ОШИБКА AUTH`:** токен истёк/недействителен или на аккаунте нет активной подписки Яндекс Плюс.
- **Панель показывает `В ЭФИРЕ`, но звука нет:** проверьте `red4ext/plugins/AudioXL/AudioXL.ini` (`allowHttpConnections = true` и `allowedHost = 127.0.0.1`) и убедитесь, что порт `47321` не занят другим процессом.
- **Нет иконки или станции в списке:** проверьте наличие `archive/pc/mod/YandexWave.archive` и `red4ext/plugins/RadioXL/stations/YandexWave/station.json`, а также логи `RadioXL` и `redscript_rCURRENT.log`.

---

## English Quick-Start

**Stack:** Cyberpunk 2077 `2.50` + `RED4ext v1.31.1` + `Codeware v1.21.6` + `RadioXL v0.11.0` + `AudioXL v0.11.1` + `redscript` (no CET, no RadioExt), plus an active Yandex Plus subscription.

1. **Install:** Extract `YandexWave-v0.1.0.zip` into your `Cyberpunk 2077` root folder (or run `powershell -ExecutionPolicy Bypass -File tools/install_local.ps1 -GameDir "<Cyberpunk 2077>"` from a built repo; existing `config.json` is never overwritten).
2. **Allow local AudioXL stream:** Edit `red4ext/plugins/AudioXL/AudioXL.ini` and ensure:
   ```ini
   [Network]
   allowHttpConnections = true
   allowedHost = 127.0.0.1
   ```
3. **Configure OAuth token (once):** Run:
   ```powershell
   python tools/get_yandex_token.py --game-dir "C:\Games\Cyberpunk 2077"
   ```
   (Prompts securely via `getpass` or accepts `--token-file`, validates against `/account/status` with `hasPlus == true`, and writes `red4ext/plugins/YandexWave/config.json` without printing the token.)
4. **In-game controls:**
   - Select **«Моя волна» (`104.9`)** in the car radio / Radioport menu.
   - Press `→` / `Tab` / `Pad X` (or click a button) to focus the docked panel (`0.15x` slow-mo); use mouse or arrows/D-Pad + `Enter`/`F`/`A` to like/dislike/skip or adjust Mood, Diversity, and Language. Press `←` (at col 0) / `Tab` / `Esc` / `B` to exit focus.
   - Outside menus while the station is active: `F6` (Toggle Like), `F7` (Dislike & skip), `F8` (Skip).
5. **Logs:** Check `red4ext/plugins/YandexWave/YandexWave.log` (secrets scrubbed as `[REDACTED]`), `red4ext/logs/red4ext.log`, and `r6/logs/redscript_rCURRENT.log`.
