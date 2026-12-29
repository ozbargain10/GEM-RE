# GEM-RE

Reverse engineering notes and a native reimplementation of **Digital GEM**,
the grain-reduction filter in Nikon Scan 4.

Nikon Scan 4's image processing lives in `DRAGNKL1.dll` - the plugin that
runs Digital GEM and Digital ROC host-side for the LS-1 generation scanners
(Coolscan V, LS-50, LS-4000, LS-8000). The filter is not documented, and the
software is long discontinued. This repository records what the binary
actually does, and holds the native implementation derived from it that runs
without Windows, without the DLL, and without Nikon Scan.

| | |
|---|---|
| Target | `DRAGNKL1.dll`, Nikon Scan 4.0.3 (LS-4000, IEEE 1394) |
| Method | disassembly, Ghidra 11.3.2 decompilation, a Wine harness for the exported API, and a Windows 7 VM with the real Nikon Scan and the scanner attached for live captures |
| Status | GEM recovered and implemented natively; the coring matches the DLL's own live output at all four slider steps (8-bit) and at two steps in 14-bit; the working implementation is `nkfilm/gem.py` in our scanner application (not public); Digital ROC is in [ROC-RE](https://github.com/ozbargain10/ROC-RE) |

## What is here

- **[GEM.md](GEM.md)** - the technical write-up: the exported API and its row
  protocol, the seven-stage measure/reduce program the DLL schedules, the
  transform geometry, the radial bin weight, the coring gain, the parameter
  tables and the constants with the addresses they came from.
- **[PROGRESS.md](PROGRESS.md)** - the working record: what was measured, how,
  what was ruled out, and what remains open (the scanned-ladder confound, the
  small levels-1/2/4 residual, 16-bit-at-other-strengths).
- **[native/gem.py](native/gem.py)** - the implementation, a byte-for-byte
  copy of the module shipped in nkscan as `nkfilm/gem.py`. Python/NumPy, MIT,
  no Nikon code.
- **[native/test_coring_vs_dll.py](native/test_coring_vs_dll.py)** - the
  coring against vectors the DLL's `FUN_100136a0` produced itself (exact to
  float32 rounding).
- **[harness/](harness/)** - the probes used against the running DLL: the
  Wine probes that read the stage descriptors, and `attachdbg*.c`, the
  debugger that armed a breakpoint on the coring call in a live Nikon Scan
  run and dumped the block before and after it.
- **[testdata/](testdata/)** - the DLL's own tables and gain outputs, and the
  live captures (`live_gem{1..4}_{in,out}.bin` 8-bit, `live_gem{1,3}_14bit_*`
  14-bit) that the live-reference test checks against.
- **[docs/](docs/)** - the working notes from the sessions (the Nikon Scan
  ISO inventory, the ladder experiment, the lab journal, the VM build log),
  verbatim, with a short index.
- **[lab/sim_wola.py](lab/sim_wola.py)** - the analysis/synthesis chain
  (window, pedestal, overlap-add) used to show a gain-1 round trip is exactly
  the identity.

## The short version

The reduction is a 16x16 pixel-block transform. Each sample first goes through
a per-channel variance-stabilising LUT, then each block has its local mean
removed, is windowed, and is transformed to a 17x17 magnitude grid with DC at
(8, 8). Grain is measured against film density in a 500x289 histogram; the
frequency bins are attenuated by a gain from the coring, whose strength is the
slider residue (`p4 = (100 - info[0x108]) * 0.01`, measured live as
0.60 / 0.40 / 0.20 / 0.05 for GEM 1-4, mode 6), and the result is windowed and
overlap-added back.

The coring is checked function-for-function against vectors dumped from the
DLL itself (`native/test_coring_vs_dll.py`, exact to float32 rounding), and -
the real check - against block spectra captured inside a running Nikon Scan 4
through the scanner: mean |gain difference| 0.013 at 8-bit for the four slider
steps and 0.017 at 14-bit for GEM 1 and GEM 3 (tolerance 0.05).

One thing did **not** hold up, and is recorded so nobody repeats the mistake:
the scanned GEM ladder (79 / 60 / 46 / 20 % high-band on single TIFFs) turned
out to be confounded by Nikon Scan's per-scan auto-focus - two scans at the
same setting differ by 34 % in high-band power. The DLL's own captures are the
ground truth; the scanned ladder is an observation only.

The details, including every constant and where in the binary it lives, are
in [GEM.md](GEM.md).

## Not included

No Nikon code, no binaries, no decompiler output. Everything here is
described behaviour and an independent implementation of it.

## Related

[ROC-RE](https://github.com/ozbargain10/ROC-RE) - Digital ROC, the colour
restoration filter; the same DLL, analysed with the harness and the VM here.

[nkscan](https://github.com/activexray/nkscan) is the open-source Nikon Coolscan
driver a lot of this work was done alongside: the LS-4000 used for the live
captures is driven by it as well as by Nikon Scan 4. nkscan does not implement
Digital GEM; this repository is the algorithm an implementation would need, and
anyone working on it in nkscan is welcome to use the notes and the code.

## Licence

MIT. See [LICENSE](LICENSE).
