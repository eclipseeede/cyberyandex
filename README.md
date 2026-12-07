<div align="center">

# CyberYandex

### Нативная «Моя волна» (Яндекс Музыка) прямо внутри Cyberpunk 2077

[![Release](https://img.shields.io/github/v/release/eclipseeede/cyberyandex?style=for-the-badge&color=f23d4a)](https://github.com/eclipseeede/cyberyandex/releases/latest)
[![Cyberpunk 2077](https://img.shields.io/badge/Cyberpunk%202077-2.50-00f0ff?style=for-the-badge)](https://github.com/eclipseeede/cyberyandex/releases/latest)
[![Stack](https://img.shields.io/badge/RED4ext%20%7C%20RadioXL%20%7C%20AudioXL-C%2B%2B20-1e293b?style=for-the-badge)](#требования)
[![License](https://img.shields.io/badge/License-MIT-22c55e?style=for-the-badge)](LICENSE)

**Без внешних программ • Без оверлеев • Без Cyber Engine Tweaks • Работает в машине и пешком**

<br/>

![CyberYandex Hero — Night City](docs/screenshots/00-hero.jpg)

</div>

---

## Скриншоты

| Двойная панель (Настройки + Плеер) | Очередь треков во вкладке `LIBRARY` |
|---|---|
| ![Dual Panel UI](docs/screenshots/01-dual-panel.jpg) | ![Library Queue](docs/screenshots/02-library-queue.jpg) |

| В салоне авто |
|---|
| ![In-Car HUD](docs/screenshots/03-in-car-hud.jpg) |

---

## Что умеет CyberYandex

**CyberYandex** добавляет персональную радиостанцию **`104.9 Моя волна`** (Яндекс Музыка) прямо в движок Cyberpunk 2077 через нативный C++20 плагин `RED4ext` и локальный MP3-поток для `RadioXL` / `AudioXL`.

| Модуль | Что делает |
|---|---|
| **Левая панель — Настройки мода** | Источник (**Моя волна** / **Мне нравится** / **Плейлисты пользователя**), качество **192 / 320 kbps**, Настроение, Характер, Язык, подключение OAuth-токена в 2 клика и туториал. Все настройки и режим «В бою» сохраняются в `config.json` между запусками |
| **Правая панель — Плеер** | Текущий трек, 9-полосный эквалайзер, прогресс-бар с таймером, кнопки **`<<` (предыдущий)**, `ПАУЗА`, `СЛЕДУЮЩИЙ >>`, `ЛАЙК`, `ОБНОВИТЬ` и тумблер **«Радио в бою и на заданиях»** |
| **Вкладка `LIBRARY` — Очередь** | Показывает следующие треки «Моей волны», уже ждущие в очереди; клик по любому треку сразу его включает |
| **Режим «Радио в бою» (`F7`)** | Снимает все блокировки Радиопорта (квесты, бой, полиция, диалоги, сцены, клубы, безопасные зоны, звонки, меню, плавание) и временно отключает фоновую музыку игры |
| **Нативный поток (C++20)** | Предзагрузка следующего трека в фоне, вырезка ID3-тегов без щелчков, авто-fallback при проблемах с прокси, скраббинг токена из логов (`[REDACTED]`) |

---

## Установка за 1 минуту (скачал → поставил → играешь)

### Шаг 1. Проверь зависимости
Установи актуальные версии для **Cyberpunk 2077 2.50**:
- [RED4ext](https://www.nexusmods.com/cyberpunk2077/mods/2380) `1.31+`
- [redscript](https://www.nexusmods.com/cyberpunk2077/mods/1511)
- [Codeware](https://www.nexusmods.com/cyberpunk2077/mods/7780) `1.21+`
- [ArchiveXL](https://www.nexusmods.com/cyberpunk2077/mods/4198) & [TweakXL](https://www.nexusmods.com/cyberpunk2077/mods/4197)
- [AudioXL](https://www.nexusmods.com/cyberpunk2077/mods/16400) `0.11+`
- [RadioXL](https://www.nexusmods.com/cyberpunk2077/mods/21536) `0.11+`

> **Cyber Engine Tweaks (CET)** и **RadioExt** **не нужны**. Требуется активная подписка **Яндекс Плюс**.

### Шаг 2. Установи CyberYandex
Скачай **`CyberYandex-v1.1.0.zip`** из [Releases](https://github.com/eclipseeede/cyberyandex/releases/latest):

- **Самый простой способ (автоустановка):** распакуй архив в любую папку и запусти **`Install_CyberYandex.bat`** — он сам найдёт игру, проверит все зависимости, скопирует файлы и автоматически настроит `AudioXL.ini` (с резервной копией `.bak`).
- **Через Vortex / Mod Organizer 2:** перетащи `CyberYandex-v1.1.0.zip` в менеджер модов, затем проверь в `red4ext/plugins/AudioXL/AudioXL.ini`:
  ```ini
  [Network]
  allowHttpConnections = true
  allowedHost = 127.0.0.1
  ```

### Шаг 3. Подключи токен прямо в игре (один раз)
1. Открой радио в Cyberpunk 2077 и выбери **`104.9 Моя волна`**.
2. В левой панели нажми **`ОТКРЫТЬ В БРАУЗЕРЕ`** — откроется вход Яндекс ID.
3. Войди в аккаунт с Яндекс Плюс и скопируй всю ссылку из адресной строки (`Ctrl+C`).
4. Вернись в игру и нажми **`ВСТАВИТЬ ИЗ БУФЕРА`** — токен сохранится в `red4ext/plugins/YandexWave/config.json`, музыка заиграет сразу без перезапуска!

---

## Управление и горячие клавиши

В меню радио все кнопки управляются мышкой (панели закрепляются, пока открыта вкладка Радиопорта). Во время езды и пешком работают хоткеи:

| Клавиша | Действие |
|---|---|
| **`F6`** | Поставить / снять **Лайк** текущему треку |
| **`F7`** | **Радио в бою и на заданиях** — вкл/выкл (работает в любой момент, не конфликтует с `F9` QuickLoad) |
| **`F8`** | **Следующий трек** (скип) |

---

## Диагностика

- **Лог плагина:** `red4ext/plugins/YandexWave/YandexWave.log` *(OAuth-токен автоматически скрывается как `[REDACTED]`)*.
- **Нет звука, но статус `В ЭФИРЕ`:** запусти `Install_CyberYandex.bat` или проверь `allowHttpConnections = true` и `allowedHost = 127.0.0.1` в `red4ext/plugins/AudioXL/AudioXL.ini`.
- **Статус `НУЖЕН ТОКЕН` / `ОШИБКА AUTH`:** обнови токен в левой панели (`ОТКРЫТЬ В БРАУЗЕРЕ` → `ВСТАВИТЬ ИЗ БУФЕРА`) и проверь подписку Яндекс Плюс.

---

## Сборка из исходников

Требуются Visual Studio (MSVC C++20), CMake `>= 3.20`, Ninja и Python 3:

```powershell
# Сборка Release-плагина и юнит-тестов (38 C++ тестов)
cmd /c '"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" && cmake -B build-release -S . -G Ninja -DCMAKE_BUILD_TYPE=Release -DYANDEX_WAVE_BUILD_PLUGIN=ON && cmake --build build-release --target YandexWave yandex_wave_tests && ctest --test-dir build-release --output-on-failure'

# Python-тесты (14 тестов)
python -m unittest tests/test_token_helper.py tests/test_icon_archive.py -v

# Упаковка релизного архива dist/CyberYandex-v1.1.0.zip + .sha256
powershell -ExecutionPolicy Bypass -File tools/package_release.ps1 -Version "1.1.0"
```

---

## English Quick-Start

**CyberYandex** brings Yandex Music's personal **"My Wave"** (`104.9`) directly into **Cyberpunk 2077 2.50** as a native C++20 RED4ext + RadioXL/AudioXL station (no CET, no external companion apps).

1. Install dependencies: `RED4ext 1.31+`, `redscript`, `Codeware 1.21+`, `ArchiveXL`, `TweakXL`, `AudioXL 0.11+`, `RadioXL 0.11+`.
2. Download `CyberYandex-v1.1.0.zip` from [Releases](https://github.com/eclipseeede/cyberyandex/releases/latest) and run `Install_CyberYandex.bat` (or install with Vortex/MO2 and enable `allowHttpConnections = true` + `allowedHost = 127.0.0.1` in `AudioXL.ini`).
3. In-game, select **`104.9 Моя волна`**, click **`ОТКРЫТЬ В БРАУЗЕРЕ`** in the left panel, sign in to Yandex (Plus required), copy the redirect URL, and click **`ВСТАВИТЬ ИЗ БУФЕРА`**.
4. Hotkeys: `F6` Like • `F7` Uninterrupted Combat & Quest Radio Mode • `F8` Skip.

---

<div align="center">
<sub>Неофициальный фанатский мод. Не связан с Яндексом и CD PROJEKT RED.</sub>
</div>
