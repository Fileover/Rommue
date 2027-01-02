# Rommue

A ROM set manager in the [Blood](https://github.com/anomalyco/blood) language, modelled on
[Romulus](https://romulus.dats.site/): same views, same navigation, same scan/fix workflow.

## Status

| Area | State |
|---|---|
| Profiles, Scanner, Builder, Statistics, Settings, Help | Working |
| Navigator, Updater | Buttons shown, disabled |
| Community | Not included |
| Linux x86-64 | Built and exercised |
| macOS 15+ Apple Silicon | Built, tested and packaged as `Rommue.app`. Intel is cross-compiled (`--universal`) and untested |
| Windows 10/11 x86-64 | **Not verified.** Compiles to Windows LLVM IR; never linked or run there. Blood itself calls Windows experimental |

## Build on Windows

Requirements:

- Clang 16+ and `lld-link` (LLVM)
- Visual Studio Build Tools with the C++ desktop workload and a Windows SDK
- [7-Zip](https://www.7-zip.org/), used at run time for 7z/RAR and for writing archives
- Blood **0.0.30** (the version pinned in `workspace.blood`)

```powershell
irm https://raw.githubusercontent.com/anomalyco/blood/HEAD/tools/install/install.ps1 -OutFile install.ps1
powershell -ExecutionPolicy Bypass -File .\install.ps1 -Version 0.0.30
# open a new window, then in this folder:
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

## Build on macOS

Requirements:

- Apple Silicon Mac with macOS 15 or newer and Xcode Command Line Tools 16.3+ (`xcode-select --install`)
- [7-Zip](https://www.7-zip.org/), used at run time for 7z/RAR and for writing archives: `brew install sevenzip`
- Blood, installed with its official script below; `blood` then uses the version pinned in `workspace.blood`

```sh
curl -fsSL https://raw.githubusercontent.com/anomalyco/blood/HEAD/tools/install/install.sh | sh
export PATH="$HOME/.blood/bin:$PATH"   # add this line to ~/.zshrc to keep it
./build-macos.sh                       # dist/Rommue.app, dist/rommue-cli, dist/Rommue-macos.zip
./build-macos.sh --universal           # also includes an Intel build (cross-compiled, untested)
blood test
```

The app is signed ad hoc, so it runs on the Mac that built it. To give it to others, set
`CODESIGN_IDENTITY` to a Developer ID identity before building, then notarize the zip.
`Rommue.app` keeps its data in `~/Library/Application Support/Rommue`.

## Build on Linux

Clang 16+, 7-Zip and the development packages required by Blood's `pkg/ui` (Wayland, XCB,
xkbcommon, FreeType, HarfBuzz, fontconfig, D-Bus, Vulkan, wgpu-native).

```sh
blood build gui.main -o dist/rommue
blood build romcli.main -o dist/rommue-cli
blood test
```

Linux has no native file dialog in `pkg/ui`: Rommue asks for the path in its own dialog.

## Use

1. **Profiles** > *Import DAT* (Logiqx XML, MAME `-listxml`, software list or clrmamepro), or drop
   `.dat`, `.xml`, `.zip`, `.rar` or `.7z` files on the Profiles screen (Windows).
2. Select the profile > *Load selected profiles* (or double-click it).
3. **Scanner** > *Scan* > *Add folder* > *Start*.
4. Review the log, then *Apply fixes*.

Replaced and unneeded archives are moved to the backup folder, never deleted. A folder that holds
the backup or data folder is skipped by the scan. *Rebuild from path* takes missing ROMs from
another folder and does not modify the files there. Run the first fix on a copy of your collection.

Tables fill the window on any screen ratio. *Row density* at the bottom of the sidebar picks
Dense, Normal or Roomy rows; wide windows add more Profiles columns, and Profiles columns can be
dragged to resize. Both are saved in `library.json`.

Data folder, first match wins: `--data DIR`, `ROMMUE_DATA`, `~/Library/Application Support/Rommue` when
running from a macOS app bundle (`Rommue.app`), or a portable `data` folder next to the executable
(`<exe_dir>/data`).

Command line:

```text
rommue-cli [--data DIR] import <dat-file>
rommue-cli [--data DIR] list
rommue-cli [--data DIR] scan <profile> [rom-folder...]
rommue-cli [--data DIR] fix <profile> [rom-folder...]
```

Offscreen screenshots, to check a layout without opening a window:

```sh
dist/rommue --data DIR --view scanner --size 2560x1080 --snap scanner-ultrawide.png
```

`--view` is `profiles`, `scanner`, `builder` or `statistics`; `--dialog settings|help|scan` opens a
dialog; `--theme light` switches the theme.

### Layout snapshots

`gui/layout_snapshot_tests.blood` draws each view without a window at 1024x768, 1440x900, 1920x1080
and 2560x1080 and compares where its parts land with `gui/testdata/layout-<os>.txt`. There is one
file per OS (macOS, Windows, Linux), because text metrics differ and macOS keeps a title strip. It
also checks rules that hold everywhere: nothing outside the window, the status bar on one line at
the bottom, tables filling the height, the sidebar rail below 1200 pt, sets above ROMs.

When a layout change is intended, accept it and commit the file:

```sh
ROMMUE_UPDATE_SNAPSHOTS=1 blood test -k layout
```

A failed run writes what it drew to `gui/testdata/layout-<os>.actual.txt`; CI uploads it as the
`layout-snapshot-<target>` artifact, so a Windows or Linux snapshot can be updated from a Mac.

## Layout and replacing the interface

```text
core/  namespace rom     DAT parsing, hashing, archives, scan, fix, DAT builder, storage
app/   namespace app     screens, messages and effects; no widget toolkit
gui/   namespace gui     desktop shell on PoraUI and Blood's pkg/ui, plus native file dialogs
cli/   namespace romcli  text adapter over the same contract
```

Dependencies point one way: `gui`/`cli` > `app` > `core`. A new interface is a new package that:

1. creates the state with `app.new_state(data_dir)`;
2. draws `app.screen(state)` and asks for grid rows with `app.row(state, table, i)`;
3. sends `app.Msg` values to `app.update(mut state, msg)`;
4. carries out `app.take_effects(mut state)` (file pickers, clipboard, open folder);
5. sends `.Tick` while `app.busy(state)`.

`app.type_text` applies typed text without needing system services, for toolkits whose event
callback cannot use them. To switch the window toolkit, replace `gui/` and leave the rest.

[blood-native](https://github.com/lassejlv/blood-native) was not used: it lacks tables, selection,
images, menus, multiple windows and background work, all of which this interface needs.

## Not implemented

- CHD/disk entries
- Merged file mode
- TorrentZip and Torrent7z output
- ROM header skipping
- Romcenter and OfflineList DATs
- Scan hash cache (every scan reads the files again)

## Credits

Rommue is modelled on [Romulus](https://romulus.dats.site/) by F0XHOUND. The original Delphi
source is archived at [yonailo/romulus](https://github.com/yonailo/romulus). Rommue copies no code
or assets from it.
