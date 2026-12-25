# Кадр by Nik

Локальный редактор скриншотов для Windows x64. Резервная копия сборки от 12 декабря 2026 года из Kadr-by-Nik-updated.zip. Версия в ресурсах Windows: 1.0.0.0.

## Запуск

Скачайте [Kadr.exe](./Kadr.exe) и запустите его из постоянной папки. При первом запуске открываются настройки и включается автозапуск для текущего пользователя. Горячая клавиша по умолчанию — Ctrl+Shift+F8. [Подробная инструкция](./source/README.txt).

Для проверки скачанного файла выполните в PowerShell `Get-FileHash .\Kadr.exe -Algorithm SHA256` и сравните результат с [SHA256SUMS](./SHA256SUMS).

## Сборка из исходников

Для Visual Studio с поддержкой C++20, Windows SDK и CMake 3.20 или новее:

```powershell
cmake -S source -B build -A x64
cmake --build build --config Release
```

Готовый EXE сохранён без пересборки. В [CHANGES.txt](./CHANGES.txt) — заметки и результаты тестирования из исходного архива, в [quality.cpp](./quality.cpp) — отдельная проверочная программа, в [changes.patch](./changes.patch) — изменения предыдущей сборки.