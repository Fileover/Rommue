# Rommue

A ROM set manager in the [Blood](https://github.com/anomalyco/blood) language, modeled on
[Romulus](https://romulus.dats.site/): same views, same navigation, same scan/fix workflow.

The desktop GUI on this branch uses [PoraUI](https://github.com/Porabuild/PoraUI) (`v0.4.0`) on
Blood **0.0.28**, starting in Dark + BloodRed with a live Light/Dark theme toggle in the sidebar.

## Status

| Area | State |
|---|---|
| Profiles, Scanner, Builder, Statistics, Settings, Help | Working |
| Navigator, Updater | Buttons shown, disabled |
| Community | Not included |
| Linux x86-64 | Built and verified in GitHub Actions CI |
| Windows 10/11 x86-64 | Built and verified in GitHub Actions CI (native Win32 COM file dialogs) |

## Build on Windows

Requirements:

- Clang 16+ and `lld-link` (LLVM)
- Visual Studio Build Tools with the C++ desktop workload and a Windows SDK
- [7-Zip](https://www.7-zip.org/), used at run time for 7z/RAR and for writing archives
- Blood **0.0.28** (the version pinned in `workspace.blood`)

```powershell
irm https://raw.githubusercontent.com/anomalyco/blood/HEAD/tools/install/install.ps1 -OutFile install.ps1
powershell -ExecutionPolicy Bypass -File .\install.ps1 -Version 0.0.28
# open a new window, then in this folder:
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

On Windows, Rommue uses a local Win32 COM shim (`gui/native/dialogs_win.c`) for native file and
folder dialogs instead of `ui.desktop` to avoid upstream Blood issue `#214`.

## Build on Linux

Clang 19+, 7-Zip and the development packages required by Blood's `pkg/ui` (Wayland, XCB,
xkbcommon, FreeType, HarfBuzz, fontconfig, D-Bus, Vulkan, wgpu-native).

```sh
blood pkg fetch
blood load .
blood check
blood test
blood build gui.main -o dist/rommue
blood build romcli.main -o dist/rommue-cli
```

Linux has no native file dialog shim here: Rommue asks for the path in its built-in dialog.

## Headless Screenshot Verification

`rommue` supports offscreen rendering via `poraui.capture`:

```sh
dist/rommue --data ./sample-data --theme dark --view profiles --snap profiles-dark.png
dist/rommue --data ./sample-data --theme light --view profiles --snap profiles-light.png
dist/rommue --data ./sample-data --theme dark --view scanner --snap scanner-dark.png
dist/rommue --data ./sample-data --theme dark --view builder --snap builder-dark.png
dist/rommue --data ./sample-data --theme dark --view statistics --snap statistics-dark.png
dist/rommue --data ./sample-data --theme dark --dialog settings --snap settings-dark.png
```

## Use

1. **Profiles** > *Import DAT* (or drag and drop `.dat`, `.xml`, `.zip`, `.rar`, or `.7z` files onto the Profiles screen). Columns in the Profiles table can be dragged to resize and their widths are saved automatically.
2. Select the profile > *Load selected profiles* (or double-click it).
3. **Scanner** > *Scan* > *Add folder* > *Start*.
4. Review the log, then *Apply fixes*.

Replaced and unneeded archives are moved to the backup folder, never deleted. A folder that holds
the backup or data folder is skipped by the scan. *Rebuild from path* takes missing ROMs from
another folder and does not modify the files there. Run the first fix on a copy of your collection.

Data folder, first match wins: `--data DIR`, `ROMMUE_DATA`, or a portable `data` folder next to
the executable (`<exe_dir>/data`).

Command line:

```text
rommue-cli [--data DIR] import <dat-file>
rommue-cli [--data DIR] list
rommue-cli [--data DIR] scan <profile> [rom-folder...]
rommue-cli [--data DIR] fix <profile> [rom-folder...]
```

## Layout

```text
core/  namespace rom     DAT parsing, hashing, archives, scan, fix, DAT builder, storage
app/   namespace app     screens, messages and effects; no widget toolkit
gui/   namespace gui     PoraUI desktop adapter + local file dialog shim
cli/   namespace romcli  text adapter over the same contract
```

Dependencies point one way: `gui`/`cli` > `app` > `core`.

## Not implemented

- CHD/disk entries
- Merged file mode
- TorrentZip and Torrent7z output
- ROM header skipping
- Romcenter and OfflineList DATs
- Scan hash cache (every scan reads the files again)
