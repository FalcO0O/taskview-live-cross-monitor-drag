# Task View Live Cross-Monitor Drag

[Windhawk](https://windhawk.net/) mod for Windows 11 (`@include explorer.exe`, v1.0.0) that lets you drag window thumbnails across monitors in Task View (`Win + Tab`) with a live floating DWM thumbnail preview and instant in-place grid refresh. Supports normal, maximized, and minimized windows.

## Files

`taskview-live-cross-monitor-drag.wh.cpp` (mod source), `taskview-move-helper.cpp` (optional elevated helper; `taskview-move-helper.exe` is gitignored), `install-helper.ps1` / `uninstall-helper.ps1` (Scheduled Task scripts), `LICENSE` (MIT).

## Mod Installation

1. In Windhawk, click **Create a new mod**, replace the template with `taskview-live-cross-monitor-drag.wh.cpp`, click **Compile mod**, and enable it.
2. Disable **Fancy Task View Cross-Monitor Drag** if installed to avoid conflicting drag handlers.

## Optional Elevated Helper

UIPI prevents non-elevated `explorer.exe` from moving elevated windows. Skip this section if you do not need that; non-elevated windows still work normally.

1. Place `taskview-move-helper.exe` next to `install-helper.ps1` and `uninstall-helper.ps1`. Download it from [GitHub Releases](https://github.com/FalcO0O/taskview-live-cross-monitor-drag/releases) or build it with Windhawk's `clang++.exe` (`-target x86_64-w64-mingw32` is required because it defaults to 32-bit):

```powershell
& "C:\Program Files\Windhawk\Compiler\bin\clang++.exe" `
  -target x86_64-w64-mingw32 -O2 -std=c++17 -municode -mwindows -static -Wall -Wextra `
  "taskview-move-helper.cpp" -luser32 -ladvapi32 -o "taskview-move-helper.exe"
```

2. From an **Administrator PowerShell**, run `install-helper.ps1` (keep `taskview-move-helper.exe` at this path and `UseElevatedHelper` enabled in Windhawk). Run `uninstall-helper.ps1` before overwriting the `.exe` or to uninstall (stops/removes the task and terminates running `taskview-move-helper` processes):

```powershell
powershell -ExecutionPolicy Bypass -File "C:\path\to\install-helper.ps1"
powershell -ExecutionPolicy Bypass -File "C:\path\to\uninstall-helper.ps1" # update / uninstall
```

`install-helper.ps1` registers and starts `TaskViewLiveMoveHelper` at logon with `RunLevel Highest` and no UAC prompt (battery allowed, no time limit, single instance, up to 3 restarts on failure).

## Settings

| Setting | Default | Description |
| :--- | :--- | :--- |
| `EnableMovement` | `true` | Enable cross-monitor thumbnail dragging. |
| `ShowDragPreview` | `true` | Show a live floating DWM thumbnail while dragging. |
| `RefreshMode` | `live` | Post-drop update: `live` (in-place refresh), `reopen` (close/reopen fallback), `close` (close Task View), or `stay` (keep open, no refresh). |
| `GeometryChoice` | `proportional` | Sizing on unremembered monitors: `proportional`, `pixels`, or `dpi`. |
| `KeepEdgeAlignment` | `false` | Preserve nearest-edge alignment on the destination monitor. |
| `RememberPerMonitorGeometry` | `true` | Restore per-monitor window position and size. |
| `AllowMaximized` | `true` | Move maximized windows and re-maximize them on the destination display. |
| `UseElevatedHelper` | `true` | Forward elevated window moves to `taskview-move-helper.exe` when running. |

## Helper Security

`taskview-move-helper.exe` listens on `\\.\pipe\TaskViewLiveMoveHelper_<sessionId>`, rejects remote clients (`PIPE_REJECT_REMOTE_CLIENTS`), limits SDDL access to `SYSTEM`, `Administrators`, and the current user at Medium integrity (`S:(ML;;NW;;;ME)`), and verifies clients run in the same session from `<Windows>\explorer.exe`. It requires elevation, enforces a single instance per session, accepts only fixed-size binary requests, and only moves/resizes top-level, unowned, visible windows (excluding `XamlExplorerHostIslandWindow`) clamped to the destination work area.

## Compatibility & Limitations

- Tested on **Windows 11 26H2** (`twinui.pcshell.dll` `10.0.26100.9949`).
- If a Windows update breaks in-place refresh, switch `RefreshMode` to `reopen`.
- Virtual desktop assignments remain unchanged; without the helper, elevated windows stay on their current monitor.

## License

MIT License — see [LICENSE](LICENSE). Created by [FalcO0O](https://github.com/FalcO0O).
