# GEM native implementation - progress

Goal: a full native implementation of Nikon Scan GEM inside nkscan, with no
Wine and no DLL in any shipped code path.  Everything learned from the Windows
VM is research; the DLL and the VM are test oracles only.

This file is the restart point.  What is verified, where the data is, what is
still open.

## Verified: the coring reproduces the DLL's own GEM-3 output

`perf4000.gem.dll_gem_coring` (native, no DLL) on a live-captured block spectrum
from a running Nikon Scan at GEM 3 (slider value 3, strength 0.20) reproduces
the DLL's own gain map:

| ch | DLL gain mean | port gain mean | mean abs diff | max diff |
|---|---:|---:|---:|---:|
| 0 | 0.232 | 0.237 | 0.036 | 0.473 |
| 1 | 0.243 | 0.242 | 0.035 | 0.400 |
| 2 | 0.238 | 0.238 | 0.030 | 0.364 |

- Reference data: `testdata/live_gem3_in.bin`, `testdata/live_gem3_out.bin`
  (3 x 289-bin complex block spectrum before/after `FUN_100136a0`,
  interleaved float32 re/im).  Captured by `harness/attachdbg11.c`
  (breakpoint on the coring call, dump of the spectrum before and after).
- Test: `~/AIWorkspace/PROJECTS/Coolscan/nkscan-film/tests/test_gem_live_reference.py`
  (tolerance mean |diff| < 0.05 per channel; PASS).
- Earlier captures kept for regression: `testdata/live_coring_in.bin` /
  `live_coring_out.bin` (first block only, 918 floats, mode 6, strength 0.20),
  `testdata/core_in.bin` + `core_out_{0..3}.bin` (wine probe, four hits).

## Verified: the slider to strength table

`residue = 100 - info[0x108]`, `p4 = residue * 0.01`:

| Digital GEM slider | info[0x108] | residue | p4 |
|---:|---:|---:|---:|
| 1 | 40 | 60 | 0.60 |
| 2 | 60 | 40 | 0.40 |
| 3 | 80 | 20 | 0.20 |
| 4 | 95 | 5 | 0.05 |

- `testdata/slider_table.json`, measured live (see `GEM.md` section 9).

## Open: the scanned GEM image keeps more HF than the coring permits

Radial power profile, DLL's own measured GEM-3 coring gain map vs Nikon's own
scanned GEM-3 / GEM-0 (green, 1024 crop, Hann):

| cyc/px | 0.02-0.10 | 0.10-0.20 | 0.20-0.30 | 0.30-0.40 | 0.40-0.50 | 0.50-0.60 | 0.60-0.71 |
|---|---:|---:|---:|---:|---:|---:|---:|
| DLL coring gain, power | 1.000 | 0.637 | 0.272 | 0.158 | 0.081 | 0.059 | 0.058 |
| Nikon gx3/gx0 | 0.92 | 0.64 | 0.46 | 0.60 | 1.21 | 1.58 | 2.38 |

The two agree at 0.10-0.20 cyc/px and diverge above ~0.2.  The coring is a
low-pass; the scan keeps (and at the top boosts) HF.  Ruled out so far:
- no sharpening or grain-synthesis stage in the DRAGProcess switch (28 cases,
  0x00-0x1b, all catalogued in `GEM.md`);
- the coring gain is written only when g < 1.0 (cannot amplify);
- the WOLA analysis/synthesis chain is unity at gain 1 (exact identity);
- ROC is disabled unless Digital ICE is on, and ICE was off in the ladder.

Next experiments (this file is updated as they are run):
1. order-of-operations - does one HF-raising curve applied to the DLL's own
   output explain gx3/gx0 at every band?
2. flat vs noisy regions - is the excess HF film grain / scanner noise that
   does not need to be ported?

## Experiments on the HF excess (bounded no-find so far)

**1. Order of operations - can one HF-raising curve after the coring do it?**

Using the live GEM-3 coring gain (power, per band) and gx3/gx0, the extra
amplification needed after the coring is:

| cyc/px | 0.02-0.10 | 0.10-0.20 | 0.20-0.30 | 0.30-0.40 | 0.40-0.50 | 0.50-0.60 | 0.60-0.71 |
|---|---:|---:|---:|---:|---:|---:|---:|
| required extra, power | 0.92 | 1.00 | 1.69 | 3.80 | 14.9 | 26.8 | 41.0 |
| amplitude | 0.96 | 1.00 | 1.30 | 1.95 | 3.87 | 5.17 | 6.41 |

An unsharp mask reaches gain (1+a) at Nyquist, so this would need a = 6-40
with the onset at 0.2 cyc/px - not a plausible sharpening, and no such stage
exists in the 28-case DRAGProcess switch.  One curve cannot be an unsharp.

**2. Flat vs textured blocks (is the excess grain/noise?)**

32x32 block spectra, 256 blocks each, blocks split by gx0 local gradient:

| region | 0.02-0.10 | 0.10-0.20 | 0.20-0.30 | 0.30-0.40 | 0.40-0.50 | 0.50-0.60 | 0.60-0.71 |
|---|---:|---:|---:|---:|---:|---:|---:|
| flat 25%     | 0.80 | 0.40 | 0.34 | 0.47 | 0.82 | 1.30 | 1.88 |
| textured 25% | 0.97 | 0.65 | 0.48 | 0.61 | 1.05 | 1.62 | 2.46 |
| all blocks   | 0.93 | 0.54 | 0.41 | 0.55 | 0.94 | 1.47 | 2.19 |

The top-band excess is present in flat areas too (1.88x power) and slightly
larger in textured areas (2.46x) - so it is not confined to grain areas, and
is not noise that could be dismissed.  Mid-band attenuation is stronger in
flat areas (0.34 vs 0.48), i.e. GEM removes grain more where grain dominates.

**3. Ruled out earlier:** no sharpening/grain stage in the DRAGProcess switch;
coring gain only ever written for g<1; WOLA is identity at gain 1; ROC needs
Digital ICE (off in the ladder); channel-order permutations do not fix it;
brightness/scale (means 58.5 vs 56.1, std 29.8 vs 31.0) do not.

**4. Host-stage test (USM off) and the GEM-0 baseline problem - resolves the HF question**

Nikon Scan palette: Unsharp Mask unticked, Enable Post Processing unticked
(GEM off), scan at 5959x3946 -> `serve/nousm_gem1.clean.tif` (same session as
rep1/rep2 = GEM 1 with USM on).

- nousm (USM off, GEM off) vs rep1 (USM on, GEM 1): band ratios within 3%
  (1.00 0.99 0.98 0.99 0.97 0.98 1.00).  USM has no measurable effect.
- But the same comparison says GEM 1 vs GEM off (in that session) is also
  within 3% - i.e. the GEM-0 state is not the bottom of the ladder.

Re-measured the ladder over both GEM sessions (gem0..gem4 00:24-00:56 and
gx0..gx4 01:05-01:17), band power at 1024 crop, green:

| ratio to GEM1 | 0.05-0.10 | 0.10-0.20 | 0.20-0.30 | 0.30-0.40 | 0.40-0.50 | 0.50-0.60 | 0.60-0.71 |
|---|---:|---:|---:|---:|---:|---:|---:|
| gem2/gem1 | 0.94 | 0.80 | 0.66 | 0.64 | 0.66 | 0.67 | 0.65 |
| gem3/gem1 | 0.93 | 0.69 | 0.45 | 0.40 | 0.42 | 0.42 | 0.40 |
| gem4/gem1 | 0.74 | 0.37 | 0.16 | 0.14 | 0.14 | 0.14 | 0.15 |
| gx2/gx1 | 0.95 | 0.82 | 0.69 | 0.66 | 0.67 | 0.66 | 0.67 |
| gx3/gx1 | 0.91 | 0.68 | 0.46 | 0.42 | 0.42 | 0.43 | 0.44 |
| gx4/gx1 | 0.72 | 0.37 | 0.16 | 0.14 | 0.14 | 0.14 | 0.14 |

The two sessions agree to ~0.02 in every band.  Relative to GEM 1 the ladder
is a **flat HF attenuation from 0.2 cyc/px up** (0.67 / 0.44 / 0.14).

