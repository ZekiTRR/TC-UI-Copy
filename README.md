# TC Clone — косметический порт интерфейса Total Commander 11.58.1

Нативный C++/Win32 проект (MSVC, CMake), без Qt и без MinGW/UCRT-библиотек.

Оригинал: <img width="1094" height="797" alt="image" src="https://github.com/user-attachments/assets/4c9b9a7c-6ae3-49bd-bea9-9a9a992e3346" />

Реализация: <img width="1094" height="797" alt="image" src="https://github.com/user-attachments/assets/f121d9d6-e678-4207-931e-9d5198dcc862" />
(на данный момент не поддерживается переход по директориям)

## Сборка

> Проект сейчас не расчитан на "скопировал, скомпилировал, запустил". Релизов пока не будет 
> Но вы можете собрать его сами, если у вас установлена Visual Studio (cl.exe, cmake, ninja)

```bat
build.bat
```

`build.bat` вызывает `vcvars64.bat` из установленной Visual Studio и собирает
Release через CMake (`-A x64`). Результат: `build\Release\TCClone.exe`.


## Что уже реализовано

- Главное окно с нативным меню (Help прижат вправо, как в TC), все пункты меню
  сняты с живого HMENU Total Commander 11.58.1, включая горячие клавиши,
  check/disabled-состояния и подменю. Пункты меню отрисовываются owner-draw:
  иконки, сокращения, разделители, подсветка, «радио»-квадрат активного режима.
- Горизонтальный и вертикальный button bar: парсинг формата `.bar`,
  0-based индексы иконок WCMICONS.DLL, pressed/hover, разделители, подсказки
  из `TOTALCMD.INC`.
- Две файловые панели:
  - drive combo с иконкой диска и меню дисков;
  - метка тома и свободное место (`[_none_]  NN k of NN k free`);
  - tab-строка `c:\*.*` с активным/неактивным цветом;
  - заголовки колонок Name/Ext/Size/Date/Attr с сортировкой и стрелкой;
  - список файлов с shell-иконками, размерами, датой/временем, атрибутами;
  - статусная строка TC-формата, активное/неактивное выделение;
  - свёрнутый скроллбар Windows 11 с перетаскиванием;
  - базовая навигация: Enter/двойной клик, Backspace, Up/Down/Home/End/
    PgUp/PgDn, колесо, Tab между панелями, история Back/Forward.
- Command line: путь активной панели, EDIT с синей рамкой фокуса, Enter
  переходит в каталог/запускает файл.
- Function key bar: F3 View … Alt+F4 Exit.
- Перетаскиваемый сплиттер и фиксированная вертикальная панель кнопок.
- Стартовые каталоги читаются из `wincmd.ini` (`[left] path`, `[right] path`).
- Все размеры/цвета сняты с оригинала при 96 DPI.

## Извлечённые ресурсы и иконки

Всё лежит в `assets/` и воспроизводимо скриптами из `tools/`.

| Каталог | Содержимое |
|---|---|
| `assets/wcmicons/` | все 87 групп WCMICONS.DLL: 522 PNG (16/24/32), 87 ICO, контактные листы, manifest |
| `assets/wcmicon2/` | все 87 групп WCMICON2.DLL: 348 PNG (16/24/32/48), 87 ICO, manifest |
| `assets/tc_exe/` | 62 группы иконок (210 PNG + 62 ICO), 20 курсоров, 115 BITMAP из TOTALCMD64.exe |
| `assets/maps/` | command→icon (594 команды, 230 с иконками), menu→icon (131 пункт), полное дерево меню |

Скрипты:

- `tools/extract_wcmicons.py` — WCMICONS.DLL / WCMICON2.DLL (0-based индексы,
  `idxNNN_idRRR`, native sizes, ICO, manifest, contact sheets).
- `tools/extract_tc_exe_resources.py` — TOTALCMD64.exe: GROUP_ICON, ICON,
  GROUP_CURSOR, CURSOR, BITMAP, MAINICON.
- `tools/build_icon_maps.py` — TOTALCMD.INC + WCMICONS.INC + дамп меню →
  `command_icon_map`, `menu_icon_map`, `menu_tree`.

`IconLib` сначала использует `WCMICONS.DLL` рядом с exe, а при её отсутствии
загружает `assets/wcmicons/idxNNN_idRRR.ico`.
