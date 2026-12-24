# PiMCX

A Windows Media Center Extender for the Raspberry Pi, running on Windows Embedded Compact 7 with the
CEonPi board support package.

**Status:** repository set up; no application code yet. See [docs/plan.md](docs/plan.md).

| Folder | Contents |
|---|---|
| `core/` | Portable protocol code |
| `platform/ce/` | Device application (video, UI, audio, input) |
| `platform/win32/` | Desktop test harness |
| `bsp/` | Driver interfaces copied from CEonPi; do not edit |
| `tests/` | Tests and sanitised samples |
| `tools/` | Helper scripts |
| `docs/` | Plan and protocol notes |

## Updating the BSP files

With CEonPi checked out next to this repository:

    powershell -ExecutionPolicy Bypass -File tools\sync-bsp.ps1

Pass `-BspRoot <path>` if it is somewhere else.

## Licence

Mozilla Public License 2.0, see [LICENSE](LICENSE). The files in `bsp/` come from CEonPi, also MPL 2.0
(`bsp/LICENSE`), except `mmalwire.h`, which carries Broadcom's BSD licence (in the file).