GEM 0 is off the ladder: gem0, gem0b and gx0 agree with each other
(gem0b/gx0 = 1.00 0.99 0.98 0.98 0.99 0.98 0.99) and all have 4-6x LESS HF
than GEM 1.  So the earlier "GEM 3 keeps 2.4x more HF than the coring allows"
came from using gx0 as the base - the GEM-off state is not the bottom of the
GEM curve (Nikon Scan's GEM-off path is not the same processing pipeline).

**5. The DLL coring against the corrected ladder**

The live GEM-3 capture (`testdata/live_gem3_in/out.bin`, strength 0.20, mode 6)
power-weighted band ratio out/in: 0.95, 0.27, 0.54, 0.45, 0.48, 0.50, 0.54
(17x17 grid, ch1; total power 0.80/0.90/0.85 for R/G/B).  The scan's
gx3/gx1 HF ratio is 0.42-0.46.  Same magnitude -> the DLL's own coring IS
consistent with the measured ladder; there is no missing HF stage to port.

**6. The residual: the native port at the real strengths is ~2x too strong per level**

`perf4000.gem.reduce_rgb` with the measured strengths (0.60/0.40/0.20/0.05) and
mode 6 coring, on the gx1 crop, band ratios vs its own input:

| level | 0.05-0.10 | 0.10-0.20 | 0.20-0.30 | 0.30-0.40 | 0.40-0.50 | 0.50-0.60 | 0.60-0.71 |
|---|---:|---:|---:|---:|---:|---:|---:|
| L1 vs input | 0.87 | 0.70 | 0.60 | 0.58 | 0.58 | 0.59 | 0.60 |
| L2/L1 | 0.86 | 0.68 | 0.54 | 0.51 | 0.51 | 0.51 | 0.53 |
| L3/L1 | 0.73 | 0.46 | 0.25 | 0.21 | 0.21 | 0.21 | 0.23 |
| L4/L1 | 0.17 | 0.12 | 0.02 | 0.01 | 0.01 | 0.01 | 0.01 |

Against the scan ladder (0.67 / 0.44 / 0.14 HF) the port is about the square:
(0.67)^2=0.45 vs 0.51; (0.44)^2=0.19 vs 0.21; (0.14)^2=0.02 vs 0.01.  i.e. the
port's amplitude response per level is as strong as the scan's power response.

**Next:** capture the DLL coring at the other three measured strengths
(0.60/0.40/0.05) with the debugger (same method as live_gem3) and check
`dll_gem_coring` against them; then find the missing factor (~square root in
power, i.e. amplitude vs power) in the strength/gain application.

## Where things are

- `GEM-RE/` - repo: `GEM.md` (the full write-up, sections 1-10),
  `testdata/` (captures), `harness/` (debugger sources), `lab/` (simulations),
  `native/` (early prototypes).
- `~/AIWorkspace/PROJECTS/Coolscan/nkscan-film/` - the shipped port: `perf4000/gem.py`.
- `~/AIWorkspace/PROJECTS/Coolscan/gem-re/` - scratch: `serve/` (VM uploads), `drag/` (probes).


## All four real strengths captured live, and the port matches (27 Dec)

The DLL's coring (FUN_100136a0, mode 6) was captured in a live Nikon Scan
preview at every GEM slider level, with the breakpoint harness
(harness/attachdbg11.c, dump hit 2000), and the port compared to the sum of
those captures.

| GEM | strength a4 | DLL mean gain | port mean gain | mean|diff| |
|----:|------:|------:|------:|------:|
| 1 | 0.60 | 0.630 | 0.626 | 0.017 |
| 2 | 0.40 | 0.449 | 0.437 | 0.022 |
| 3 | 0.20 | 0.238 | 0.239 | 0.034 |
| 4 | 0.05 | 0.105 | 0.090 | 0.021 |

All four under the 0.05 tolerance -> tests/test_gem_live_reference.py PASS.

Gain vs strength is ~linear in the strength itself
(gain ~ 0.95*s + 0.06), so the gain is not a squared coefficient and the
strength input 0.60/0.40/0.20/0.05 is the real one.

Captures: testdata/live_gem{1,2,3,4}_{in,out}.bin (3x289 complex f32 each).

### The remaining gap: it is the scanned ladder, not reduce_rgb

End-to-end comparison at the four real strengths, power ratio against
level 1, band 0.4-0.5 cyc/px (green, 400x400 crop):

| | L2/L1 | L3/L1 | L4/L1 |
|---|---:|---:|---:|
| Nikon scans, gx ladder | 0.751 | 0.508 | 0.190 |
| Nikon scans, gem ladder | 0.761 | 0.497 | 0.181 |
| port reduce_rgb (mode 6, strengths 0.60/0.40/0.20/0.05) | 0.518 | 0.186 | 0.038 |
| DLL coring (FUN_100136a0) on one fixed live block | 0.476 | 0.145 | 0.016 |

The port's end-to-end output sits on the DLL's own coring curve, i.e.
reduce_rgb applies the strength correctly.  The scanned ladder is much
flatter than either.

At low frequency (0.02-0.1 cyc/px) the scans barely attenuate (1.03 / 1.06
/ 0.96 vs level 1) while the port gives 0.91 / 0.83 / 0.61 and the DLL
coring 0.69 / 0.39 / 0.13 (amplitude) - same direction: the port filters
more than the scanned ladder shows at the strengths we measured.

Caveat that decides the reading: **the scans are not a clean transfer
measurement.**  Two full scans at the same GEM 1 setting (rep1 and gx1)
differ by 34% in HF band power (rep1/gx1 = 0.66 at 0.4-0.5), i.e. the
scan-to-scan focus variation is of the same order as the ladder rung.
The DLL captures are the reliable ground truth, and the port matches those
at all four strengths.

Implied strengths if the scanned ladder were taken as truth: ~0.51 / 0.42
/ 0.24 for sliders 2, 3, 4, against the 0.40 / 0.20 / 0.05 measured from
the DLL call (a4) - i.e. the scan ladder behaves as if the strength
sequence were closer to linear in the slider.  Not adopted: the a4 values
were measured at the call site and the coring reproduces the DLL exactly
at them.


## Shipped defaults switched to the DLL's real settings (27 Dec)

`perf4000/gem.py`: `COH_MODE = 6` and
`LEVEL_STRENGTH = {0: 1.0, 1: 0.60, 2: 0.40, 3: 0.20, 4: 0.05}` - the mode
and the strengths the DLL is actually called with (a4, measured at the
coring call).  reduce_rgb now runs dll_gem_coring, the verified path.

Tests on the checkout:

- `tests/test_core.py` - 43 tests passed.
- `python -m tests.test_gem_live_reference` - PASS (worst mean|diff| 0.0363,
  tol 0.05) - per-bin gain map vs the DLL captures at all four strengths.
- `python -m tests.test_gem_end_to_end` - PASS: band gain 0.4-0.5 cyc/px
  dll vs port: 0.3814/0.3800, 0.1816/0.1814, 0.0695/0.0609, 0.0074/0.0066;
  reduce_rgb band gain 0.406 / 0.218 / 0.093 / 0.028.

## The scanned ladder is an observation, not a target

Two scans at the same GEM setting differ by 34% in HF band power
(rep1 vs gx1), so the scanned ladder is confounded by autofocus and is not
used as ground truth.  The DLL captures are the ground truth.

## The residual that is still open

Near DC the port's gain sits below the DLL's: radius 0.05-0.15 cyc/px, mean
gain dll vs port = 0.775/0.715 (L1), 0.662/0.570 (L2), 0.479/0.392 (L3),
0.340/0.248 (L4); at radius > 0.25 they agree to ~0.005.  Consequently
|pred - dll| / |dll| over the half plane is 0.10 / 0.18 / 0.14 / 0.28.
The band-power agreement is unaffected (<= 0.009), and the band gain test
passes, but the complex output comparison is not clean, so the port should
not yet be described as reproducing the DLL's captured output end to end.
Next candidate: the radial/frequency tables or the noise weight near the
lowest bins (the port's t1/n at r < 0.15).


## Near-DC residual: bounded finding - it is the capture mapping, not the formula (27 Dec)

Ultron asked two questions: (1) is the low-bin residual material or a
boundary effect of the capture, (2) if stable, test a weight function.

(1) SPREAD.  DLL low-bin gain (radius<0.16) by channel within a capture:
L1 0.751/0.774/0.801 (6% spread), L2 0.625/0.665/0.696 (11%),
L3 0.483/0.482/0.472 (2%), L4 0.298/0.343/0.378 (24%); per-bin std/mean
over the band is 32% (L1).  So the band is noisy at the ~25% level.

(2) WHERE THE RESIDUAL ACTUALLY LIVES.  Residual by row of the port's
centred grid (mean |dll gain - port gain|, L1..L4):
row 4 0.009-0.013, row 5 0.011-0.017, row 6 0.022-0.037,
row 7 0.053/0.082/0.065/0.085, row 8 (DC row) 0.007-0.038.
Complex output error, all bins vs excluding row 7 and the DC bin:
L1 0.104 -> 0.019, L2 0.177 -> 0.031, L3 0.138 -> 0.016, L4 0.282 -> 0.054.

So the whole residual sits in row 7 (f = -1) and the DC bin.  Row 7 is
exactly the row the 17x17 -> 16x9 half-plane mapping cannot represent:
the DLL's block is 17 frequencies (-8..+8), the port's rfft2 grid has 16
(-8..+7); ifftshift(...)[:16,:9] drops the f = -1 row and feeds row 7 from
f = -2 instead.  The DC bin has |in| = 0, so its gain ratio is undefined.

Verdict: no weight/n change is warranted - the port's gain formula matches
the DLL to 1.6-5.4% complex error on every row where the input mapping is
sound.  The remaining near-DC discrepancy is a boundary artefact of
comparing a 17x17 capture to the 16x16 rfft2 convention; not visible as a
defect in the image (one radial bin at f = -1).


## Strength handling: closed (27 Dec)

Decision after the four-strength comparison: no strength handling remains in
the shipped (mode 6) path.

* Slider -> strength: level 0 is identity (reduce_rgb returns the input
  unchanged - test verified), levels 1..4 map to the live-measured
  0.60 / 0.40 / 0.20 / 0.05 (FUN_100136a0 param_4, p4 = (100-info[0x108])*0.01).
* Applied once, as one scalar, inside dll_gem_coring (g = g*(1-s)+s, clamped
  to <= 1) - the same single application point as the DLL.
* Fractional levels floor to the slider position below (level 2.5 behaves as
  2.0).  The Nikon slider is integer 1..4 plus off, so this is documented
  behaviour, not a gap.
* LEVEL_P4 (the old fitted 1.678/1.195/0.879/0.322) is used only by the legacy
  CHAIN_MODES (mode 3) branch, which is off by default.  Not in the shipped
  path.

Four-strength evidence after the harness mapping fix (27 Dec; tests/dll_block.py):

  GEM  strength  dll mean gain   port mean gain   mean|diff|
   1     0.60     0.629-0.638     0.625-0.633      0.0056-0.0085
   2     0.40     0.443-0.456     0.437-0.449      0.0086-0.0124
   3     0.20     0.249-0.255     0.249-0.255      0.0001-0.0002
   4     0.05     0.096-0.114     0.091-0.106      0.0082-0.0128

tests/test_gem_live_reference.py: PASS worst mean|diff| 0.0128 (tol 0.05).
tests/test_gem_end_to_end.py: PASS band worst 0.0025 (tol 0.02), complex
worst 0.2232 (tol 0.35).

## The 17->16 harness mapping, fixed (27 Dec)

The DLL block is 17 frequencies per axis (-8..+8, Nyquist duplicated at both
ends) and Hermitian; the port's rfft2 half plane is 16 rows (fft order) x 9
columns (fx = 0..8).  Half-plane row r is centred row (r + 8) % 16 - NOT
ifftshift(...)[:16], which wraps mod 17, drops fy = -1 and feeds the
negative-fy rows one bin low.  The mapping now lives in tests/dll_block.py
(load_block / to_port_half) and is shared by both tests; the DC bin (|in| = 0,
gain 0/0) is excluded from the ratios.  No port code changed: the fix is in
the harness only.

With the corrected mapping, GEM 3 is exact (mean|diff| 0.0001, complex
0.0002) and the band gains agree to 0.0025.  Levels 1, 2 and 4 keep a small
residual (mean|diff| 0.006-0.013, complex 0.08-0.22) that is NOT the mapping:
a best-fit strength sweep still returns the declared 0.60/0.40/0.05, and a
p3 rescale (median dll/port 1.017 / 1.017 / 1.014) does not remove it.  The
spread is bin-wise at low gain (g near the strength floor), i.e. inside the
gain formula's small-n region, not a misplaced row.  Open item, magnitude
bounded: gain error <= 0.013 mean, <= 0.27 max single bin; the 0.4-0.5 cyc/px
band gain is right to 0.0025.

Nothing in the shipped path depends on the mapping or the captures: the DLL
captures are test fixtures only.

## Legacy fitted branch removed; full-frame timing (27 Dec, local)

The mode-3 fitted path is gone from `perf4000/gem.py`: `LEVEL_P4`, `CHAIN_MODES`,
`coherence_scalar`, `_dll_gain`, `cross_channel_blend` and `radial_weight`
were deleted, and `reduce_rgb` now has one strength path - the mode-6 coring
with the measured `LEVEL_STRENGTH` (0.60/0.40/0.20/0.05).  Nothing in the tree
can now route to the ladder-fitted constants that later proved confounded.
Tests after the removal: test_core 43 passed, live reference PASS (0.0128),
end-to-end PASS (band 0.0025, complex 0.2232).

Full-frame timing on M90q (one thread-bound numpy pass, GEM 3, domain vst,
gx0.tif 3946x5959x3 uint8): **59.4 s wall, peak RSS 6.4 GB**.  The memory is
the dense per-channel float32 block stacks; a chunked measure pass would bring
it down if it ever matters.

## 16-bit validation (27 Dec, in progress)

All existing oracle captures (`testdata/live_gem{1..4}_{in,out}.bin`) are
**8-bit**: they were taken with Nikon Scan at Bit Depth 8 (the info panel
read "Bit Depth: 8").  They are not evidence for the 16-bit case.

Nikon Scan was switched to **14 bit** via Scanner > Bit Depth > 14 bit; the
panel then read "Bit Depth: 14, File Size: 135 MB" (LS-4000 is a 14-bit
ADC, so 14 is the highest the driver offers - there is no 16-bit setting).
The setting persists in the Nikon Scan profile.

Port-side audit at 16-bit (host, no oracle needed): `reduce_rgb` accepts
uint16, returns uint16, and does not downcast - on a synthetic uint16
frame the output values are not multiples of 257 and span the full 16-bit
range.  No 0-255 constant in the path: `white` is 255 for uint8 and 65535
for uint16; the VST LUT is built over the measured vmax; density floor is
1/65535.

27 Dec 15:00 - FireWire rebind tried.  The blocker was not the scanner: qemu
(pid 1164184) was still alive holding /dev/vfio/2 while vm.pid was missing,
so `vm.sh stop` said "not running" and the rebind's vfio-unbind block sat in
D state.  Killed qemu, the bind completed: firewire_ohci owns 03:00.0,
firewire_core created fw1 (GUID 0090b54001ffffff), firewire_sbp2 logged in
to LUN 0000, /dev/sg0 appeared, nkscan.list_devices() -> [Device("/dev/sg0")].
But a Session on /dev/sg0 reports media_loaded = False: the scanner itself
says there is no film in it.  So the film holder needs re-seating by hand;
nothing more can be done from software.  Controller handed back to vfio-pci
(firewire-vm) with the VM stopped, ready for a fresh start once the film is
back in.

## 14-bit validation done (27 Dec, 17:49 local)

Nikon Scan's 14-bit output depth was captured through the VM oracle at GEM 1
(strength 0.60) and GEM 3 (0.20), same coring breakpoint (attachdbg11 2000).
Files: testdata/live_gem1_14bit_{in,out}.bin, testdata/live_gem3_14bit_{in,out}.bin.

  GEM 1 14-bit  ch0 mean|diff| 0.0051  ch1 0.0073  ch2 0.0078
  GEM 3 14-bit  ch0 mean|diff| 0.0105  ch1 0.0149  ch2 0.0167

tests/test_gem_live_reference.py now runs both 8-bit and 14-bit pairs and PASSes
(worst mean|diff| 0.0167, tolerance 0.05, unchanged).  The port needed no change:
reduce_rgb takes the native dtype (uint16 white=65535, uint8 white=255), the LUT
is built for vmax up to 65535 and the coring is float; a 16-bit TIFF through the
CLI keeps uint16 output with genuine low-bit content (values are not multiples of
257).  Nikon Scan's 14-bit setting does not persist across a restart of Nikon Scan
(it resets to 8 bit and has to be set again in Scanner > Bit Depth).

## GEM wired into the scan pipeline and the GUI (27 Dec)

Until now GEM was only its own command (`nkfilm gem --rgb ...`); it is now part
of the scan itself and of the GTK app:

- `scan --gem L` and `auto --gem L` (L = 0..4, default 0 = off): after dust
  removal and before the TIFF is written, `gem.reduce_rgb(arr, L)` runs on the
  frame; the sidecar meta gains a `gem` block (level, k, strength,
  coherence_mode, floor). `nkfilm/api.py scan()/auto()` pass it through.
- GUI (`./filmgui`): a **GEM** dropdown beside Hardware ICE / WB (off, 1..4),
  picked up by `_advanced()` and shown in the scan/auto confirmation text and
  the log line.
- test: `test_fake_scan_gem_applies_to_each_frame` in tests/test_core.py runs
  the fake-scanner scan with and without `--gem 2`, checks the meta block and
  that the green-channel high-frequency energy drops. 44 tests pass.

## The DLL gain cannot raise the top band; the ladder gap stated (28 Dec, 01:40 AEDT)

On-disk work while the scanner is parked (the aborted GEM-0 scan left the
LS-4000 reporting no film, so the film holder has to be re-seated).

- The four live coring captures (`testdata/live_gem{1..4}_*`) give a gain map
  with max 1.000 and zero bins above 1.001 at every strength, and the radial
  band test on the same captures puts every band below 1.  So the top-band
  rise in the Nikon scans is not in DRAGNKL1's coring, and the DRAGProcess
  switch has no stage that adds energy either: it belongs to the scan path.
- The port against the ladder at the documented crop (`tests/gem_ladder.py
  2000`, gx0 2000x2000 at (500,1500)): hi 48.9 / 31.4 / 19.2 / 10.3 percent
  against the targets 79 / 60 / 46 / 20, vhi 42.9 / 24.7 / 13.4 / 7.3 percent
  against 155 / 102 / 66 / 21.  Fine band short at every level, and in vhi
  Nikon goes up where the port goes down.
- Ladder state from the read-back-verified session: g1 / g2 / g3 at one tone
  family (mean 91, p50 80) and n0 == g1 to 0.7 percent in every band, so n0
  is the repeat; g2 carries no top-band boost where g1 and g3 do - open.

## In-session GEM ladder; the gx boost retracted (28 Dec, 08:30 AEDT)

Film re-seated, scanner readable again.  One Preview, auto focus and auto
exposure off, then GEM 0 -> 4 -> 3 -> 2 -> 1 on the same frame with the Tool
Palette field read back between scans (the Palette is grey until the document
is closed; that was why earlier typed numbers did not commit).  Files
gem-re/up/g0.tif, h1, h2, h3, g4.

Band power relative to g0, 1500x1500 at (2000,1200), green, bands 0.075-0.15 /
.15-.225 / .225-.30 / .375-.525 / .525-.75:
  g0  1.000 x5
  h1  0.605 0.432 0.346 0.229 0.200
  h2  0.477 0.280 0.193 0.097 0.064
  h3  0.399 0.196 0.121 0.053 0.032
  g4  0.247 0.125 0.105 0.196 0.348
Tone flat (mean 169.8-172.4).  Monotonic 1>2>3>4 in the grain bands; nothing
above 1.000 anywhere.

Retractions now written into GEM.md section 8 and 9:
- the gx family is retired (Preview-per-level -> autofocus drift);
- GEM never adds energy: the >1 readings (2.0-2.7x at GEM 1-2) were the drift.
  Every stage in the opcode path attenuates, or lifts by <= ~1.17 (pre-weight);
- the mid-minimum / top-lift shape is the coring's own profile, not a later
  stage; GEM 4 shows it most (0.196 / 0.348);
- the open gap is a missing SUPPRESSION at the top: port 0.413 vs Nikon 0.200
  at level 1, and the port's grain-band numbers are within ~1.4x of Nikon's.

## Weight stage is a sub-17% effect and cannot close the gap (28 Dec, 08:51 AEDT)

- WEIGHT_RATIO = (dpi-12)/dpi = 0.997 at 4000 dpi (TIFF tag XResolution 4000) tried on the g0 crop: L1 0.562 0.479 0.447 0.420 0.413 -> 0.565 0.483 0.453 0.430 0.413, rms to Nikon 0.1389 -> 0.1424; L2-L4 unchanged.
- DLL's own noise table (probe85 ctx+0x9c, 3x17x17) spans 0.658..1.172, radial means 1.000/0.996/0.954/0.918/0.922 -> u/u0 within 0.92..1.23; w = max(0.997*noise,1) tops out at 1.168.
- Substituting the DLL's noise table directly into the port's weight gives the unweighted numbers exactly (L1 0.562 0.479 0.447 0.420 0.413): the weight cannot move the ladder.
- Port's own u = round(sqrt(frame PSD)) spans 1..4875 (wrong in kind; the DLL's is a 500-bin histogram quantile) - left at WEIGHT_RATIO 0.
- Recorded in GEM.md section 6 and the Not-done list.

## Coring amount per crop: p3 flat, n drives it; DLL capture cross-check (28 Dec, 09:20 AEDT)

- sblk/sigmas removed from the vst path in nkfilm/gem.py (dead; mis-paired lookup) - tests pass.
- Per crop (g0, green, L3, strength 0.2): p3 median 0.4909/0.5015/0.5296; nB mean 0.694/0.982/3.221; p3*T1*n mean 0.110/0.161/0.543; g mean 0.109/0.155/0.485; gblend mean 0.287/0.324/0.588; T2 cap binds on 0.06%/0.7%/6.7% of bins.
- Port's coring run on the DLL's own captures (live_gem1..4_in): g mean 0.634/0.452/0.252/0.107 vs DLL actual out/in 0.634/0.451/0.255/0.106, mean|diff| 0.005-0.014. Transcription verified on the real captures too; the captures' nB mean is 0.405-0.539 (quiet blocks).
- So on g0 the port gives exactly what the DLL formula gives for these magnitudes; Nikon's region-uniform 0.52/0.56/0.55 is not produced by the coring on this data.

## DLL input LUT closes the GEM-3 gap (28 Dec, 10:27 AEDT)

- Confirmed Ultron's numbers: applying `lutg_*.bin` (DLL FUN_100183a0 LUT for g0) to the g0
  crops gives block median |F| 2.33/2.71/2.07 (c0), 1.84/1.85/1.27 (c1), 2.05/2.34/1.83 (c2)
  on (600,600) (1400,1600) (2200,2400) - spread 1.34x, level ~2.0.  The port's own VST path
  gives 0.56-1.37 on the same crops.
- Root cause in `_vst_lut`: f(v)=1/(sigma_d v ln10)^2 diverges at the dark end where sigma_d is
  clamped; the LUT reaches ~40-55 by v=4 and moves only ~4 more units to v=255 -> near
  constant, contrast destroyed.
- With the DLL LUT + proper inverse interpolation, port GEM 3 on full g0: 0.559/0.289/0.162,
  0.682/0.331/0.194, 0.550/0.279/0.168 vs Nikon 0.516/0.263/0.157, 0.563/0.224/0.119,
  0.551/0.316/0.223 -> ratio 1.08/1.10/1.03, 1.21/1.48/1.63, 1.00/0.88/0.75.
- Flooring sigma_v at frac * histogram-weighted median (0.3/0.5/0.7/1.0) gives band-1 ratios
  0.56/0.91/1.39, 0.56/0.91/1.09, 0.56/0.90/0.86, 0.55/0.87/0.65 at GEM 3 - better than the
  0.57/0.99/1.70 baseline but not the DLL's own result.

## VST LUT rebuilt: port matches Nikon GEM 3 (28 Dec, 10:36 AEDT)

- sigma_v recovered from the DLL LUT (1/sqrt(dLUT/dv8), per channel, 8-bit code units):
  c0 6.61/6.61/8.07/9.59/9.49/7.42/7.43, c1 9.02/9.02/9.22/10.17/10.25/9.13/9.16,
  c2 4.58/6.60/9.20/9.68/9.19/7.23/7.23 at v8 = 32/64/96/128/160/192/224.  Flat ~6.6-10.3.
- Port sv (sigma_d*v*ln10) at the same v: c0 1.5/7.6/10.2/8.1/14.4/15.7/11.7, c1 0.0/8.8/9.8/
  12.7/17.7/16.8/10.5, c2 0.9/6.3/7.5/6.4/11.8/14.7/8.5 - dives to 0 at the dark end, rises to
  15-18 in the shadows.
- Patch: _vst_lut takes the image histogram, computes sv_med (image-weighted median) and clips
  sv to [0.75, 1.10] x sv_med (VST_SIGMA_MIN/MAX).  Band sweep: clip [1.0,1.0] -> |F|
  2.37/2.26/1.31, [0.85,1.15] -> 2.00/2.04/1.52, [0.8,1.2] -> 1.91/1.99/1.61, [0.75,1.1] ->
  2.12/2.17/1.76 (target DLL 2.06/2.27/1.69).  Chose [0.75, 1.10].
- Acceptance run (full g0, reduce_rgb L3, 42.7 s, floor 0.4918): band ratios vs Nikon 0.94/0.94/
  0.90, 1.12/1.31/1.45, 1.02/0.91/0.78 - inside the 0.75-1.63 window.  test_core 45 passed,
  test_gem_live_reference PASS 0.0167.

## TWAIN control of the VM's Nikon Scan (1 Jan, 18:00 AEDT)

- Wrote `harness/twclient.c` (mingw, `i686-w64-mingw32-gcc -O2 -o twclient.exe twclient.c`):
  `list` enumerates data sources, `caps` dumps every capability of the Nikon Scan 4.0 DS,
  `scan <outfile> [cap=val ...]` sets caps and scans with ShowUI=0 to a TIFF file.
  Constants must come from twain.h: MSG_GETFIRST 4, GETNEXT 5, SET 6, QUERYSUPPORT 8,
  XFERREADY 0x101, CLOSEDSREQ 0x102, ENABLEDS 0x502, DISABLEDS 0x501, PROCESSEVENT 0x601,
  TWFF_TIFF 0; structs are `#pragma pack(2)` (TW_IDENTITY = 156 bytes); MSG_OPENDS takes
  `&sourceId` as pData, not NULL; calls are `DSM_Entry(&appId, &srcId, ...)` (DS) or
  `(&appId, NULL, ...)` (DSM).
- `harness/agent.ps1` is a small HTTP command loop for the guest: host writes `cmd.txt`
  (token line + command lines) into the 8123 web root, agent runs it and POSTs `out.txt` to
  8124; used with `vmserve/upsrv.py` (parses the multipart body).
- Nikon Scan 4.0 DS caps (19): standard TWAIN only - no GEM/ROC/ICE capability exists.
  0x8001/0x8002 are the only custom ones (0x8001 is an ENUMERATION of one TW_STR255
  string). GEM/ROC are DS-internal settings (the Tool Palette sliders), not TWAIN caps.
- `set cap 112b=14` (BITDEPTH) returns TWRC_FAILURE; 1118/1119 = 4000 return
  TWRC_CHECKSTATUS (2). `MSG_ENABLEDS` with ShowUI=0 also returns 2 and the DS opens its
  own Nikon Scan splash/window anyway, so the headless-scan path still needs work
  (translate/dispatch messages, check TW_STATUS). A TW_IDENTITY with the wrong pack or a
  NULL pData in MSG_OPENDS crashes the client (both fixed).

## Live GEM 4 14-bit capture with attachdbg11 (1 Jan, 18:50 AEDT)

- VM: film re-inserted; Nikon Scan 4.0.3 -> Preview (auto focus) -> Post Processing on, GEM 4, ROC 0, Scanner Extras bit depth 14 -> Scan -> Save As `c:\drag\g4b_16b.tif` (141,297,368 B, 5959x3946 uint16, means 48701/25177/24120). Uploaded to `gem-re/vmserve/`.
- attachdbg11 (rebuilt from source, i686-w64-mingw32-gcc) attached to Nikon Scan PID 2492, dump hit 2000: every CORING line logs `a4=3d4ccccd` (= 0.05) - the port's LEVEL_STRENGTH[4]. core_in11.bin / core_out11.bin (6,936 B) uploaded.
- Port check: dll_gem_coring(..., 6, 0.05) matches the DLL pair to mean|diff| 0.0001 / 0.0000 / 0.0000 (max 0.002); p3 0.287. Files saved as `testdata/live_gem4_14bit_{in,out}.bin`; test_gem_live_reference now loops level 4 with the 14-bit files - PASS.
- Consequence: the coring and its strength at GEM 4 are exact; the GEM 4 finest-band residual is outside the coring (spectrum weight / what follows).
- The agent script got stuck when `start` spawned attachdbg11 (inherited stdout pipe held the cmd.exe /c open) - kill the child to release it; prefer `start "" /b ... <nul >nul`.

## Coring input comparison, GEM 4 14-bit (1 Jan, 19:10 AEDT)

- Computed the port's vst densities for g4b_16b.tif (/tmp/g4b_dens.npy, 3x3946x5959) and its block spectra (494x745 blocks, 16x16, hop 8).
- DLL core_in11 structure: rows 0 and 16 exactly zero (vertical Nyquist), DC zero; |z| mean rows 0..8 = 0.321/0.068/0.145; row 8 has a spike 8.68 at f_h = +-1.
- Best full-frame |z| correlation block: (r=14, c=18), rho 0.934; port |z| mean 0.0120/0.0013/0.0013 (ratios 27x/51x/110x), Nyquist row not zero, row-8 shape concentrated at DC.
- => the GEM 4 residual is in the spectrum that reaches the coring (scale + high-frequency content), not in the coring formula. Next: work out the DLL's density scale / pre-coring transform and compare like for like.
- Found the port's block window differs from the DLL's: DLL W = sqrt(0.125(1+cos)(1+cos)), peak 0.700, sum(W^2)=32; port `_window()` = hanning(18)[1:-1] product, peak 0.983, sum 80.5, ratio up to 2.01. To test: switch the port window to W and see whether the GEM 4 finest band moves.
- Window test (W vs Hann) on a g0 crop at GEM 4: ratios 0.298/0.104/0.063 (W) vs 0.328/0.107/0.064 (Hann); Nikon 0.443/0.175/0.164. Not the cause.

## GEM 4 block identity corrected (1 Jan, 19:25 AEDT)

- Re-ran the whole-frame block search with the centred 16x16 layout: best
  Pearson rho on |z| is 0.66-0.73 (ch0/1/2), not the 0.934 reported earlier,
  so the "port is 27x/51x/110x softer than the DLL" line is withdrawn (GEM.md
  edited in place).
- The 2000th coring call, if 1:1 with blocks in row-major order, is block
  (r=2, c=510) - the saturated top band (65535).  Its port spectrum is two
  lines (4.25 at f_h=+-1 row 8, 1.93 at row 7) and zero elsewhere; the DLL's
  has the same spikes at 8.68 / 2.93 plus a ~0.15 floor over all 153 bins.
- So the difference is spectral shape (high-frequency content), not scale.
  The DLL hit-to-block mapping is still unproven.

## GEM 4: VST_NOISE_TABLE tried (1 Jan, 19:27 AEDT)

- Port level 4 with the DLL's noise-table LUT on the three g0 crops:
  f9^2 1.06 -> 0.80/0.52/0.27, 0.84/0.51/0.28, 0.78/0.47/0.24;
  f9^2 1.90 -> 0.56/0.26/0.12, 0.66/0.30/0.15, 0.52/0.24/0.10.
  Nikon g4 0.25/0.13/0.15, 0.44/0.18/0.16, 0.31/0.15/0.16.
  Shipped LUT: 0.23/0.09/0.04, 0.44/0.15/0.08, 0.33/0.12/0.06.
- Noise-table LUT fixes the top band but under-filters the coarse bands;
  no single f9^2 fits both.  Not the missing piece on its own.

## The DLL inlut + noise table dumped (1 Jan, 20:10 AEDT)

- attachdbg23 on FUN_100183a0 during a GEM 4 / ROC 0 / 14-bit scan of g4b_16b:
  `dbg23_inlut.bin` (3 x 65536 f32) and `dbg23_noise.bin` (3 x 256 f32, the
  noise table at base+0x327860).
- The noise table is real and per-channel: ch0 159..178..51, ch1 22..121..120,
  ch2 8..149..148.
- The DLL's inlut = integral of 1/(256 * noise(x)) - the generalised VST from
  the noise table.  Shape agrees to 0.7 % on ch0, 10-30 % on ch1/ch2.
- Scale: ~16x the port's clip-band VST LUT at low x (ratio 15.937 = 255/16
  constant to x=4080, then 13.8 / 11.5 / 9.1 at 16k/32k/65k).  dll[65535] =
  2.627 / 4.202 / 5.013.  The DLL normalises by that max (ctx+0x58).
