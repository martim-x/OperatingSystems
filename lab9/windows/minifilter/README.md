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

## Фактическое испытание (27.12.2026)

Практическая работа уровня 9–10 подтверждена в отдельной копии Windows 11 (гостевая сборка 26200, VirtualBox) с выделенным тестовым томом X:; защита и ядро рабочей ОС не изменялись. На хосте выполнена только сборка неподписанного пакета, WDK `/W4 /WX` и статический анализ, INF VALID и Inf2Cat без ошибок/предупреждений; см. [verification.txt](verification.txt). Внутри клона тестовый пакет подписан, подпись и каталог проверены, PnP зарегистрировал oem5.inf.

- `fltmc load Lab09Mf` и явный `fltmc attach Lab09Mf X:` завершились 0. До attach экземпляров нет.
- В 20:11:11 пять записей источника Lab09Mf (RecordId 793–797): CREATE new.txt, два CLEANUP new.txt, CREATE delete.txt и CLEANUP delete.txt. Повторный open и ошибка CreateNew не дублируют CREATE; фактическое удаление `delete.txt` независимо подтверждено и не выводится из CLEANUP.
- Контрольные файлы в подкаталоге и соседнем каталоге действительно созданы, но соответствующих событий нет. Дополнительный диагностический ID 2307 не наблюдался; он не требуется по методичке и не является обязательным критерием.
- `fltmc detach/unload` и `pnputil /delete-driver oem5.inf /uninstall` завершились 0; первоначальный расширенный сценарий не прошёл необязательную проверку 2307 и остановился на проверке оставшейся отключённой службы. При финальном контроле проверена точная идентичность, SCM `STATE=1 STOPPED`, `sc delete` SUCCESS (0), запрос службы 1060, запись реестра отсутствует. Фильтр, altitude и пакет отсутствуют, после выгрузки новый контрольный файл не порождает событий. Исходные доказательства не изменены. Итог `LAB09_MF_WINDOWS_ASSIGNMENT_ACCEPTANCE_PASS`, exit 0. Клон штатно выключен.

Оригинальные CSV, обе EVTX до/после снятия и фактические транскрипты: [evidence/README.md](evidence/README.md). Обе EVTX прочитаны независимо, совпадают пять записей. Дубликат CSV не сохранён. Основной отчёт Windows включает реальные снимки установки, привязки, System Event Log и полного снятия; новый единый сценарий не выдаётся за повторный запуск.

## Повторная демонстрация

Только в отдельной одноразовой Windows VM со снимком и выделенным чистым тестовым NTFS-томом, никогда на хосте или рабочем системном томе. Убедиться, что подпись соответствует действующей политике ядра; для тестовой подписи использовать исключительно вручную подготовленный и доверенный сертификат гостевой системы. Не отключать защиту хостовой ОС, не изменять существующие чужие пакеты. При ошибке подписи остановиться. Скрипт `test_vm.ps1` является единым сценарием для повторения; точное подтверждение изолированной VM и идентичности тестового тома необходимо до запуска. Не использовать повторно каталоги предыдущего прогона и не запускать без согласования преподавателя/владельца стенда.

Единый `test_vm.ps1` выполняет в гостевой ОС подпись свежих копий, создание и подпись каталога, проверку подписи, установку и загрузку, attach, реальные файловые операции, проверку журнала, обязательное снятие, отдельную проверку SCM и экспорт доказательств. Для воспроизводимости в скрипте закреплены точные SHA-256 исходного неподписанного пакета из подтверждённого прогона и 19 файлов SDK/WDK (SignTool и Inf2Cat со штатными зависимостями). Новый пакет или инструменты с иными хэшами не допускаются автоматически; сверить новую сборку отдельно. Скрипт не копирует ключи, не форматирует диски, не меняет BCD/Secure Boot, сертификаты или ACL и не перезапускает систему. Тестовый режим и доверие сертификату заранее настраиваются только в отдельно согласованной гостевой ОС.

В повышенном Windows PowerShell 5.1 **в проверенном клоне**, после независимой сверки UUID выделенной VM, UniqueId тома и SerialNumber диска с конфигурацией стенда, выполнить (значения в угловых скобках заменить фактическими, а не угадывать):

```powershell
.\test_vm.ps1 -IsolatedVmConfirmed `
    -ExpectedVmUuid '<UUID согласованного клона>' -Volume X: `
    -ExpectedVolumeUniqueId '<UniqueId выделенного тома>' `
    -ExpectedDiskSerial '<SerialNumber выделенного диска>' `
    -PackageDirectory 'D:\package' -ToolsRoot 'D:\tools' `
    -TestCertificateThumbprint '<thumbprint доверенного тестового сертификата>'
```

В `D:\package` размещается точная неподписанная тройка SYS/INF/CAT из подтверждённой сборки; `D:\tools\sign` и `D:\tools\cat` содержат официальные инструменты и зависимости из таблицы хэшей в скрипте. Носитель входных файлов может быть read-only: рабочие копии создаются отдельно. Доказательства сохраняются в новой папке `X:\Lab9Evidence-<guid>`; отсутствие требуемых записей/ошибка снятия не дают PASS. Критерии: CREATE 2305 exactly once для нового имени, CLEANUP 2306; отсутствие ложных событий, фактическое удаление, после снятия нет регистрации. 2307 — необязательная диагностика. Финальный результат `LAB09_MF_WINDOWS_ASSIGNMENT_ACCEPTANCE_PASS` и код 0.

Проверка нового объединённого сценария: Windows PowerShell 5.1 parser, офлайн-тесты native stderr с exit 0 и отклонения exit 7, копирование точных байтов из read-only входа и отказ перезаписи, статическая проверка отсутствия мутаций конфигурации безопасности/форматирования — пройдены. Объединённый скрипт **не запускался повторно с драйвером**, фактические runtime результаты выше относятся к исходной серии проверок. SHA-256 сценария с окончаниями строк LF: `A9C926D05FCCAB7520CD1A7DEB9727964078F08D7658FDE759BB001BE926490B`.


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
