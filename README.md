# Yandex Wave («Моя волна») — Cyberpunk 2077 2.50

Нативная радиостанция **«Моя волна» (Яндекс Музыка)** для **Cyberpunk 2077 2.50** внутри процесса игры: нативный C++ плагин для RED4ext (`YandexWave.dll`) + локальный MP3-поток для RadioXL/AudioXL + встроенные панели в меню радио (настройки + плеер + очередь треков) и хоткеи (`F6` / `F8` / `F9`). Без внешнего компаньона и без CET.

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

### Вариант A: из релизного архива (`YandexWave-v1.0.0.zip`)

Распакуйте содержимое архива в корневую папку `Cyberpunk 2077` (совместимо с Vortex / MO2 / ручной установкой):

```text
Cyberpunk 2077/
├── archive/pc/mod/YandexWave.archive
├── red4ext/plugins/YandexWave/
│   ├── YandexWave.dll
│   ├── config.example.json
│   └── README_YandexWave.txt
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

### Прямо в игре (рекомендуется)

1. Откройте радио и выберите **«104.9 Моя волна»**.
2. В левой панели **«НАСТРОЙКИ МОДА»** нажмите `ОТКРЫТЬ В БРАУЗЕРЕ`.
3. Войдите в аккаунт Яндекс с подпиской Плюс.
4. Скопируйте всю ссылку из адресной строки (`Ctrl+C`).
5. Вернитесь в игру и нажмите `ВСТАВИТЬ ИЗ БУФЕРА` — токен сохранится в `config.json`, поток переподключится без перезапуска.

### Через helper-скрипт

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

### Меню радио (управление мышкой)

При выборе станции **«104.9 Моя волна»** по бокам Радиопорта закрепляются две панели:

- **Слева — «НАСТРОЙКИ МОДА»:** настроение (`Всё` / `Бодрое` / `Весёлое` / `Спокойное` / `Грустное`), характер (`Обычный` / `Любимое` / `Популярное` / `Незнакомое`), язык (`Любой` / `Русский` / `Иностранный`), статус токена, кнопки `ОТКРЫТЬ В БРАУЗЕРЕ` / `ВСТАВИТЬ ИЗ БУФЕРА` / `ПЕРЕПОДКЛЮЧИТЬ` и туториал.
- **Справа — плеер:** текущий трек, эквалайзер, прогресс, `ПАУЗА` / `СЛЕДУЮЩИЙ` / `ЛАЙК` / `ОБНОВИТЬ`, тумблер **«РАДИО В БОЮ И НА ЗАДАНИЯХ»**.
- **Вкладка `LIBRARY`:** очередь следующих треков «Моей волны»; клик по треку сразу его включает.

### Режим «Радио в бою» (`F9`)

Снимает все блокировки Радиопорта: бой, полиция, задания, сцены и диалоги, автосцены, клубы, безопасные зоны, звонки, меню/пауза, попапы, плавание, брейнданс, квестовые локи. Фоновая музыка игры (`MusicVolume`) обнуляется и возвращается при выключении режима или выходе из сессии.

### Быстрые хоткеи на ходу

| Клавиша | Действие |
|---|---|
| `F6` | Лайк / снять лайк |
| `F8` | Следующий трек |
| `F9` | Радио в бою и на заданиях (работает всегда) |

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

# 4. Сборка релизного архива dist/YandexWave-v1.0.0.zip + .sha256 (проверяет отсутствие config.json и *.log)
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

1. **Install:** Extract `YandexWave-v1.0.0.zip` into your `Cyberpunk 2077` root folder (or use Vortex / MO2).
2. **Allow local AudioXL stream:** Edit `red4ext/plugins/AudioXL/AudioXL.ini` and ensure:
   ```ini
   [Network]
   allowHttpConnections = true
   allowedHost = 127.0.0.1
   ```
3. **Configure OAuth token (once, in-game):** Open the radio, select **«104.9 Моя волна»**, click `ОТКРЫТЬ В БРАУЗЕРЕ` in the left panel, sign in to Yandex (Plus required), copy the full URL from the address bar, return to the game and click `ВСТАВИТЬ ИЗ БУФЕРА`. Alternatively run `python tools/get_yandex_token.py --game-dir "<Cyberpunk 2077>"`.
4. **In-game controls:**
   - Left panel: wave settings + token. Right panel: player (pause / next / like / refresh) + combat radio toggle. `LIBRARY` tab: upcoming My Wave queue (click to play).
   - Hotkeys: `F6` like, `F8` next track, `F9` radio during combat & quests (lifts all Radioport restrictions and mutes game music).
5. **Logs:** Check `red4ext/plugins/YandexWave/YandexWave.log` (secrets scrubbed as `[REDACTED]`), `red4ext/logs/red4ext.log`, and `r6/logs/redscript_rCURRENT.log`.