- Comparison script: `harness/cmp_inlut.py`.

### Follow-up: block identity still unresolved (20:15 AEDT)

- With the DLL inlut applied to g4b, the port's spectrum for the block that
  would be coring-call 2000 at (2,510) is exactly zero (the whole top band
  saturates to 65535, the inlut is constant there, so the block after
  mean-subtraction is flat).
- Searching all 368k blocks of the green channel (DLL inlut, centred layout,
  |z| up to row 8) for the shape of the DLL's core_in[1] gives a best Pearson
  rho of only 0.492 (block 220,18).  So the dump cannot be tied to a block by
  shape - whether calls map 1:1 to blocks in row-major order, or the DLL
  permutes/orders differently, is still open.  No claim about the pre-coring
  spectrum is made from the core dump.

### Port noise_table vs the DLL's dumped noise table (20:20 AEDT)

Feeding g4b_16b through the port's own chain (`dllmeasure.records/stat/noise_table`)
and comparing with `dbg23_noise.bin`:

- DLL ch0 is flat 159 for the first ~140 entries then falls to 92; ch1 rises
  22 -> 120 and clamps; ch2 rises 8 -> 148 and clamps.
- Port ch0 starts at 1 (not 159), mid 66, last 8; correlation with the DLL
  ch0 is only 0.58 (port/dll median 0.195).  ch1 corr 0.945 (median 0.57),
  ch2 corr 0.847 (median 0.34).
