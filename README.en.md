# MemSweep

[简体中文](README.md) | English

A lightweight memory cleaner for Windows. Open it, click one button, done. There is nothing to configure.

![MemSweep window](docs/screenshot.png)

> The user interface and command-line output are currently in Simplified Chinese only. The button reads "Clean now".

## Highlights

- **Simple**: a single button, with a plain one-line summary of how your memory is doing
- **Small**: one executable under 1 MB, no installer, no third-party libraries
- **Unobtrusive**: no network access, no autostart, no settings in the registry; closing the window exits the program
- **Transparent**: a small codebase, with every step documented in [How it works](#how-it-works)
- **Command-line version**: run individual steps and see the result of each one

## Download

Get `MemSweep.exe` from the [latest release](https://github.com/yyddy6/MemSweep/releases/latest) and run it. The command-line version, `memsweep-cli.exe`, is available there too.

## Requirements

- 64-bit Windows 10 (version 1703 or later) or Windows 11
- Administrator rights, which the underlying system calls require

> So far it has only been tested on Windows 11.

## Usage

### GUI

Run `MemSweep.exe`, accept the administrator prompt, and click the button.

The ring turns orange at 80% usage and red at 90%. The card on the right shows how much memory was freed. If it turns red, some steps did not succeed; use the command-line version to find out which.

### Command line

Cleaning must be run from an elevated terminal:

```bat
memsweep-cli status                            Show memory usage
memsweep-cli list                              List all cleaning steps
memsweep-cli clean                             Run the default steps
memsweep-cli clean working-sets,standby-low    Run only the given steps
```

Exit codes: `0` success, `1` one or more steps failed, `2` invalid arguments.

## Building

Install a 64-bit [MinGW-w64](https://www.mingw-w64.org/) toolchain (GCC with C++17 support), add its `bin` directory to `PATH`, then run this in the project directory:

```bat
.\build.bat
```

`MemSweep.exe` and `memsweep-cli.exe` are written to `build\`. Close any running copy of MemSweep before rebuilding.

The application icon is included in the repository. To change it, edit and run `python tools\make_icon.py`. The window size is controlled by `kZoom` near the top of `src/main.cpp`.

## How it works

MemSweep enables the `SeProfileSingleProcessPrivilege` and `SeIncreaseQuotaPrivilege` privileges, then runs the steps below in order. The GUI runs only the steps that are on by default.

| Step | CLI name | Default | What it does | Implementation |
|---|---|:---:|---|---|
| Empty working sets | `working-sets` | On | Moves process pages out of physical memory; accounts for most of the drop in usage | `NtSetSystemInformation(0x50)`, command 2 |
| Trim system file cache | `file-cache` | On | Releases file data cached by the system | `NtSetSystemInformation(0x51)` |
| Flush volumes | `flush-volumes` | On | Writes pending data to disk | `FlushFileBuffers` on each local fixed drive |
| Write modified pages | `modified-pages` | Off | Writes modified memory pages to disk; slower | `NtSetSystemInformation(0x50)`, command 3 |
| Purge standby list | `standby` | Off | Discards the entire standby cache; aggressive | `NtSetSystemInformation(0x50)`, command 4 |
| Purge low-priority standby list | `standby-low` | On | Discards only less important cached pages | `NtSetSystemInformation(0x50)`, command 5 |
| Reconcile registry cache | `registry-cache` | On | Reclaims memory used by the registry | `NtSetSystemInformation(0x9B)` |
| Combine identical pages | `combine-pages` | On | Keeps a single copy of identical memory pages | `NtSetSystemInformation(0x82)` |

## Limitations

- Cleaning does not reduce the memory your programs actually need. Pages that were moved out must be brought back when used again, so you may notice a brief slowdown, and usage will gradually climb again.
- It cannot fix memory leaks or a lack of physical memory. Close heavy programs or add more RAM instead.
- These uses of `NtSetSystemInformation` are undocumented, and future versions of Windows may change how they behave.

## FAQ

**Why does it need administrator rights?**
Emptying the working sets of other processes and trimming the system cache require system privileges. Without them, those steps fail.

**Can I lose data?**
MemSweep does not terminate processes, and it does not modify or delete your files.

**Should I run it regularly?**
No. Windows manages memory well on its own. It is most useful when memory is tight and you are about to open something large.

**Why does Windows say "Unknown publisher"?**
The program is not digitally signed. If that concerns you, review the source and build it yourself.

## Project layout

```
src/cleaner.*   Cleaning core, shared by the GUI and CLI
src/main.cpp    GUI
src/cli.cpp     Command-line version
res/            Icon, manifest, version information
tools/          Icon generator
docs/           Images used in the documentation
```

## Contributing

Issues and pull requests are welcome. When reporting a problem, please include your Windows version and the output of `memsweep-cli clean` from an elevated terminal.

## License

[MIT](LICENSE)
