# Yandex Wave («Моя волна») v1.0.0 — Описание для публикации

## Краткое описание (Short Summary — Nexus / Playground / GitHub)
**RU:** Нативная радиостанция «Моя волна» (Яндекс Музыка) прямо в Cyberpunk 2077 2.50: C++ плагин RED4ext + локальный MP3-поток RadioXL/AudioXL, встроенный плеер, настройки волны, очередь треков в Library и режим «Радио в бою» (без блокировок на квестах). Без CET и без внешних программ.

**EN:** Native Yandex Music "My Wave" (`user:onyourwave`) live radio station inside Cyberpunk 2077 2.50. Pure RED4ext C++ plugin + RadioXL/AudioXL loopback MP3 stream, built-in dual-panel UI (wave settings, 1-click OAuth token setup, media player, upcoming track queue in Library) and Uninterrupted Combat/Quest Radio mode. Zero external apps, no CET required.

---

## Полное описание (RU — для Playground.ru / пабликов / GitHub Releases)

**Yandex Wave («Моя волна»)** добавляет персональную станцию Яндекс Музыки (`104.9 Моя волна`) прямо в Радиопорт и автомобильное радио Cyberpunk 2077 — полностью внутри процесса игры, без фоновых Python/Node приложений, без оверлеев и без Cyber Engine Tweaks.

### Возможности
- **Нативный поток без внешних программ:** C++20 плагин `YandexWave.dll` сам общается с API Яндекс Музыки (WinHTTP + фоновый предзагрузчик треков) и отдаёт чистый MP3-поток в `RadioXL` / `AudioXL`.
- **Две симметричные панели в меню радио (управление мышью):**
  - **Слева — «НАСТРОЙКИ МОДА»:** Настроение (`Всё`, `Бодрое`, `Весёлое`, `Спокойное`, `Грустное`), Характер (`Обычный`, `Любимое`, `Популярное`, `Незнакомое`), Язык (`Любой`, `Русский`, `Иностранный`), быстрая привязка OAuth-токена в 2 клика (`ОТКРЫТЬ В БРАУЗЕРЕ` -> `ВСТАВИТЬ ИЗ БУФЕРА`) и встроенный туториал.
  - **Справа — Плеер:** эквалайзер, название и исполнитель, полоса прогресса с таймером, `ПАУЗА ||`, `СЛЕДУЮЩИЙ >>`, `ЛАЙК` (`В ЛЮБИМОМ`), `ОБНОВИТЬ`.
- **Очередь треков во вкладке `LIBRARY`:** показывает треки «Моей волны», которые уже ждут в очереди — клик по любому треку сразу его запускает.
- **Режим «Радио в бою и на заданиях» (`F9`):** снимает все блокировки Радиопорта (квесты, бой, полиция, диалоги, сцены, клубы, безопасные зоны, звонки, меню, плавание) и временно отключает фоновую музыку игры, возвращая её обратно при выключении режима.
- **Горячие клавиши на ходу:** `F6` — Лайк, `F8` — Следующий трек, `F9` — Радио в бою.

### Требования
- Cyberpunk 2077 `2.50`
- [RED4ext](https://www.nexusmods.com/cyberpunk2077/mods/2380) `v1.31+`
- [redscript](https://www.nexusmods.com/cyberpunk2077/mods/1511)
- [Codeware](https://www.nexusmods.com/cyberpunk2077/mods/7780) `v1.21+`
- [ArchiveXL](https://www.nexusmods.com/cyberpunk2077/mods/4198) & [TweakXL](https://www.nexusmods.com/cyberpunk2077/mods/4197)
- [AudioXL](https://www.nexusmods.com/cyberpunk2077/mods/16400) `v0.11+`
- [RadioXL](https://www.nexusmods.com/cyberpunk2077/mods/21536) `v0.11+`
- Активная подписка **Яндекс Плюс**

### Установка
1. Установите зависимости выше.
2. Распакуйте `YandexWave-v1.0.0.zip` в корень папки `Cyberpunk 2077` (или установите через Vortex / Mod Organizer 2).
3. В файле `red4ext/plugins/AudioXL/AudioXL.ini` проверьте секцию `[Network]`:
   ```ini
   [Network]
   allowHttpConnections = true
   allowedHost = 127.0.0.1
   ```
4. В игре откройте радио -> выберите **`104.9 Моя волна`** -> слева нажмите **`ОТКРЫТЬ В БРАУЗЕРЕ`**, войдите в Яндекс, скопируйте адресную строку (`Ctrl+C`), вернитесь в игру и нажмите **`ВСТАВИТЬ ИЗ БУФЕРА`**.