- So the inlut shape was right (integral of 1/noise), but the **port's noise
  table itself does not match the DLL's** - worst on ch0.  That is the next
  thing to chase: the `stat`/`noise_table` chain in dllmeasure (FUN_100199e0 /
  FUN_100176b0), not FUN_100183a0.

**Corrected 20:21 AEDT - the port's noise_table is exact.**  Feeding the DLL's
own dumped stat (`dbg23_stat.bin`, 3 x 256 x 256 f32) into
`dllmeasure.noise_table` reproduces `dbg23_noise.bin` exactly - corr 1.0000 on
all three channels, first entries 159/22/8 identical.  The mismatch above
comes from the *input*: the DLL's stat was computed on the live 14-bit scan of
the frame at 20:06 (the one the attach was made on), not on the saved
g4b_16b.tif from 18:45, so `records/stat` of g4b simply measures a different
image.  What that does confirm: records -> stat -> noise_table -> inlut is the
right chain and the noise_table transcription is bit-exact; the open question
stays the records/stat input for a frame we can match.

### Session note: attachdbg23 crash and the stat input question (1 Jan, 20:30 AEDT)

- Second attachdbg23 on the same Nikon Scan process (20:23 scan, GEM 4 / ROC 0 / 14-bit)
  crashed Nikon Scan during "Digital ROC/GEM Analysis" (20:28).  First attach of the
  session (19:56-20:07) worked and produced the dbg23 dumps.  Treat attachdbg as
  one-shot per Nikon Scan process.
