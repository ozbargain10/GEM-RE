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
| `probe107.c` | drives the ROC unmix row transform (FUN_10016830) directly on gem0 tiles and fits its coefficients at gains 0/1/5/10 |
| `probe108.c`–`probe115.c` | the level stage: FUN_10016230 builds the ramp and per-channel level LUT from a reference image; these probes call it and FUN_100156a0 (the LUT apply) on crops and full frames, with k overrides, and score the result against the captured ROC pair |
| `probe116.c` | dumps the 256-float noise table (0x10327860), the 256x256 statistic (0x100c02c0) and context head after a measure pass, then calls FUN_100183a0 (VST inlut builder) |
| `probe117.c`–`probe119.c` | dump and rebuild the per-block measure records and the 256x256 statistic; probe118/119 add the 17x17 level tables, the packed spectrum layout and the block pixel dump; **probe119 fixes the input raster layout (3 planes, not interleaved)** |

## Why the harness mattered

The row protocol is a pull: the DLL calls back into the host for input rows
(`info+0x20`) and output rows (`info+0x24`). A caller that never returns rows
from the input callback never gets any output, which looks exactly like the
filter doing nothing. That cost most of a day before the callbacks were read.

The harness is also how the stage program was found: the descriptors are built
at init time and each carries its own stage name, so dumping them gave the
seven measurement steps in execution order without any decompilation.

## The live scanner (Nikon Scan 4 in a Windows VM)

The probes above run the DLL on its own under Wine. The vectors that
actually validate the port come from the other side: a real Nikon Scan 4
scanning a real frame, with a breakpoint on the coring function so the block
spectrum is dumped before and after `FUN_100136a0`. That needs the scanner,
so it is done in a Windows 7 x86 VM with the FireWire controller passed
through.

| file | purpose |
|---|---|
| `vm.sh` | the qemu launcher: `start`, `stop`, `status`, and `firewire-host` / `firewire-vm` to move the VIA VT6306 (03:00.0) between `firewire_ohci` on the host and `vfio-pci` for the VM; VNC on 127.0.0.1:5900, monitor socket for `system_reset` |
| `vtype.py` | drives the VM's desktop over VNC: `type "text"`, `key enter`, `click x y`, `dclick x y`, `pause s`, `capture file` - that is how Nikon Scan's sliders and menus were set without a hand on the mouse |
| `vdrag.py` | drag helper for the same session (dragging the GEM slider) |
| `attachdbg7.c` | first attach debugger: sets a `int3` breakpoint on the coring call inside a running `Nikon Scan.exe`, logs its arguments (`a1..a5`, where `a4` is the float strength and `a2` the mode), disarms after N hits |
| `attachdbg9.c` | adds a one-shot breakpoint at the coring's return address and dumps the whole 3 x 289-float block in and out (`core_in.bin` / `core_out.bin`) |
| `attachdbg2.c`, `attachdbg5.c`, `probe32.c` | earlier steps kept for the journal: the Debug-API attach with breakpoints on the three exports, the callback call sites, and the first coring probe (`docs/lab-results.md` refers to them) |
| `attachdbg11.c` | the capture used for the four strengths: dumps input and output of a chosen hit (`attachdbg11.exe <pid> 2000`), so one scan gives one complete pair |
| `attachdbg12.c` | records the block magnitude and gain at every Nth hit across a whole scan (the gain-sampling run) |
| `attachdbg13.c` | breakpoint on FUN_10016830 (the ROC unmix, opcode 0x0b): on the first hit with `first != 0` reads the mode word, the SetROCAdjustment gain, the six coefficients, ctx+0x2950 and dumps the ctx+0x2940 VST LUT and ctx+0x659c level LUT to c:\drag\live_*.bin. Attaches by itself (finds the pid that has DRAGNKL1 loaded); `attachdbg13.exe [pid] [maxhits]` |
| `attachdbg14.c`–`attachdbg18.c` | live ROC probes: breakpoints at FUN_100156a0 (level LUT apply) and FUN_10016230 (level LUT build), the gain watch (slider -> gain = slider/5), the fade stage FUN_100192f0 (runs only on a full scan, never on a preview) and the reference buffer dump (3 x 556 x 354 floats, packed). Results are POSTed inline to 10.0.2.2:8123 before anything touches the guest disk |
| `attachdbg19.c`–`attachdbg24.c` | capture the unmix input/output blocks and the VST inlut (ctx+0x2940) on a live scan; attachdbg22 restores the trap byte and clears TF properly; attachdbg24 dumps 229 in/out block pairs (3 x 256 u16 in, f32 out) plus the reference - the data behind the end-to-end 16-bit proof (0.013 of 65535) |
| `clickwin.c`–`clickwin4.c`, `dlgok.c` | drive Nikon Scan's own UI over VNC: ShowWindow the dialog parent, real cursor click on the Preview button and the Enable Post Processing checkbox (BM_CLICK and PostMessage do not work on the owner-drawn controls), case-insensitive text match in clickwin4 |

Practical notes: killing the debugger while its init/begin/process breakpoints
are still armed crashes Nikon Scan on the next hit, so each strength is one
fresh Nikon Scan launch. The 14-bit setting does not persist across a Nikon
Scan restart (`Scanner > Bit Depth`, re-set it each time). The captured files
are uploaded from the VM to the host with
`powershell -command (new-object net.webclient).uploadfile(...)` to the
qemu slirp host alias 10.0.2.2.
