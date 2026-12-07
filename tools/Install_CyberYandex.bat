@echo off
chcp 65001 >nul
setlocal
title CyberYandex v1.0.0 — Установщик для Cyberpunk 2077
powershell -NoProfile -ExecutionPolicy Bypass -Command "$src = '%~dp0'.TrimEnd('\'); & {
  Write-Host '============================================================' -ForegroundColor Cyan
  Write-Host '   CyberYandex v1.0.0 — Моя волна (Яндекс Музыка)           ' -ForegroundColor Cyan
  Write-Host '   Автоустановщик для Cyberpunk 2077 2.50                   ' -ForegroundColor Cyan
  Write-Host '============================================================' -ForegroundColor Cyan
  Write-Host ''

  # 1. Auto-detect Cyberpunk 2077 folder
  $candidates = @(
    'C:\Program Files (x86)\Steam\steamapps\common\Cyberpunk 2077',
    'D:\SteamLibrary\steamapps\common\Cyberpunk 2077',
    'E:\SteamLibrary\steamapps\common\Cyberpunk 2077',
    'C:\Program Files (x86)\GOG Galaxy\Games\Cyberpunk 2077',
    'C:\GOG Games\Cyberpunk 2077',
    'D:\Games\Cyberpunk 2077',
    'C:\Games\Cyberpunk 2077',
    'C:\Program Files\Epic Games\Cyberpunk2077'
  )

  # Also check Windows Uninstall registry keys
  foreach ($regPath in @(
    'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
    'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*',
    'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*'
  )) {
    try {
      Get-ItemProperty $regPath -ErrorAction SilentlyContinue | Where-Object {
        $_.DisplayName -like '*Cyberpunk 2077*' -and $_.InstallLocation
      } | ForEach-Object { $candidates = @($_.InstallLocation) + $candidates }
    } catch {}
  }

  $gameDir = $null
  foreach ($c in $candidates) {
    if ($c -and (Test-Path (Join-Path $c 'bin\x64\Cyberpunk2077.exe'))) {
      $gameDir = $c
      break
    }
  }

  if ($gameDir) {
    Write-Host ('Найдена игра: ' + $gameDir) -ForegroundColor Green
    $ans = Read-Host 'Установить в эту папку? (Enter = ДА, или вставьте другой путь к игре)'
    if (-not [string]::IsNullOrWhiteSpace($ans)) {
      $gameDir = $ans.Trim().Trim('\"')
    }
  } else {
    Write-Host 'Папка Cyberpunk 2077 не найдена автоматически.' -ForegroundColor Yellow
    $ans = Read-Host 'Вставьте путь к корневой папке Cyberpunk 2077 (где лежит папка bin)'
    $gameDir = $ans.Trim().Trim('\"')
  }

  if (-not (Test-Path (Join-Path $gameDir 'bin\x64\Cyberpunk2077.exe'))) {
    Write-Host ('ОШИБКА: не найден bin\x64\Cyberpunk2077.exe в: ' + $gameDir) -ForegroundColor Red
    exit 1
  }

  Write-Host ''
  Write-Host 'Проверка зависимостей:' -ForegroundColor Cyan
  $deps = @(
    @{ Name='RED4ext';   Path='red4ext\RED4ext.dll';                          Url='https://www.nexusmods.com/cyberpunk2077/mods/2380' },
    @{ Name='redscript'; Path='engine\tools\scc.exe';                         Url='https://www.nexusmods.com/cyberpunk2077/mods/1511' },
    @{ Name='Codeware';  Path='red4ext\plugins\Codeware\Codeware.dll';        Url='https://www.nexusmods.com/cyberpunk2077/mods/7780' },
    @{ Name='ArchiveXL'; Path='red4ext\plugins\ArchiveXL\ArchiveXL.dll';      Url='https://www.nexusmods.com/cyberpunk2077/mods/4198' },
    @{ Name='TweakXL';   Path='red4ext\plugins\TweakXL\TweakXL.dll';          Url='https://www.nexusmods.com/cyberpunk2077/mods/4197' },
    @{ Name='AudioXL';   Path='red4ext\plugins\AudioXL\AudioXL.dll';          Url='https://www.nexusmods.com/cyberpunk2077/mods/16400' },
    @{ Name='RadioXL';   Path='red4ext\plugins\RadioXL\RadioXL.dll';          Url='https://www.nexusmods.com/cyberpunk2077/mods/21536' }
  )
  $missing = 0
  foreach ($d in $deps) {
    if (Test-Path (Join-Path $gameDir $d.Path)) {
      Write-Host ('  [OK]      ' + $d.Name) -ForegroundColor Green
    } else {
      Write-Host ('  [НЕТ]     ' + $d.Name + ' -> ' + $d.Url) -ForegroundColor Red
      $missing++
    }
  }

  Write-Host ''
  Write-Host 'Копирование файлов CyberYandex...' -ForegroundColor Cyan
  foreach ($sub in @('archive', 'r6', 'red4ext')) {
    $from = Join-Path $src $sub
    if (Test-Path $from) {
      Get-ChildItem -Path $from -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($src.Length + 1)
        if ($_.Name -ieq 'config.json') { return }
        $dst = Join-Path $gameDir $rel
        $dstDir = Split-Path -Parent $dst
        if (-not (Test-Path $dstDir)) { New-Item -ItemType Directory -Path $dstDir -Force | Out-Null }
        Copy-Item -LiteralPath $_.FullName -Destination $dst -Force
      }
    }
  }
  Write-Host '  [OK] Файлы мода скопированы (существующий config.json сохранён).' -ForegroundColor Green

  # 3. Auto-configure AudioXL.ini so local stream 127.0.0.1 works immediately
  $audioIni = Join-Path $gameDir 'red4ext\plugins\AudioXL\AudioXL.ini'
  if (Test-Path $audioIni) {
    $raw = Get-Content -LiteralPath $audioIni -Raw
    $changed = $false
    if ($raw -match '(?im)^\s*allowHttpConnections\s*=') {
      if ($raw -notmatch '(?im)^\s*allowHttpConnections\s*=\s*true\b') {
        $raw = [regex]::Replace($raw, '(?im)^\s*allowHttpConnections\s*=.*$', 'allowHttpConnections = true')
        $changed = $true
      }
    } else {
      $raw = $raw.TrimEnd() + \"`r`n`r`n[Network]`r`nallowHttpConnections = true`r`n\"
      $changed = $true
    }
    if ($raw -notmatch '(?im)^\s*allowedHost\s*=\s*127\.0\.0\.1\b') {
      if ($raw -match '(?im)^\s*\[Network\]') {
        $raw = [regex]::Replace($raw, '(?im)(^\s*\[Network\]\s*\r?\n)', \"`$1allowedHost = 127.0.0.1`r`n\", 1)
      } else {
        $raw = $raw.TrimEnd() + \"`r`nallowedHost = 127.0.0.1`r`n\"
      }
      $changed = $true
    }
    if ($changed) {
      Copy-Item -LiteralPath $audioIni -Destination ($audioIni + '.bak') -Force
      Set-Content -LiteralPath $audioIni -Value $raw -Encoding UTF8 -NoNewline
      Write-Host '  [OK] AudioXL.ini автоматически настроен (127.0.0.1 разрешён, бэкап: AudioXL.ini.bak).' -ForegroundColor Green
    } else {
      Write-Host '  [OK] AudioXL.ini уже настроен.' -ForegroundColor Green
    }
  } else {
    Write-Host '  [!] AudioXL.ini не найден — установите AudioXL и перезапустите установщик.' -ForegroundColor Yellow
  }

  Write-Host ''
  if ($missing -gt 0) {
    Write-Host ('ВНИМАНИЕ: не хватает ' + $missing + ' зависимостей (ссылки выше). Установите их перед запуском игры.') -ForegroundColor Yellow
  } else {
    Write-Host 'УСТАНОВКА ЗАВЕРШЕНА! Можно запускать Cyberpunk 2077.' -ForegroundColor Green
  }
  Write-Host ''
  Write-Host 'Как включить в игре (1 раз):' -ForegroundColor Cyan
  Write-Host '  1. Откройте радио и выберите «104.9 Моя волна».'
  Write-Host '  2. В левой панели нажмите «ОТКРЫТЬ В БРАУЗЕРЕ» и войдите в Яндекс (нужен Плюс).'
  Write-Host '  3. Скопируйте ссылку из адресной строки (Ctrl+C).'
  Write-Host '  4. Вернитесь в игру и нажмите «ВСТАВИТЬ ИЗ БУФЕРА».'
}"
echo.
pause