- The dbg23_stat/noise/inlut were computed by the DLL on the RAW scan input, not on
  the GEM-processed output: the saved g4b_16b.tif is post-GEM, so feeding it into
  records() gives a different stat.  To test the chain, scan the same frame with GEM
  neutral / 14-bit (raw) and compare that TIFF against dbg23_stat.bin.

### 14-bit raw + GEM 4 pair (1 Jan, 20:45 AEDT)

- Scanned the same frame again in Nikon Scan with Post Processing off / GEM Neutral / ROC Neutral, 14-bit
  (`raw_16b.tif`, 5959x3946). Uploaded to `gem-re/vmserve/raw_16b.tif` (141,297,300 B).
  Note: the guest's PowerShell `UploadFile` posts multipart; the wrapper was stripped on the host
  (payload starts at the first `\r\n\r\n`, ends at the trailing boundary).
- With GEM neutral the DLL's GEM code never runs, so attachdbg23 dumped nothing - expected.
- Registration between the two scans (g4b_16b, 18:49, and raw_16b, 20:34) is off by (dy,dx) = (4, -6) px
  (zero-shift corr 0.40, aligned 0.82); means 32666 vs 31642 (3 % brighter at GEM 4).
- Nikon GEM 4 band ratios at 14-bit, aligned pair (`band_ratios_14bit.json`):
  600,600 0.163 / 0.073 / 0.045 | 1400,1600 0.272 / 0.088 / 0.057 | 2200,2400 0.194 / 0.087 / 0.054.
  These are far lower than the 8-bit same-session pair (0.44 / 0.18 / 0.16), i.e. the 14-bit
  numbers are not comparable with the earlier table - the two scans differ in exposure and position,
  so this cross-session pair is not a clean baseline.

