# Afterglow для Windows

На Linux Afterglow работает на Quickshell. На Windows его нет, поэтому здесь небольшой хост на Qt 6 и C++ (`afterglow.exe`). Он запускает **тот же QML**, что и на Linux, а модули Quickshell, которые использует приложение, реализует сам:

| Quickshell / Linux | Windows |
|---|---|
| `Quickshell`, `Singleton`, `ShellRoot`, `Variants`, `ColorQuantizer` | `src/qs_core.cpp` |
| `Quickshell.Io`: `Process`, `SplitParser`, `StdioCollector`, `FileView`, `JsonAdapter`, `IpcHandler` | `src/qs_io.cpp`, `qml/Process.qml` |
| `FloatingWindow`, размытие через `BackgroundEffect` | `qml/FloatingWindow.qml` + акрил DWM (`src/win_effects.cpp`) |
| `PanelWindow` + wlr-layer-shell (подсветка краёв) | `qml/PanelWindow.qml`: прозрачное окно поверх всех, не перехватывает клики |
| `Quickshell.Widgets.ClippingRectangle` | `qml/ClippingRectangle.qml` |
| MPRIS (D-Bus) | системные медиасессии Windows (GSMTC), `src/qs_mpris.cpp` |
| cava + PipeWire | `afterglow.exe --spectrum N`: WASAPI loopback, вывод в формате cava (`src/spectrum.cpp`) |
| Hyprland | заглушки; окно и монитор берутся у самого окна Qt |
| `sh -c` (du, find, curl, ls -t…) | `fsutil.py` (общий для Linux и Windows) |

## Сборка

Нужны Visual Studio 2022 Build Tools (C++), CMake, Python 3, Qt **6.11 или новее** (msvc2022_64: qtmultimedia, qt5compat, qtshadertools, qtimageformats) и yt-dlp. Старые версии не подойдут: QML использует `Rotation.distanceToPlane`.

```powershell
winget install Microsoft.VisualStudio.2022.BuildTools Kitware.CMake Ninja-build.Ninja Python.Python.3.12 yt-dlp.yt-dlp
```

Qt удобнее всего поставить онлайн-установщиком с qt.io. Потом сборка:

```powershell
.\windows\build.ps1
```

Скрипт сам находит Qt в `C:\Qt\6.*\msvc2022_64` (или берёт путь из `-Qt <путь>`), собирает проект и кладёт рядом с exe рантайм Qt (`windeployqt`) и QML приложения (`shell\`). Результат: `windows\build\afterglow.exe`.

## Запуск

```powershell
.\windows\build\afterglow.exe
```

- `afterglow.exe glow | lyrics | toggle | next | previous | quit` — команды запущенному Afterglow; повторный запуск без аргументов поднимает окно.
- `afterglow.exe --debug` — вывод QML и помощников в консоль, из которой запущено.
- `afterglow.exe --shell-dir <папка>` — взять QML из другой папки (например, прямо из репозитория). Хост запишет туда файл `qmldir`; он есть в `.gitignore`, и Quickshell его не использует.

Файлы лежат там, куда их по привычным переменным XDG направляет хост:

| Linux | Windows |
|---|---|
| `~/.config/afterglow` (config.json, spotify.json) | `%APPDATA%\afterglow` |
| `~/.local/share/afterglow` (история, очередь, лайки, `lyrics\`) | `%APPDATA%\afterglow` |
| `~/.cache/afterglow` (клипы, звук, обложки) | `%LOCALAPPDATA%\afterglow` |

Переменные окружения:

- `AFTERGLOW_BLUR=acrylic|mica|blur|none` — стекло окна;
- `AFTERGLOW_PYTHON` — путь к Python, если нужен не тот, что в `py` / `python`;
- `QSG_RHI_BACKEND=d3d11` — рисовать через Direct3D вместо OpenGL.

## Отличия от Linux

- **Плееры** приходят из медиасессий Windows (то, что видно в системном всплывающем окне громкости). Сессии не сообщают адрес страницы и ID трека, поэтому:
  - вкладки браузера определяются как «Chrome», «Edge», «Firefox», а не как YouTube или VK;
  - Spotify-трек из очереди Afterglow сверяется с тем, что играет, по названию.
- **Громкость** чужих плееров не регулируется: у медиасессий её нет. Громкость своего плеера Afterglow работает как раньше.
- **Подсветка** следует за окном: светит на мониторе с окном Afterglow, пока окно не свёрнуто, и прячется под полноэкранными приложениями (если не включено `glowAboveFullscreen`).
- **Spotify без окна**: spotifyd под Windows не проверялся. Если устройств Spotify нет, Afterglow открывает приложение Spotify через `spotify:`.
