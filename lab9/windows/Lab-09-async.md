# Lab-09-async (Windows, уровень 7–8)

## Сборка

В x64 Native Tools Command Prompt for VS (MSVC), из каталога `lab9`:

```cmd
mkdir build\windows-async
cl /nologo /std:c++17 /EHsc /W4 /WX /utf-8 /Fe:build\windows-async\Lab-09-async.exe /Fo:build\windows-async\Lab-09-async.obj windows\Lab-09-async.cpp
```

Запуск:

```cmd
build\windows-async\Lab-09-async.exe "C:\path\source" "C:\path\destination" --workers 4
```

`--workers` принимает 3, 4 или 5, по умолчанию 4. `--delay-ms 25` – необязательная пауза между завершёнными блоками для демонстрации отображения прогресса; по умолчанию 0. Копируются обычные файлы первого уровня, каталоги и reparse points пропускаются. Существующие файлы назначения не перезаписываются (`CREATE_NEW`).

## Принцип реализации

- Дескрипторы открываются с `FILE_FLAG_OVERLAPPED`; каждый активный файл имеет свой `OVERLAPPED`, событие и буфер 64 КиБ.
- Рабочий поток запускает до 3–5 операций чтения/записи по независимым файлам и обслуживает завершения через `WaitForMultipleObjects`/`GetOverlappedResult`; основной поток только выводит снимки прогресса по событию.
- Счётчик копирования увеличивается только после подтверждённой записи байтов. Краткая успешная запись продолжается с точного смещения, конец файла обрабатывается отдельно.
- Обработчик `CTRL_C_EVENT`/`CTRL_BREAK_EVENT` устанавливает событие остановки. Новые файлы и чтения больше не запускаются, незавершённое чтение отменяется `CancelIoEx`, начатая запись доходит до завершения. Длина выходного файла устанавливается в размер подтверждённого префикса (`SetFilePointerEx`, `SetEndOfFile`), затем `FlushFileBuffers` и закрытие дескрипторов.
- Коды завершения: 0 – все файлы скопированы; 1 – неверные аргументы/каталоги; 2 – ошибка копирования отдельного файла; 130 – обработанная остановка Ctrl+C.

## Проверка

Из PowerShell в `lab9` (существующий каталог логов не затирается):

```powershell
$logs = Join-Path (Get-Location) ("build\windows-async\test-logs-" + (Get-Date -Format yyyyMMdd-HHmmssfff))
py -3.13 -B windows\test_lab09_async.py --exe build\windows-async\Lab-09-async.exe --logs $logs
```

Фактические свежие проверки и SHA-256 исходника от 27.12.2026: [verification-user-mode.txt](verification-user-mode.txt). Проверены 7 файлов (в том числе пустой, ровно 64 КиБ, 64 КиБ + 1 байт, имя Unicode), побайтовое совпадение SHA-256, создание каталога, ошибка существующего файла без перезаписи, 3/4/5 одновременных файлов, некорректные аргументы. Реальный Ctrl+C послан в выделенную скрытую консоль, где присутствовали только тестовый процесс и тестовый управляющий процесс; пять ненулевых частично скопированных файлов совпали с точными префиксами исходных, три ожидавших файла не созданы.

## Демонстрация для снимков экрана

В обычном PowerShell, из каталога `lab9`, создать **отдельный** временный стенд:

```powershell
$demo = Join-Path $env:TEMP ("lab09async-demo-" + [Guid]::NewGuid().ToString("N"))
$src = Join-Path $demo "src"
$dst = Join-Path $demo "dst"
New-Item -ItemType Directory -Path $src | Out-Null
foreach ($i in 1..8) {
    $data = New-Object byte[] (4 * 1024 * 1024)
    (New-Object Random $i).NextBytes($data)
    [IO.File]::WriteAllBytes((Join-Path $src ('file-{0:00}.bin' -f $i)), $data)
}
& .\build\windows-async\Lab-09-async.exe $src $dst --workers 5 --delay-ms 40
```

Для демонстрации остановки нажать Ctrl+C в процессе копирования, на промежуточной строке `PROGRESS` с `active=5`. Программа напечатает `STOP`, строки `PARTIAL` и итог `SUMMARY`. Для отдельного успешного прогона использовать тот же `$src`, но **новый** каталог назначения, например `$dst2 = Join-Path $demo "dst-complete"`. Не использовать папки с рабочими файлами.