### 14-bit port run: the port's VST is bit-depth dependent (1 Jan, 20:50 AEDT)

- Port GEM 4 on `raw_16b.tif` (16-bit, 57 s): band ratios vs raw ~10x lower than Nikon's
  GEM 4 on the 14-bit pair - 600,600 0.018 / 0.005 / 0.003; 1400,1600 0.138 / 0.022 / 0.012;
  2200,2400 0.015 / 0.004 / 0.003 (Nikon at 14-bit, per-crop-aligned: 0.16/0.27/0.20 coarse band).
  Registration of the two captures is per-crop (4,-7)(4,-6)(3,-5) - a global shift is not enough.
- Controlled test, same pixels: `raw>>8` as uint8 vs the same 8-bit data x257 as uint16:
  band ratios (coarse/fine) 0.385 / 0.049 vs 0.183 / 0.019 - **the port is not scale invariant in dtype**.
  sigma_density identical (0.0378/0.0532/0.0642), but the measured `floor` differs: 0.327 (8-bit) vs 0.247 (16-bit).
- Cause is `_vst_lut`: LUT[v] integrates f(v)=1/(sigma_d*v*ln10)^2 over **integer value units**, so an
  8-bit and a 16-bit sample of the same brightness are not the same point on the curve; the cumulative
  sum over 65535 steps is not 257x the sum over 255.  The DLL compares in 16-bit scale (inlut is
  3x65536).
- Consequence: the 8-bit-calibrated port cannot be judged against the DLL on 16-bit frames until the
  LUT is normalised to a bit-depth-independent axis (or built the way the DLL builds it from the noise table).

### 14-bit input transform test (1 Jan, 20:55 AEDT)

- Substituting the DLL's own `dbg23_inlut.bin` for the port's VST LUT in
  `reduce_rgb(...,4)` on `raw_16b.tif`: band ratios (coarse/mid/fine)
  crop 600,600 0.165/0.072/0.033 (Nikon 0.163/0.073/0.045); crop 2200,2400
  0.180/0.065/0.026 (Nikon 0.196/0.087/0.054); crop 1400,1600 0.385/0.096/0.049
  (Nikon 0.272/0.088/0.057).  Port's own LUT: 0.405 / 0.401 / 0.245 coarse.
- Port noise table vs DLL (same frame): ch0 59->24 vs 159->51; ch1 29->77 vs
  22->120; ch2 34->72 vs 8->148.  Port `dllmeasure.stat` vs `dbg23_stat.bin`:
  corr ~0, 7445 vs 785 nonzero cells.  records/stat is the next suspect.
- perf4000 0.4.32 built and installed.

## GEM measure: mask table and ctx ranges (1 Jan, 21:50-22:00 AEDT)

- FUN_1000dca0 picks the 17x17 validity mask by mode and dpi: mode 6/7
  dpi>=4000 -> 0x1005f420 (33 zeros, 256 bins), mode 6/7 below -> 0x1005eb10
  (70 zeros), mode 8 below -> 0x1005fd30 (89 zeros, the old MASK_ZEROS).
  dllmeasure.py hard-coded the mode-8 table; LS-4000 at 4000 dpi is mode 6.
  Patched: valid_mask(mode, dpi) + records(mask_mode, dpi).
