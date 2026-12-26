# The Wine harness

The probes in this folder load `DRAGNKL1.dll` under Wine and drive its exported
API directly, so the DLL's behaviour can be observed without Nikon Scan and
without a Windows machine.

They are **research tools, not part of the native implementation**. They need
the Nikon DLL to run, which is not included here.

## Building and running

```
i686-w64-mingw32-gcc -O1 -w -o probe64.exe probe64.c
WINEPREFIX=~/wine32 WINEARCH=win32 WINEDEBUG=-all wine probe64.exe
```

A 32-bit Wine prefix is required. The probes copy the DLL and read their input
from `drive_c/drag` inside the prefix.

## What each one does

| file | purpose |
|---|---|
| `probe8.c`, `probe9.c` | the first working drivers of the exported API: `DRAGNew`, `DRAGInit`, `DRAGBegin`, `DRAGProcess`, `DRAGComplete`, `DRAGEnd`, with the info struct and the row callbacks |
| `probe64.c` | logs the per-block instruction stream the DLL schedules during a full `DRAGProcess` run |
| `probe69.c` | dumps the seven stage descriptors (0xd4 bytes each, at `base+0x7119c`) including their stage-name strings; compiled as `probe70.exe` it produced the program listing in GEM.md section 2 |
| `probe84.c` | calls `FUN_10012c10` for the radial tables and then `FUN_100136a0` itself on a synthetic 3 x 289 complex buffer at strengths 0.0 / 0.3 / 0.5 / 1.0; its output is `testdata/core_*`, `testdata/tab_*` |
| `probe85.c` | dumps the input LUT and its 256-entry noise table from a live pipeline run (`testdata/lut_1.bin`, `testdata/noisetab.bin`) |

## Why the harness mattered

The row protocol is a pull: the DLL calls back into the host for input rows
(`info+0x20`) and output rows (`info+0x24`). A caller that never returns rows
from the input callback never gets any output, which looks exactly like the
filter doing nothing. That cost most of a day before the callbacks were read.

The harness is also how the stage program was found: the descriptors are built
at init time and each carries its own stage name, so dumping them gave the
seven measurement steps in execution order without any decompilation.
