# Сборка и происхождение компонентов

## Windows

В исходниках лежат build.ps1, test.ps1 и package.ps1. Нужны MSVC x64 с Windows SDK, CMake 3.22+ и PowerShell. Внешних загрузок во время сборки нет. Генератор пресета — Visual Studio 17 2022. Для другой установленной версии используйте параметр -Generator с её полным именем. Для независимого контрольного расчёта нужен Python 3.9+.

```powershell
.\build.ps1
.\test.ps1
.\package.ps1
```

Результат сборки в build\win64\Release, архив и развёрнутая копия в dist. Скрипт упаковки не перезаписывает существующую версию. Для следующей укажите новую папку через -Destination. Для одной команды Release используйте `.\package.ps1 -Build`. Вне дерева исходников запускайте Verify-Windows.ps1.

## Windows x64 с LLVM-MinGW

В PATH нужны LLVM-MinGW UCRT для x86_64, CMake, Ninja, Python и PowerShell. Для сборки 1.1 использованы LLVM-MinGW 20250613, CMake 3.31.6 и Ninja 1.11.1.4. Скрипт проверяет обе конфигурации, повтор CSV и JSON, расчёт статистики, отрисовку и импорты PE.

```powershell
.\scripts\build-llvm.ps1
.\package.ps1 -Bin "$PWD\build\Release"
python tests/audit.py dist/VSEM-FrameLab dist/VSEM-FrameLab-Windows-x64.zip
```

Сборка и проверка MSVC доступны также в Windows CI. Для проверки на ПК нужен отдельный запуск стенда, см. [Windows.md](Windows.md). Автоматическая проверка пакета в CI не запрашивает права ETW.

## macOS

Для кросс-сборки Windows x64 добавьте LLVM-MinGW 20250613, Ninja, CMake и Python в PATH. Для нативной проверки ядра используйте Apple Clang с C++20.

```sh
sh scripts/cross-build.sh
cmake -S . -B build/native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/native
ctest --test-dir build/native --output-on-failure
python3 tests/independent.py build/native/FrameLab-CLI
```

## Версии и SHA-256

| Материал | Версия и лицензия | SHA-256 |
|---|---|---|
| [Исходный архив PresentMon](https://codeload.github.com/GameTechDev/PresentMon/tar.gz/refs/tags/v2.3.1) | v2.3.1, MIT, Intel. Используется часть PresentData | `30115fb58fce5283af54c61f0bf11a57619471d782723ed33b951860dfb3a391` |
| [Эталонная консоль x64](https://github.com/GameTechDev/PresentMon/releases/download/v2.3.1/PresentMon-2.3.1-x64.exe) | 2.3.1, MIT. Оригинал только для дополнительного теста | `364e5d98d4d134bd54dd25c22ed2ca2f4883f8bc3ed6502bee0c151e3436d30c` |
| [LLVM-MinGW, UCRT Windows x64](https://github.com/mstorsjo/llvm-mingw/releases/download/20250613/llvm-mingw-20250613-ucrt-x86_64.zip) | 20250613, Clang 20.1.7. Apache-2.0 с исключениями LLVM, mingw-w64 ZPL/PD и winpthreads MIT/BSD | `45145c035d9246e1de16f1873aa9afa863d93909f4a8f363e2eb38a04031d3c3` |
| [LLVM-MinGW, UCRT macOS universal](https://github.com/mstorsjo/llvm-mingw/releases/tag/20250613) | 20250613, Clang 20.1.7. Apache-2.0 с исключениями LLVM, mingw-w64 ZPL/PD и winpthreads MIT/BSD | `25f93d2ab2d75903a282cf2ec620caa175afbfc19f705767224d124892fecc76` |
| [CMake, wheel universal2](https://pypi.org/project/cmake/3.31.6/) | 3.31.6, BSD-3-Clause, обёртка Apache-2.0 | `da9d4fd9abd571fd016ddb27da0428b10277010b23bb21e3678f8b9e96e1686e` |
| [Ninja, wheel universal2](https://pypi.org/project/ninja/1.11.1.4/) | 1.11.1.4, Apache-2.0 | `b33923c8da88e8da20b6053e38deb433f53656441614207e01d283ad02c5e8e7` |
| [PowerShell для Mac arm64](https://github.com/PowerShell/PowerShell/releases/tag/v7.5.2) | 7.5.2, MIT. Сценарии проверки и упаковки | `a02d1d79589c71e8d35e458d90f085cfc1f0a688ebbea4dab8632187c057f7a1` |

В поставке есть тексты лицензий в licenses. Библиотека PresentData включена в исходники под third_party/pm. Изменения для переносимости и безопасности включают явные константы GUID и inline-дескрипторы, совместимые определения TDH/ETW по заголовкам Windows, проверку размеров при декодировании, ограничение обработки ошибок на границе callback, счётчик ошибок, отключение лишней обработки метаданных и имён процессов в реальном времени, удаление функции остановки по чужому имени. Сборщик использует только свои дескрипторы. Приложение не требует PresentMon Service или отдельного EXE PresentMon. Копия эталона хранится вне основного дистрибутива.

Собственный код разделён на движок и форматы (analysis, evidence, io), клиент и IPC (client, win.hpp), живой сбор и системные события (collector, system), оконную часть (gui, view), CLI (cli) и стенд (tests/bench.cpp). Флаг StartupDiscard в PresentData отмечает принудительную очистку очереди при первой синхронизации. В версии 1.1.1 вся стартовая очередь помечается до удаления зависимых событий, ожидание FrameId ограничено общим таймаутом очереди, а при остановке ETW учитываются итоговые счётчики потерь.

В 1.1.4 сборщик FrameLab отключает в PresentData два необязательных механизма. Он сам забирает готовые события Present из очереди и не подписывается на события запуска и остановки процессов. Жизненный цикл игры и клиента проверяется по дескрипторам Windows. Уведомления о передаче пакетов клиенту через именованный канал по-прежнему активны. Для остальных потребителей PresentData значения параметров по умолчанию сохранены.