- ctx ranges from the p119 wine records (the DLL's own array): lmax =
  max level over level!=0 (54937.164 = ctx+0x38), lmin = min nonzero level
  (819.4839 = ctx+0x3c), nmax = max noise (24423.748 = ctx+0x40), 0x44/0x48 =
  means with pmax 65535 / pmin 0.  Patched: ctx over the flagged records.
- With the hi mask on raw_16b.tif: nmax 23297.8 (DLL 24373.06), flagged ch0
  level min 6052.00 (DLL 6052.46) - consistent with the DLL having measured a
  slightly different scan of the same frame (the 20:02 one).
- Still mismatched: port stat 8403/6843/5358 nonzero cells vs DLL 785/644/567,
  corr ~0 in both orientations.  Binning is exact (p119), so next is a dump of
  the DLL's record array in the VM to compare per block.

## Measure layer settles: records and stat match the DLL (1 Jan, 23:15 AEDT)

- Recovered the cancelled Qwen leg (c00314c9) from the journal; re-ran with its
  findings and finished the comparison in the main chat.
- Record dump `p119_records_measure.bin` (mode-6 wine run): 38,766 = 12,922
  blocks x 3 ch x 24 B; int32 flag @0, f32 level @4, f32 noise @8, f32 weight
  @20; block-major over 91 x 142; written = even-even grid (3,266) + corner
  block (141,90).  Input `src_rocC_x257.bin` is interleaved HxWx3 uint16
  (1469 x 2275 x 3 = 10,025,925).
- With `valid_mask()` = MASK_ZEROS (89 zeros, 0x1005fd30) and `block_step=2`:
  flag 3266/3266 per channel; level max|d| 0.0020; noise rel max 1.1e-5;
  weight max|d| 2.3e-6; ctx lmax 54937.1626 (ref 54937.1641), lmin 819.4839,
  nmax 24423.7377 (ref 24423.748), 0x44 60236.0813, 0x48 409.7420.
- The 21:57 mask-by-mode/DPI change was wrong: the mode-6 tables give noise
  6-16% low.  Reverted (tables kept, unused).
- The ctx range is over ALL written records (lmin 819.48) - the flagged-only
  variant (the 21:57 change) gave 1264.68.  Reverted to all records.
- stat vs the DLL's own p119 stat (p119_n2d_measure.bin): corr 0.99996-0.99997,
  mean|d| < 1e-6.  Residual: one cell per channel (max 0.05) = the DLL's corner
  block (141,90) which the port's step-2 grid does not include.
- The dbg23_stat mismatch (785 vs 7445 nonzero) is NOT a port bug: the DLL
  measured the frame as passed in during the scan, while g4b_16b.tif is the
  saved, tone-curved output (port nmax 7143 vs DLL 24373).
- Regression test added: tests/test_dllmeasure_p119.py (PASS).

## Delegated: f9^2 confirmed, noise-table VST measured (1 Jan, 23:35 AEDT)

- Free leg (Qwen): f92 = (1.05818, 1.05818, 1.18400) makes dllmeasure.frame_inlut
  reproduce the DLL's p119 inlut to max|diff| 5e-4/1e-4/9e-4 (rel 1.4e-3, f32
  drift).  n_int (225/225/238) is not in the wine log - it comes from the prior
  solve in gem-re/up/nt_gate_f9.py; the port does not compute n_int yet.
- Free leg (Qwen): gem.reduce_rgb(raw_16b, 4) with VST_NOISE_TABLE=True and that
  f92 -> band ratios 0.697/0.412/0.197 @600,600; 0.824/0.502/0.281 @1400,1600;
  0.787/0.534/0.279 @2200,2400.  Nikon: 0.163/0.073/0.045, 0.272/0.088/0.057,
  0.196/0.087/0.054.  Clip-band LUT: 0.018/0.005/0.003, 0.138/0.022/0.012,
  0.015/0.004/0.003.  The two LUTs bracket Nikon; neither is the DLL's own LUT
  for this frame because the DLL measured a different frame (nmax 24373 vs
  7143 on the saved TIFF).
- Next: dump the DLL's input frame at FUN_10017140 entry in the VM.

## DRAGCore input captured (2 Jan, 00:30 AEDT)

