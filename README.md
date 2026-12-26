# GEM-RE

Reverse engineering notes and a native reimplementation of **Digital GEM**,
the grain-reduction filter in Nikon Scan 4.

Nikon Scan 4's image processing lives in `DRAGNKL1.dll` - the plugin that
runs Digital GEM and Digital ROC host-side for the LS-1 generation scanners
(Coolscan V, LS-50, LS-4000, LS-8000). The filter is not documented, and the
software is long discontinued. This repository records what the binary
actually does, and provides a native implementation derived from it that runs
without Windows, without the DLL, and without Nikon Scan.

| | |
|---|---|
| Target | `DRAGNKL1.dll`, Nikon Scan 4.0.3 |
| Method | disassembly, Ghidra 11.3.2 decompilation, a Wine harness driving the exported API |
| Status | GEM recovered, implemented and matched to Nikon's measured ladder (79 / 60 / 46 / 20 % hi-band at GEM 1-4); ROC not started |

## What is here

- **[GEM.md](GEM.md)** - the technical write-up. The exported API and its
  row protocol, the seven-stage measure/reduce program the DLL schedules, the
  transform geometry, the radial bin weight, the gain, the cross-channel
  blend, and the constants with the addresses they came from.
- **[native/gem.py](native/gem.py)** - a native Python/NumPy implementation
  built on the recovered geometry, including the radial bin weight, the
  coherence estimator, the magnitude gain and the three-channel blend. MIT,
  no Nikon code.
- **[native/gem_ladder.py](native/gem_ladder.py)** - the calibration script
  that checks the implementation against Nikon's own measured GEM ladder
  (`GEM_FRAME=/path/to/gx0.tif python gem_ladder.py 2000`).
- **[harness/](harness/README.md)** - the Wine probes that read the stage
  descriptors out of a live `DRAGProcess` run and that call the coring
  function directly for the verification vectors.
- **[testdata/](testdata/)** - the vectors `test_coring_vs_dll.py` checks
  against: the DLL's own tables and gain outputs at four strengths, plus the
  input LUT and its noise table.

## The short version

The reduction is a 16x16 pixel-block transform. Each sample first goes through
a per-channel variance-stabilising LUT, then each block has its local mean
removed, is windowed, and is transformed to a 17x17 magnitude grid with DC at
(8, 8). Grain is measured against film density in a 500x289 histogram; the
frequency bins are attenuated by a gain built from a multi-channel coherence
estimate - grain correlated across the three dye layers is removed, real
detail is not - and a cross-channel blend re-admits the shared component.

The coring is checked function-for-function against vectors dumped from the
DLL itself (`native/test_coring_vs_dll.py`, exact to float32 rounding), and
the whole filter reproduces Nikon's own measured GEM ladder on all four
slider steps.

The details, including every constant and where in the binary it lives, are
in [GEM.md](GEM.md).

## Not included

No Nikon code, no binaries, no decompiler output. Everything here is
described behaviour and an independent implementation of it.

## Licence

MIT. See [LICENSE](LICENSE).
