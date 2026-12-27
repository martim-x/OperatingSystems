# Lab-09-mf — Windows, уровень 9–10

Условие: драйвер мини-фильтр, корректная установка/снятие, операции IRP_MJ_CREATE и IRP_MJ_CLEANUP, имя файла, тип и время в системном журнале.

## Реализация

- `lab09mf.c`: WDM minifilter API. FltRegisterFilter → FltStartFiltering; FltUnregisterFilter при выгрузке/сбое запуска.
- Назначение экземпляра только вручную на локальный NTFS-том; автоматическая привязка запрещена и в INF, и в callback. Эксперимент только на отдельном тестовом томе внутри VM, каталог строго `\Lab09-mf-Test\` (точный регистр). Имя фиксируется только для непосредственных обычных файлов каталога; подпапки, другие пути, альтернативные потоки и каталоги не включаются. Содержимое не читается. Любые ошибки получения имени, небезопасный IRQL, отключённые special kernel APCs или ненулевой TopLevelIrp и нехватка памяти приводят к пропуску наблюдения, а не изменению I/O. Не предназначен для production/аудита безопасности.
- CREATE регистрируется после успеха `FILE_CREATED`, а не после любого открытия. CLEANUP фиксируется после успешного завершения; имя и состояние FileStandardInformation.DeletePending / FO_DELETE_ON_CLOSE снимаются до выполнения, поскольку после CLEANUP запрос имени небезопасен. Перед каждым потенциально рекурсивным запросом метаданных выполняется проверка PASSIVE_LEVEL, доступности special kernel APCs и отсутствия TopLevelIrp. CompletionContext живёт в nonpaged pool и освобождается даже при draining.
- **IRP_MJ_CLEANUP не эквивалентен удалению**: это завершение использования файлового объекта дескрипторами. Состояние намерения удаления обозначено `CLEANUP_DELETE_PENDING`, а не безусловный DELETE. Фактическое отсутствие файла отдельно проверяет fixture. POSIX/unlink, rename, delete-disposition edge cases и открытые общие handles — вне гарантии данного учебного решения.
- IoAllocateErrorLogEntry / IoWriteErrorLogEntry пишут в System Event Log. `messages.mc` задаёт сообщения; TimeCreated устанавливается журналом Windows (время регистрации события, возможна небольшая задержка), Name = basename. ID 2305 (0x901) CREATE, 2306 CLEANUP, 2307 CLEANUP_DELETE_PENDING. Полное кодирование message ID 0x64FF0901..03. Имена длиннее 47 UTF-16 единиц сокращаются с ... вследствие ограничения пакета; логирование best-effort. Полный заголовок IO_ERROR_LOG_PACKET и строка с завершающим NUL помещаются в пакет: C_ASSERT проверяет верхнюю границу, а runtime-проверка выполняется до приведения размера к UCHAR. Проект не меняет содержимое или результат файловой операции. Нет фонового потока и скрытого запуска.
- `Lab09Mf.inf`: ActivityMonitor, demand-start, FltMgr dependency, параметры экземпляра в ветке Parameters (Windows 11 24H2+); DIRID 13; EventMessageFile и TypesSupported. Altitude 385123 — пример для изолированного учебного теста, **не выделенная Microsoft высота**. Проверить отсутствие коллизии на выделенном стенде; production requires allocated altitude.

## Сборка (проверена)

Windows x64, VS 2022 MSVC 14.44.35207, Windows SDK 10.0.26100.0, Microsoft.Windows.WDK.x64 NuGet 10.0.26100.6584. Получить официальный пакет с [NuGet](https://www.nuget.org/packages/Microsoft.Windows.WDK.x64/10.0.26100.6584), распаковать в отдельный выбранный временный каталог. Не требуется менять установленный SDK/WDK для ручной сборки; `WdkRoot` указывает на каталог `c` распакованного NuGet. Пример:

```powershell
.\build.ps1 -WdkRoot 'C:\Temp\wdk\c' -OutputDirectory 'C:\Temp\lab09-build'
```

Сценарий вызывает mc.exe, rc.exe, cl.exe /kernel /W4 /WX, link.exe /DRIVER /SUBSYSTEM:NATIVE, InfVerif, Inf2Cat и dumpbin. В выходном `package` получаются Lab09Mf.sys, Lab09Mf.inf и Lab09Mf.cat. Каталог генерируется, но **не подписывается**; отсутствие предупреждений Inf2Cat не является подписью и не подтверждает возможность загрузки. Установка/испытание допустимы только в отдельно согласованной Windows VM, в которой имеется законно подписанный и доверенный соответствующий пакет. Защиту хостовой ОС не изменять.

## Демонстрация и снятие (план, не запущено)

1. В одноразовой Windows 11 24H2+ VM с отдельным чистым NTFS-томом (например X:, не C:) убедиться, что подпись соответствует действующей политике ядра. Не отключать защиту хостовой ОС. При необходимости согласовать процедуру тестовой подписи только в отдельной VM с преподавателем.
2. Из повышенного PowerShell в VM: `pnputil /add-driver C:\Temp\lab09-build\package\Lab09Mf.inf /install`. Записать Published Name конкретного пакета (oemNN.inf) и удостовериться, что он не принадлежит другому устройству. При ошибке подписи **прекратить**, а не обходить проверку.
3. `fltmc filters`, `fltmc instances`: экземпляр не включается автоматически. Выполнить `.\test_vm.ps1 -IsolatedVmConfirmed -Volume X:`. Скрипт проверяет модель VM, отказывается от системного тома и существующих fixture-каталогов, выполняет load/attach, операции с созданными файлами, опрашивает System log, detach/unload и проверку после выгрузки. Сохраняет fixture для показа.
4. Показать Event Viewer → Windows Logs → System, источник Lab09Mf; время, ID, сообщение. Ожидаемые CREATE new.txt, CLEANUP new.txt, CREATE delete.txt и CLEANUP_DELETE_PENDING delete.txt; фактическое удаление delete.txt подтверждает Test-Path. Повторный open существующего файла и неуспешный CreateNew не создают CREATE. Подпапки и соседний каталог не создают CREATE. После unload нет события after.txt. Скрипт не выдаёт PASS при отсутствии требуемых событий.
5. Если скрипт не завершил выгрузку, в VM выполнить для данного экземпляра `fltmc detach Lab09Mf X:` и `fltmc unload Lab09Mf`; убедиться, что отсутствует в fltmc filters. Снять конкретный ранее зарегистрированный пакет `pnputil /delete-driver oemNN.inf /uninstall` (заменить на точный Published Name). Проверить статус и удаление пакета. Не удалять чужие пакеты, не применять force и не перезапускать хост.
6. Повторить установку/снятие в VM для проверки отсутствия зависаний. Снимки делать только по фактическому выполнению.

## Фактические проверки

Компиляция и линковка официальным WDK, INF VALID, Inf2Cat signability: Errors None, Warnings None, каталог создан, PE32+ x64 / Native, message resource и импорты FltMgr/ntoskrnl подтверждены. См. verification.txt. Драйвер не подписывался и не загружался, установка/снятие и события Windows не проверены runtime. На ПК есть только SDK и MSVC, WDK временно распакован из NuGet. Зарегистрированная выключенная VM Win11 для другого проекта не использовалась.

## Официальные источники

- [WDK NuGet](https://learn.microsoft.com/windows-hardware/drivers/install-the-wdk-using-nuget)
- [Minifilter INF](https://learn.microsoft.com/windows-hardware/drivers/ifs/creating-an-inf-file-for-a-minifilter-driver)
- [FltQueryInformationFile](https://learn.microsoft.com/windows-hardware/drivers/ddi/fltkernel/nf-fltkernel-fltqueryinformationfile)
- [IoAllocateErrorLogEntry](https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/nf-wdm-ioallocateerrorlogentry)
- [FltGetFileNameInformation](https://learn.microsoft.com/windows-hardware/drivers/ddi/fltkernel/nf-fltkernel-fltgetfilenameinformation)
- [System Event Log](https://learn.microsoft.com/windows-hardware/drivers/kernel/writing-to-the-system-event-log)
- [IO_ERROR_LOG_PACKET](https://learn.microsoft.com/windows-hardware/drivers/ddi/wdm/ns-wdm-_io_error_log_packet)
- [IRP_MJ_CLEANUP](https://learn.microsoft.com/windows-hardware/drivers/kernel/irp-mj-cleanup)
- [Filter altitudes](https://learn.microsoft.com/windows-hardware/drivers/ifs/load-order-groups-and-altitudes-for-minifilter-drivers)