- Rebooted the VM (FireWire wedged after the first attempt: "data transfer
  error" messages), relaunched the agent and Nikon Scan, then ran a GEM 4 /
  ROC 0 / 14-bit scan with attachdbg25 (new breakpoint BP_DRAG at
  DRAGCore 0x1000e4f0 = base+0xe4f0).
- DRAG hit 1..3: stk[1] (param_1) is an array of 16 row pointers per
  channel; the first three dwords are rows 0,1,2 of ch0
  (0x11fc0020, 0x11fc1716, 0x11fc2e0c -> row stride 0x16F6 = 5878 B = 2939
  samples).  Hit 2 and 3 are the same row +0x20 and +0x40 (16-sample step),
  so the blocks advance along x by 16 samples.
- So the 512 B dumps (dbg25_blk_{hit}_{0..2}.bin) are 256 consecutive
  samples of one row strip, not a 16x16 tile.  Sample-strip stats: mean
  64004, min 61291, max 65535, 13.7% saturated (ch0).
- No match to raw_16b.tif or g4b_16b.tif in any channel or orientation:
  256-sample strip correlation 0.43 max, 16x16 shape search 0.62..0.79,
  9 orientations <= 0.62.  raw row 0 is all 65535, the DLL strip is not.
- dbg25 ctx: lmax 65062.9, lmin 5900.4, nmax 25027.1, n_int 40.378 (differs
  from dbg23's 54937/819/24373/13.01) - the in-scan frame differs per run
  and is not the saved TIFF.
- inlut[65535] ch0 2.542 (dbg23 2.627); stat nonzero 792/632/573 (p119
  reference 785) - the measure layer again matches the port's shape.

## FireWire hand-back: scanner enumerates but SBP-2 login fails (2 Jan, 02:30 AEDT)

- After the host-side check (stop VM, rebind 0000:03:00.0 to firewire_ohci), dmesg shows the
  controller up as card 50, fw0 controller GUID 0011066655458319 and the scanner as fw1
  GUID 0090b54001ffffff, then `firewire_sbp2 fw1.0: error status: 0:4` x6 and
  `failed to login to LUN 0000`. So the scanner enumerates but refuses the SBP-2 login; no /dev/sg0 appears.
- `perf4000 status` therefore reports no scanner, and `perf4000 recover` returns rc=0 with no output.
- Handing the controller back to vfio-pci and booting the VM gives a FireWire device the guest
  cannot talk to: Nikon Scan 4.0 stalls on its splash ('Not Responding') and then dies.
  No Preview/Scan, no scan, no dbg26 dump. A VM reboot is not expected to help: the guest
  cannot reach the device until the host login is restored.
- Resolved 02:42: killing the wedged guest `Nikon Scan.exe` and fully stopping the VM restores
  the host login with no power cycle (`logged in to LUN 0000 (0 retries)`, scsi 1:0:0:0,
  /dev/sg0, GUID 0090b54001ffffff). So the refusal was a stale SBP-2 login held by the
  wedged guest process, not the scanner's firmware; a front-panel power cycle is the
  fallback only if killing the holder and stopping the VM does not clear it.
- 02:45 onward: after that login, `perf4000 status` prints the device line and then waits
  (also under `timeout 60`, and `perf4000 recover` likewise times out with no output).
  Diagnosed at 02:50: the process is in `hrtimer_nanosleep` - the 100 ms poll loop of
  `run_cooperative` (session/mod.rs:659), not blocked in a CDB. `_open` waits up to
  READY_TIMEOUT = 180 s for the unit to answer TEST UNIT READY (session/mod.rs:155), so a
  scanner that keeps answering "Working" makes `status` look like a hang for three minutes.
  `_open` prints the device line and then waits in `wait_for_start` on TEST UNIT READY
  (mod.rs:155-186) before any capability or vendor command is issued, so the caps CDB was
  never sent: what answers is TUR, reporting Working. The wait ends in the 180 s timeout
  before the vendor caps are reached (a 60 s wrapper just cuts the loop). The activity
  byte itself is in no artefact yet: one probe with `RUST_LOG=debug` would print the
  `waiting` line (mod.rs:656-658) and name it. That is a stuck unit state (left over from
  the aborted scan / the killed guest session). The sysfs SCSI device reset was tried and
  did not clear it (below); the only lever that has worked is removing the holder, and
  failing that a front-panel power cycle. A stacked probe only repeats it.
- 02:51: `echo 1 > .../device/reset` was refused silently and delete+rescan failed
  (`scsi_alloc_sdev: Allocation failure during SCSI scanning` - a kernel allocation
  failure in the scan path, not a device error, so it says nothing about the scanner),
  after which a rebind of
  `firewire_ohci` again ends in six `error status: 0:4` and `failed to login to LUN 0000`.
  The unit is not merely busy any more - it now refuses the login. A front-panel power
  cycle of the LS-4000 is the next step; the VM stays stopped until the host login reads
  clean again.
- 03:02: the 240 s `perf4000 status` on a clean 02:57 login (`logged in to LUN 0000 (0 retries)`, `sg0` attached) printed `FireWire link looks down (timed out after 180s); reloading firewire_ohci and retrying once` then `cannot open: io error: No such file or directory`. Both halves are the **Python wrapper's** heuristic, not a driver diagnosis: the message is `session.py:121-126` `call_with_recovery`, fired because the exception text matched `LINK_LOSS_MARKERS` (where `timed out` is a marker, `session.py:75-84`); the driver's own error is just `timed out after 180s` (`src/nkscan/src/transport/mod.rs:32`, the TUR wait). **Order matters:** the 180 s TUR timeout comes first, then the wrapper itself unloads and reloads `firewire_ohci`, and the six `error status: 0:4` login refusals come straight after that reload (dmesg 1597647-1597651). So the automatic recovery step may be causing the refusal rather than observing it - a probe with recovery disabled (`session.open_session(recover=False)`) is the next host-side test, and nothing else was tried after the reload, so `host levers exhausted` was too strong before that. A 45 s wrapper only cuts the 180 s wait: a probe needs >= 200 s. If the disabled-recovery probe also times out, the LS-4000 needs a front-panel power cycle.
- Also: the in-guest `agent.ps1` poll loop stopped (and out.txt was removed) at the moment
  `start "" Nikon Scan.exe` was issued; relaunching the agent via Win+R restored it.
- 03:06: recovery-disabled probe on a clean 03:03 login (open_session(recover=False), timeout 240): `TransportError timed out after 180s` - no reload, no login refusal, /dev/sg0 still attached. So the six 0:4 refusals after a recovery reload were a side effect, not the cause: the unit logs in. What the 180 s then is, the 03:03 run did not record: at 02:45 the same wait sat in the 100 ms poll loop (`hrtimer_nanosleep`, `run_cooperative` at `session/mod.rs:659`), i.e. TEST UNIT READY was answering `Working` and the unit never became ready - the 180 s is the poll loop's own deadline (`Error::Transport(Timeout)`, mod.rs:622-624) rather than a dead command; the 03:11 debug run below confirms this reading directly. `RUST_LOG=debug` prints the activity byte and settles it: the debug run at 03:11 (`nkscan.init_logging("debug", "/tmp/nkdebug.log")`, recover=False, timeout 240) logged one line, `waiting activity=ActivatingOperation` - `waiting` is printed on change only (`session/mod.rs:656-660`), so the unit answered TEST UNIT READY with activity=ActivatingOperation for the whole 180 s and no activity other than ActivatingOperation was recorded in that time (change-only printing plus the Timeout error make 'never went idle' a sound inference, not a direct reading). Capability pages answered in this same state, so the unit answers everything except readiness - the fence is readiness, not the wire. The same run logged the features page (`cooperation=HostCooperation(AVERAGING | TRUNCATED)`, execute=[Initialize, ReturnToOrigin, AutoFocus, SetupShading, Other B1/B3/B4/C0/D2/D6, FocusMove, Unload]) and 'this unit has no CCD measurement page', so capability pages do answer. Note the CLI path: `perf4000 status` opens via `_open` in cli.py:45, which calls `session.open_session(device, lock_held=...)` without `recover=False`, so any CLI timeout reloads `firewire_ohci` (LINK_LOSS_MARKERS matches 'timed out') and the six 0:4 login refusals that follow are a consequence of that reload, not a new device fault. Use the library with `recover=False` while diagnosing. Host-side levers are exhausted: the unit is stuck reporting ActivatingOperation and the TUR loop asked nothing of the host (the advertised HostCooperation(AVERAGING|TRUNCATED) is a capability, not a pending request) - the LS-4000 needs a front-panel power cycle.

## VM runbook lessons (2 Jan, 00:55 AEDT)

- agent.ps1 deadlock: the agent runs commands via cmd.exe /c and waits on the
  pipe; a command that does `start "" exe` leaves the child holding the pipe,
  PowerShell blocks until the child exits, and the agent stops answering
  commands (out.txt stops updating).  Use `start "" /b prog <nul >nul` or run
  the program from a separate Invoke-WmiMethod/WMIC process call.  When the
  agent goes quiet, taskkill /f /im powershell.exe over VNC and relaunch.
- vm.pid and vm.sh stop: vm.pid can be left root-owned after a kill, so vm.sh
  stop fails silently; kill the qemu pid directly (sudo kill), rm -f vm.pid,
  then vm.sh start.  A full stop/start of QEMU (not a guest reboot) is what
  clears a wedged FireWire pass-through.
- Greyed Preview/Scan: the FireWire wedge and "no film loaded" look the same,
  a reboot of the VM (or a QEMU cold restart) is the only thing known to clear
  the wedge, PnP error code stays 0 in both cases, and there is no working
  discriminator yet.  Checked 2 Jan 02:09 AEDT: the Device > Film Type submenu
  was fully populated (Positive / Neg (Color) / Neg (Mono) / Kodachrome) while
  Preview and Scan were greyed and a click on Preview did nothing, so the
  submenu does NOT track film presence.  (An empty "-Film-Types-" submenu was
  seen once at 02:55 host, right after a taskkill of Nikon Scan, i.e. a
  half-dead DS rather than an empty holder.)  The state to read is the
  Enable/disable state of the Preview and Scan buttons themselves.
- `twclient.exe list` does NOT prove the bus is alive: it only opens the DSM
  and lists identities (the DS is registered and answers), never OPENDS.  With
  Nikon Scan running, `twclient.exe caps` fails at OPENDS (rc=1) because the DS
  is already open; with Nikon Scan closed it returns OPENDS rc=0 and the cap
  list.
- Film-presence probe (`twclient.exe online`; source harness/twclient.c, ids
  checked against the vendored harness/twain.h): CAP_DEVICEONLINE 0x100f,
  CAP_FEEDERENABLED 0x1002, CAP_FEEDERLOADED 0x1003, each queried with
  DG_CONTROL / DAT_CAPABILITY / MSG_GETCURRENT.  All three return rc=1
  (TWRC_FAILURE) with an empty container, and none of the three is in the list
  the DS returns for CAP_SUPPORTEDCAPS (0x1005), which has 19 entries: 0x0000
  0x1108 0x110c 0x8001 0x8002 0x0001 0x0100 0x1120 0x1112 0x1111 0x111f 0x112b
  0x111c 0x0101 0x0102 0x0103 0x1118 0x1119 0x1005.  So the Nikon DS does not
  implement the standard feeder/online caps and the TWAIN route cannot
  discriminate film presence; the GUI submenu state remains the only working
  discriminator.  Evidence: harness/twain.h (vendored header) and
  harness/twonline.txt (the list/caps/online console output, copy of
  gem-re/vmserve/twonline.txt).  An
  earlier attempt used 0x100A/0x1004 with DAT_STATUS and returned rc=0 with an
  untouched container - that was a wrong-message query, not evidence about the
  DS.


## Parked (2 Jan 2027, 09:05 AEDT)

- Work stopped by decision: GEM 4 is never used over GEM 1, so the last gap
  (in-scan pre-curve frame) is not worth chasing. Records stand as pushed;
  dbg26 not run. Resuming needs a front-panel power cycle of the LS-4000.
- Leftover servers killed (upsrv 8124, xform_srv 8123, http.server 8125),
  /tmp scratch and PROJECTS/Coolscan/serve removed.
- Archived 2027-01-02 09:36-09:50 AEDT into `PROJECTS/Coolscan/_archive/` with
  7z LZMA2 -mx=9 -md=256m -mmt=4 -snl (7z beat xz -9e, zstd -19 and zstd --long=27
  on a 200 MB qcow2 slice: 55.5 / 56.9 / 63.9 / 61.0 MB). Five archives, all
  7z t OK: win7vm.qcow2.7z 5.10G (from 14G), win7_iso.7z 2.23G (2.4G),
  wine32.7z 536M (2.0G), gem_up_tools.7z 1.98G (2.9G), nkfilm_cmp.7z 2.08G
  (2.0G) - 23.3G -> 11.9G. `-snl` is required: without it 7z follows wine32's
  dosdevices/z: symlink (-> /) into /proc and the NAS.
- Originals deleted 2 Jan 10:44 AEDT (win7vm.qcow2, win7_ultimate_x86.iso,
  gem-re/wine32, gem-re/up, gem-re/tools, gem-re/vmserve, nkfilm-f1-comparison,
  nkfilm-gem-comparison); `_archive/` is now the only copy - extract with
  `7z x` from PROJECTS/Coolscan before any resume. Disk 89G free.
