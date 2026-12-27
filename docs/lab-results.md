# Nikon Coolscan LS-4000 lab results, 25 Dec 2026

Two sessions on one frame of the strip loaded in the LS-4000 (roll06 frame 2):

1. Windows VM (qemu + vfio passthrough of the VIA VT6306 FireWire card), Nikon Scan 4.0.3
   driving the same unit - GEM ladder, what Nikon's own software does.
2. Host Linux, nkscan 0.22.0 through nkfilm - focus sweep, multi-sampling noise.

All measurements are on the green channel unless noted. Source TIFFs are 16-bit.

## 1. GEM (Nikon Scan 4.0.3, Digital ICE4 Advanced)

GEM slider 0-4 with Digital ROC fixed at 5, auto focus and auto exposure off.
Each value is a fresh scan of the same frame, so exposure/registration drift
between scans is present; the metric chosen is shift-invariant.

Metric: radial FFT power in the high-frequency band (2000x2000 crop, green plane).

| GEM | hi-band power | vs GEM 0 |
|---:|---:|---:|
| 0 | 268.7e6 | 100% |
| 1 | 213.0e6 | 79% |
| 2 | 160.4e6 | 60% |
| 3 | 123.5e6 | 46% |
| 4 | 53.9e6 | 20% |

Monotonic 5x reduction in fine-grain band energy from GEM 0 to 4. Overall image
standard deviation is nearly unchanged (72.3-73.4), i.e. GEM removes fine grain
without touching tonal structure. Very-fine band behaviour is noisy between
scans (registration), not interpretable from this data.

Files: `gem_pairs/gem0..gem4.tif` (first pass, ROC 0), `gem_pairs/gx0..gx4.tif`
(clean ladder, ROC 5), `gem0b.tif` repeat of gem0.

Not achieved: an exact input->output pair from the DLL directly. DRAGNKL1.dll
exports `DRAGNew(n)`, `DRAGSetFloatParameter`, `DRAGProcess`, `DRAGUseDefaultParameters`,
`DRAGInit`, `DGAGInit`, but requires a pre-initialised state (the "normalized,
downsized, median filtered image" step and a grain-strength estimate built from
the scan buffer) that Nikon Scan sets up internally; calling it standalone from a
32-bit MinGW probe (works: `DRAGNew(2)` returns a non-zero handle, `DRAGNew(0/1)` = 0)
is the next foothold. Not attempted further today.

## 2. Focus sweep (nkscan 0.22.0, --focus position, 1200 dpi)

Same frame, fixed absolute focus position (lens steps), exposure free.
Metric: Laplacian variance / image variance (sharpness, scale-free).

| focus pos | lapvar/var |
|---:|---:|
| 0 | 0.0010 |
| 80 | 0.0014 |
| 160 | 0.0126 |
| 200 | 0.1123 |
| 210 | 0.2995 |
| 215 | 0.3913 |
| 220 | 0.4242 |
| 225 | 0.3396 |
| 230 | 0.2133 |
| 240 | 0.0665 |
| 260 | 0.0058 |
| 280 | 0.0037 |
| 323 | 0.0016 |

Very sharp peak at ~218-220 for this frame: a 2x drop in sharpness at +-10 steps,
and effectively defocused beyond +-40. The autofocus position chosen by the unit
is in the same region (autofocus runs at scan time). Depth of focus is a few
tens of lens steps.

Frames: `lab/focus/{p,q,r}*/f_2.tif` at 1200 dpi (resampled 1333).

## 3. Noise floor: --samples and --superfine and --passes

Frame 2, 1200 dpi, focus fixed at 220, --lock-ae so exposures identical.
Metric: high-pass noise estimate in a 256x256 flat patch (least-textured block):
sqrt(mean(laplacian^2)/6), counts of 65535.

| scan | noise est | global std |
|---|---:|---:|
| --samples 1 | 758.1 | 8175 |
| --samples 2 (default) | 727.5 | 7882 |
| --samples 4 | 739.6 | 8043 |
| --superfine --samples 2 | 739.2 | 8033 |
| --passes 4 --samples 2 | 730.9 | 7956 |

Reading: samples 1->4, superfine and 4-pass all move the flat-patch noise by
<5%, with no consistent direction (samples 2 came out lowest); the spread is
exposure drift between runs (means 14110-14630). The
noise in a flat area is dominated by film grain, not by CCD read noise; the
scanner's per-line multi-sampling is not the limiting term. This is the answer
to "does multi-sampling help": it removes a small electronic-noise component that
is already small relative to film grain at 1200 dpi.

Files: `lab/lab_s1/`, `lab/lab_s4/`, `lab/lab_sf/`, `lab/lab_p4/`.

## 4. mkscan library reference notes

- `Session.calibrate()` (new in 0.22.0) and `focus_range` capability: probe
  failed with command sequence error while a scan was in progress; no reading
  obtained. Earlier working-day feature test confirmed `calibrate` exists and
  refuses when film is loaded.
- `Session('/dev/sg0')` open while another process scans gives SCSI command
  sequence error 05/2C/00 - expected, one session at a time.

## 5. Film-plane focus map (26 Dec, autofocus across the strip)

Autofocus position the unit chose for each frame, 1200 dpi, film rest sitting
in the same holder:

| frame | autofocus position | result |
|---:|---:|---|
| 1 | 223 | focused |
| 2 | 226 | focused |
| 4 | 228 | focused |

Spread of 5 lens steps over the whole strip. Against the sweep in section 2
(a 2x sharpness loss needs ~10 steps) that is inside the depth of focus: the
film plane is flat to within the scanner's margin, and one fixed focus position
(around 220-228) serves the whole strip. Frame 1 and 4 centre crops are featureless
(sharp score 0.0) so only the position is meaningful for them; frame 2's
sharp score 5.18e7 at 226.

## 6. On-board ICC profiles (`nikon_profile(film)`)

223,276 bytes each, v4.0.0.2000, desc `LS4000LS40_N` / `_P`.
- negative  sha256 ac2ee9a9...   (lab/profile_negative.icc)
- positive  sha256 060526d4...   (lab/profile_positive.icc)
- slide     identical to positive (060526d4...)

Same file structure, same desc/cprt/whitepoint/XYZ/rTRC/gTRC/bTRC tags, same
A2B0 LUT length. Negative vs positive differ in the A2B0 CLUT (mean abs 1481 of
65535, max 18530, correlation 0.9446) and the header.
The profile read off the unit is NOT the one Nikon Scan installs: the bundled
`NKLS4000LS40_N.icm` has an identical desc and identical matrix/TRC tags but a
different A2B0 CLUT (24,441 of 221,249 bytes differ). So Nikon Scan ships a
retuned LUT, the scanner's own copy is the original.

## 7. Digital ICE: Nikon firmware vs our own cleaner

Same frame, 4000 dpi, two scans: `--clean` (hardware, `cleaned` reports 13,813,378
pixels rebuilt) and no clean (`cleaned=None`).

| | pixels changed | mean abs diff | fine detail (lapvar) |
|---|---:|---:|---:|
| hardware ICE | 100% | 691 | 5.21M |
| nkfilm ice.py | 0.06% (13,567 px) | 3039 on those | 8.59M (unchanged) |
| neither (raw) | - | - | 8.59M |

The hardware ICE path moves essentially every pixel (it re-renders the whole
frame) and costs ~39% of Laplacian variance - the fine-detail loss recorded in
RESEARCH.md is real and large. Its changed set is a strict superset of ours (all
13,567 of our dust pixels are in it). Our mask touches 0.06% of pixels and
leaves detail alone.

At matched exposures (2000 dpi, exposures pinned to the raw scan) the ICE pass
still returns a much brighter rendition (G mean 9738 vs 2965) and 66% of pixels
changed, so the hardware path is not a pure dust repair: it also changes the
rendition. The 4000 dpi pair's 100% figure reflects that.

## 8. Dark frame / flat field: blocked by the exposure floor

`--exposure 0.002 --no-clip-guard` was meant to give a near-black frame. The
driver clamps to the unit's minimum exposure: requested 0.002x, exposures came
back 55114/38254/33974/118173 for R/G/B/IR (metered 68780/47896/43516/148582) -
0.8x, not 0.002x. The minimum-exposure frame still has mean 10073 of 65535
(15% of full scale). So there is no software path to a true dark frame: the
black-level pedestal has to be taken from the minimum-exposure reading, not from
darkness.

Flat field via the "blank" frame 3: the frame is not uniform (row-mean std 26%
of mean, picture edges present), so it is not a usable flat-field source. Column
structure of its green plane: column-mean std 2.0% of mean, fine deviation from
a 64-column smooth 4.5% of mean - CCD shading is already within a few percent.

## 9. Not done / blocked

- Kodachrome ICE by correlation: the loaded strip is ordinary colour negative;
  the method needs a Kodachrome (or silver B&W) frame where the IR plane carries
  picture instead of clear film.
- True dark frame: blocked by the exposure floor above.
- `Session.calibrate()`: needs an empty holder; film was loaded.

## 10. GEM input->output pair: status (26 Dec)

Two routes tried; neither produced an exact pair yet.

1. **Nikon Scan on a loaded TIFF (gx0.tif)**: the file loads and displays, but the
   Digital ICE4 Advanced palette is disabled for a loaded image - "Enable Post
   Processing" (which holds the Digital ROC / GEM sliders) stays greyed. GEM is
   only reachable inside a scanner capture, so a pair cannot be made by
   re-redrawing a saved scan. (The gx0..gx4 ladder stands as the best data:
   separate scans, GEM 0-4, identical settings otherwise.)
2. **DRAGNKL1.dll direct**: the exports are C++ objects behind a vtable.
   - `DRAGNew(2)` = the grain-reduction-only object (vtable 0x10059300); types
     0,1,3.. are refused.
   - `DRAGUseDefaultParameters` sets three floats at +0x1c0..+0x1c8 (all 1.0).
   - `DRAGSetFloatParameter(h, 1|2|3, f)` writes those three floats.
   - `DRAGInit(h, struct*, &a, &b)` validates a ~0x110-byte image-info struct
     (reads +0x34, +0xfc, +0x104, +0x10c) and then calls the object's vtable.
     The struct layout and the row-pumping order (DRAGBegin /
     DRAGSetAvailableInputRow / DRAGProcess / DRAGGetCurrentOutputRow /
     DRAGComplete) still need to be reconstructed from NikonScan4.ds.

State: scanner film ejected, VM shut down, FireWire back on firewire_ohci.
Reopen: `./vm.sh firewire-vm && sudo ./vm.sh start` (VM desktop at VNC 5900),
`~/AIWorkspace/gem-re/vtype.py` drives it (`type`, `click`, `key`, `capture`).

## 11. DRAGNKL1 / DRAGInit reverse-engineering notes (26 Dec)

Export map (DRAGNKL1.dll, base 0x10000000):
DRAGNew 0x10001010, DRAGInit 0x10001140, DRAGUseDefaultParameters 0x100012a0,
DRAGSetFloatParameter 0x100012c0, DRAGBegin 0x10001190, DRAGProcess 0x100011d0,
DRAGGetCurrentOutputRow 0x10001260, DRAGComplete 0x10001200, DRAGSetAvailableInputRow 0x10001280.

DRAGInit is cdecl: DRAGInit(obj*, info*, int* a, int* b). It checks obj!=NULL (-4 if null) and
tail-calls 0x10001bd0 (this=obj, info, a, b). 0x10001bd0 then jumps into 0x10001dd0, which

- copies the info block (WORD size 0x11c at +0) into obj+0x54 up to min(size, 0x11c) bytes
- validates bit depth (info+0xc) in {8,10,12,14,16}, channels (info+4) in {1,2},
  info+8 == 1, info+0x18 in {0,1}                (function 0x10001d50)
- checks geometry: x2=+0x48, x1=+0x4c, y2=+0x54, y1=+0x50, limits +0x3c (x) and +0x40 (y);
  for mode (+0x78) 1: x2-x1>=16, y2-y1>=16; for mode 0/2: >=0x200; and x2<=limit_x, y2<=limit_y.
  A failure here returns -17 (0xffffffef).
- mode/type compatibility (0x10001bd0) returns -25 (0xffffffe7) when the object's image-type
  code (obj+0x1290) clashes with the struct's mode field.

Probe results in the VM: DRAGNew(2) = valid handle; DRAGUseDefaultParameters = 0;
hand-built info block (size 0x11c, 2ch, 16-bit, geometry inside limits) -> DRAGInit = -17.
So the struct is close but a field (or the mode/type pairing) is still wrong.
Proxy-DLL plan was abandoned: replacing DRAGNKL1.dll in TWAIN dir stops Nikon Scan
enumerating the scanner ("no active devices") - original DLL restored.

### 11a. DRAGInit calling convention + validator codes (26 Dec)

- Export map by IAT (NikonScan4.ds): DRAGNew=0x130044, DRAGBegin=0x130050,
  DRAGInit=0x13004c, DRAGProcess=0x130034, DRAGSetAvailableInputRow=0x130038,
  DRAGComplete=0x130040, DRAGDelete=0x130058, DRAGAbort=0x130060,
  DRAGEnd=0x13005c, DRAGSetStatisticsImageInfo=0x130054, DRAGLoad=0x130048, DRAGUnload=0x13003c.
- DRAGInit(this, info, p3, p4) is **cdecl** (4 args, caller pops). It checks this!=0
  (else -4) and calls 0x10001bd0, which copies info[0..0x11c] into this+0x54.
- Info block is 0x11c bytes, copied to this+0x54. Fields read (offsets in info):
  0x00 WORD size, 0x04 channels (1|2), 0x08 must be 1, 0x0c bit depth (8,10,12,14,16),
  0x14 (<= ylimit-1), 0x18, 0x1c, 0x20/0x28/0x2c callback pointers, 0x34 pairing selector,
  0x3c xlimit, 0x40 ylimit, 0x48 x2, 0x4c x1, 0x50 y1, 0x54 y2, 0x78 mode.
- Validator return codes (0x10001d50): -10 bitdepth, -11 channels, -12 [8]!=1, -13 [0x18] not 0/1.
- Pairing check (0x10001bd0): info[0x78]==1 conflicts with this+0x1290 in {2,5,6}; info[0x78]==0 conflicts with {10,11}.
  DRAGNew(2,0,0) yields this+0x1290 = 2 -> mode 1 → -25. Use mode 0 or 2.
- Geometry (mode 0/2 path, 0x10002113): y2-y1 >= 16, x2-x1 >= 16, y2<=ylim, x2<=xlim.
  Mode 1 path requires spans >= 0x200 (512). Failure: -17 (0xffffffef).
- DRAGInit calls three function pointers from the info block: info+0x20 (alloc-like),
  info+0x28, info+0x2c (free-like), plus reads WORD at *p4 (0x0c in the .ds).
  In NikonScan4.ds these are 0x10018390 and 0x10018990 (per-scan buffer callbacks).
  With zero callbacks DRAGInit crashes calling null; with crude stubs it still crashes
  — so the callbacks' semantics matter (they fill scan-line buffers from the TWAIN side).
- Conclusion: a standalone GEM call needs reimplementing those .ds callbacks against
  a fake scan buffer; realistic next step is a debugger (WinDbg / OllyDbg in the VM)
  or DynamoRIO to record the real DRAGInit arguments and callback traffic during a scan.

## 12. Debugger run: the real DRAGInit struct from Nikon Scan (26 Dec)

attachdbg2.exe (Debug-API attach, breakpoints at the three exports) against a live
GEM preview (GEM 3 / ROC 5), preview completed, all breakpoints hit. Raw log:
lab/drag_init3.log.

info struct as passed by NikonScan4.ds (0x11c bytes):

| off | value | meaning |
|---|---|---|
| 0x00 | 0x11c | size |
| 0x04 | 1 | channels (this preview run) |
| 0x08 | 1 | flag |
| 0x0c | 0x10 | bit depth 16 |
| 0x10 | 0x7d0 | 2000 (dpi hint) |
| 0x14 | 0xba2 | 2978 |
| 0x20 | 0x028a8390 | callback 1 -> this+0x74 |
| 0x24 | 0x028a8990 | callback 2 -> this+0x78 |
| 0x28 | 0x028a6b40 | callback 3 -> this+0x7c |
| 0x2c | 0x028a6b80 | callback 4 -> this+0x80 |
| 0x30 | 0x028a6ba0 | callback 5 -> this+0x84 |
| 0x34 | 0 | pairing selector |
| 0x38 | 0x015722e8 | host context value |
| 0x3c / 0x40 | 0x7b5 / 0xba3 | x limit / y limit (1973 / 2979) |
| 0x44 | 3 | |
| 0x48 / 0x4c | 0x6b9 / 0xfc | x2 / x1 (1721 / 252) = 1469 wide |
| 0x50 / 0x54 | 0x15e / 0xa41 | y1 / y2 (350 / 2625) = 2275 high |
| 0x78 | 0 | mode |

Calls seen (cdecl, this first):
- DRAGInit(this, info, &a3, &a4) once per scan
- DRAGBegin(this, &p) -> 0x10002860
- DRAGProcess(this, 0x64, &rows, &val) repeatedly -> 0x100028e0: it stores arg2 at
  this+0x1e4, asks the object's vtable [v+0x40]/[v+0x30], computes min(rows,100)
  into *a3 and a count into *a4. It is a *query* (how many input rows to supply),
  not the row pump - the row feed is via other exports (DRAGSetAvailableInputRow).

The five callbacks live at this+0x74..0x84 after Init copies the struct to this+0x54.
They are the host's allocator/row functions - the standalone re-host needs
stub-compatible replacements for each (call sites at 0x100025c0/0x10002619/
0x10002636/0x10002750).

So: the struct shape and call protocol are now known exactly; what remains for a
clean input->output pair is implementing the 5 host callbacks (or intercepting the
row buffer in the live process at DRAGSetAvailableInputRow).

## 13. GEM callback buffers captured via the debugger (26 Dec)

attachdbg5.exe (breakpoints on the DLL's own callback call sites) dumped the memory behind the five
host callbacks during a GEM 3 / ROC 5 preview. Six dumps recovered (chunked upload): a1, a2, a4, a5,
a6, a7 in lab/dumps/.

What they are:
- a4 (CB_78_call1 @0x09ea6208, 5 snapshots appended): the GEM *analysis image*: 302-wide 16-bit,
  rows stride exactly 302 u16, 217 rows per snapshot = 65534 bytes (65536 block minus 2), 5
  snapshots stacked = 1085 rows. Boundary row correlation 0.80-0.88 (same as within-band) →
  contiguous bands of one 302 x 1085 downscaled plane, not separate images. Scale vs frame
  (1469 x 2275): x /4.86, y /2.10 - non-integer, matches "downsized" in the DLL strings.
- a5 (CB_78_call1 @0x0157230c): not an image - diagonal stripe pattern, a test/dither-like buffer.
- a1/a6: identical first bytes at different addresses (same scratch block mapped twice),
  autocorrelation broad (smoothed plane), stride ~604 = 2x302 - a second filter scale.
- a2/a7: same address 0x01572354, first bytes look like a small control struct
  (0x08507040, 0, 0x01572378, 3) - bookkeeping, not pixel data.
- a6 has no stride (noise-like) - free/scratch memory.

So the callbacks are geometry/scratch bookkeeping, not the pixel row pump: the actual GEM in/out
row buffers stay inside the DLL (allocated through CB_alloc_7c: 5 x 6884 = 1721 float32 rows) and
are never exposed via exports (DRAGGetCurrentOutputRow / DRAGSetAvailableInputRow were never
called by NikonScan4.ds - it drives the DLL only by DRAGInit/Begin/Process/Complete + the five
callbacks).

Net: an exact same-scan input->output GEM pair was NOT obtainable this way without further RE of
the DLL's internal float pipeline. The gx0..gx4 ladder (separate scans, GEM 0..4) remains the
quantitative reference for GEM strength; the analysis plane confirms GEM works on a ~5x/2x
downscaled copy.

### 7a. ICE exposure check (26 Dec, matched exposures)

At 2000 dpi with the *same* exposure tuple passed to both scans (plain_2k.tif vs ice_2k.tif,
frame 2, IR on), the hardware-ICE rendition is ~3x brighter at every channel:
R 2572 -> 7538 (2.93x), G 2965 -> 9738 (3.28x), B 2888 -> 8136 (2.82x).
Channel-correlation matrix shows no permutation (best corr 0.66, all pairs similar), so it is a
tone/gain change in the ICE path, not a channel swap. At 4000 dpi the metered exposures differ
slightly between raw and ICE runs (red 68780 vs 64062 etc, ~7%) - the two cannot be compared for
brightness directly. So: hardware ICE changes the rendition (about 3x gain), not just dust.

## 14. Native path: the DLL runs under Wine on the host, API decoded (26 Dec)

Wine 32-bit prefix (`~/AIWorkspace/gem-re/wine32`) loads DRAGNKL1.dll and drivers the exports (`drag/probe8.c`, `probe9.c`). No VM needed for development; the goal is a native reimplementation.

Call contracts read from the export thunks and the NikonScan4.ds callers:

- `DRAGNew(2,0,0)` -> object. `DRAGUseDefaultParameters(obj)` -> 0. `DRAGInit(obj, info, &a, &b)` -> 0 with the 0x11c info struct.
- callbacks are the 5 pointers in info+0x20..0x30: `cb(out**, size)` alloc (both args are (void** out, unsigned size) - the order matters), `cb74(desc*, buf, n, 0)` data-descriptor, `cb78(ptr, ptr, n, 0)`, `cb80(ptr)` free, `cb84(base, n, n, void** out)` arena-reserve (result must be >= base).
- `DRAGBegin(obj, &b)` -> 0; allocates 20,051,850 + 3x262,144 + 947,232 bytes via cb7c, calls cb74 once with the big buffer.
- `DRAGProcess(obj, n, int* progress, int* status)` is a POLL not the worker: progress = rowsDone*100/total (cap 100, from obj+0x1d0 / obj+0x1ec), status from obj+0x1d8.
- `DRAGGetCurrentInputRow(obj)` returns obj+0x1cc; `DRAGGetCurrentOutputRow(obj)` returns obj+0x1d0 (row counters, not pointers).
- `DRAGSetAvailableInputRow(obj, n, int* out)` (thiscall, cdecl from the export): obj+0x1dc = n, *out = 0. NikonScan4.ds calls it as (obj, rows-1, &out).
- `DRAGComplete(obj)` closes; the .ds error checks use -19 (0xffffffed) and -16 (0xfffffff0).

Harness state after the fix: DRAGInit 0, DRAGBegin 0, all callbacks called, DRAGProcess returns progress 65/status 0 without crashing (probe9.exe). Still missing: how scan pixels enter (cb74 descriptor) and the pass that computes the actual grain reduction.

## 15. Harness reaches 100%: arena allocator + big SetAvailableInputRow (26 Dec)

Two fixes made DRAGProcess run to completion under Wine (probe14/15/18 in drag/):

- cb7c must hand out memory from ONE bump arena. The DLL computes row counts as (ptr - base)/stride, so separate mallocs gave nonsense row counts and crashed at 0x1000d509 / 0x1000d36a. With VirtualAlloc(160 MB) + a bump pointer the same "size=0" alloc returns a valid neighbour and the flow continues.
- DRAGSetAvailableInputRow(obj, n): the value must be LARGE (2900). With n=50..200 the pipeline stalled after the first DRAGProcess chunk; with 2900 each time it advanced 46-65% -> 96% -> 100%. So n is "rows available from the current position" and must cover the whole strip.

Flow observed (probe18): Begin (no allocs) -> DRAGProcess #0 (allocates n1 20,051,850 + 3x262,144 + 947,232 via cb7c, cb74(rect,buf)) -> #1 (allocates 2,663,040 + 887,680, frees n1, cb7c(0), cb78, frees all) -> #2 100%.

Input goes into the n1 buffer (the 20 MB block handed to cb74): filling it in cb7c (probe18) changes the three 262,144-byte blocks at arena offset 20,051,856 / 20,314,000 / 20,576,144 (three per-channel working arrays - identical with zero input, different with a pattern, so they are computed from the input).

Still open: where the OUTPUT leaves the DLL (cb78 is called once near the end with (desc, 16-byte block, 0)); that is the next thing to trace.

## 16. Callback roles, buffer sizes, where the output is not (26 Dec)

- `cb74` is the INPUT FEED: called with the rect descriptor `(x2=1721, x1=252, y1=350, y2=2625)` and the 20,051,850-byte block. That size is EXACTLY `1469 x 2275 x 3 x uint16` (1469 = 1721-252, 2275 = 2625-350): the full 3-channel 16-bit frame rect. Filling it with a ramp (probe19/21) changes the working arrays, so the DLL reads it as the scan.
- `cb78` receives a 16-byte parameter block whose first float is 3.0 - the GEM level passed in (0x40400000), then 0x1003, 0x10000, 0xffff. It is a parameter acknowledgement, not output.
- `DRAGComplete(obj)` -> 1 (a predicate: true if obj+0x44 or obj+0x50 set).
- After a full 100% run, the input block is byte-identical to what was fed (checked), so the output is not written back in place.
- Working buffers after the run (arena offsets): n2..n4 = 3 x 262,144 B (65,536 floats each = 256x256 FFT blocks), n5 = 947,232 B, n6 = 2,663,040 B = 3 x 887,680 B (three per-channel float planes, 221,920 floats each), n7 = 887,680 B. In n6, the per-channel float planes are 364-float periodic (the flat synthetic ramp has 1469 period, so the plane is a downscaled analysis copy, scale ~4x) - not the image output. n6 plane 0 holds ~0.82 values (weights), planes 1-2 ~7.6e6/7.5e6.
- obj dump (8 KB): vtable 0x10059300; fields record buffer sizes 262144 x3 (word 133-135), 947232 (136), 2663040 (451), 887680 (452), height 2275 (1189). No arena pointer to an output image.
- NikonScan4.ds side: its cb1 (0x10008390) is a ring-buffer consumer that loops calling 0x10007940 - i.e. the REAL host drains rows through a ring structure, which a harness stub does not emulate. Output likely comes through that same row-drain path.

Background theory: CA2309002A1 "Digital film grain reduction" (J. M. Shekter, 2000; the ASF/Digital GEM lineage) describes Multi-Channel Bayesian Subband Coring - grain PSD modelled per channel, coefficients estimated in a subband domain with cross-channel correlation. Useful as the model to compare a native implementation against; the DLL itself works on 256x256 FFT blocks (n2..n4) so its core is frequency-domain coring too.

## 17. The .ds callback implementations identified (26 Dec)

NikonScan4.ds ImageBase 0x10000000; in the debugger run (base 0x028a0000-area) the info struct carried
0x028a8390 / 0x028a8990 / 0x028a6b40 / 0x028a6b80 / 0x028a6ba0 = RVAs 0x10018390 / 0x10018990 /
0x10016b40 / 0x10016b80 / 0x10016ba0:

- info+0x20 -> 0x10018390: big routine; reads a 4-dword rect, computes area, calls 0x10017710 - the row reader.
- info+0x24 -> 0x10018990: same 4-dword rect + area, calls [0x1011f144]; runs a second pass over rect rows.
- info+0x28 -> 0x10016b40: alloc (call [0x10130924], stores *out, logs 0x44524147 "DRAG" on failure).
- info+0x2c -> 0x10016b80: free (call [0x10130928]).
- info+0x30 -> 0x10016ba0: arena clamp with a global limit 0x1016242c.
- 0x10007940 (called from .ds's own ring drain at 0x10008390) is a linked-list node pop + free - the .ds row ring, unrelated to the DLL callbacks.

Harness re-run (probe21) ends with cb78(rect-ish, 16-byte block, 0) once - same single call as the real
Nikon run's cb2 (CB_78_call2). So the callback pairing in real life is: cb1 (0x10018390) called 5 times
per frame (CB_78_call1 n=1..5 in dbg6c) = per-block row transfers; cb2 once = setup.

Remaining unknown: the 5-call pattern of cb1 in Nikon's real run vs 1 call in the harness means the real
host's cb1 returns data/rows the DLL consumes in a loop (the harness cb74 returns 0 and does nothing), so
the real output is threaded through those 5 calls. Reproducing it means implementing 0x10018390's
ring-read semantics in the harness: the DLL pulls rows from the host there, not the other way round.

## 18. Harness: DRAGProcess budget, DRAGEnd, and the block function we cannot reach (26 Dec)

- DRAGProcess(obj, n, &progress, &status): n is a WORK BUDGET per call (n=1 -> 0%, n=16 -> 1%,
  n=100 -> 42%, n=1000 -> completes at once). It is not "rows".
- Hidden .ds driver loop (0x10019dfd..): DRAGProcess -> DRAGComplete(obj) (nonzero = done) ->
  if not done: bump row counter -> DRAGEnd(obj, &st). .ds CALLS DRAGEnd EVERY ITERATION.
  DRAGEnd (0x10002d30) runs vtable +0x1c/+0x24/+0x28 and writes status; it frees the working
  buffers. Calling it after the first DRAGProcess in the harness makes the NEXT DRAGProcess
  crash at 0x100039a0 (null read) - so the harness must not call DRAGEnd between process calls.
- The block processor 0x100030e0 is the ONLY code that calls [obj+0x74] (0x100032a6) and
  [obj+0x78] (0x100033ad) - the 5x CB_78_call1 pattern from the real Nikon run. It is not
  reached from DRAGProcess in the harness. Its address appears only in a pointer table at
  file offsets 0x59170, 0x591f0, 0x59270, ... (0x80 stride) = GetDRAGProcessInstructions
  instruction table.
- The harness's single cb74 call comes from 0x100056db (call [esi+0x3ac], a copy of the
  callback), and its single cb78 call from 0x10003e29 - different call sites.
- Noisy input (LCG noise + gradient) is NOT modified in place: input block byte-identical
  after a full 100% run. Output is therefore produced only by the 0x100030e0 path.
- DRAGEnd/DRAGAbort share code at 0x100011b0 -> 0x10002d30; DRAGComplete 0x10001200 -> 0x10002d70.

## 19. Direct block-processor call: output captured (26 Dec)

- Calling DRAGNKL1+0x30e0 directly (thiscall: this, req, rng, rows) after a full DRAGProcess run gets into the real row exchange: cb7c allocates a fresh 20,051,850-byte block, cb74 asks the host for input rows, cb78 hands back the block.
- The request struct needs req[1] = width (1469) as well as the rect — with req[1]=0 the working alloc came out zero-sized.
- The row loop ends when cb78 returns non-zero (its return is stored at [edi+0x1d8] and tested at the loop head).
- Dumped the first output block (blkout2.bin, 20,051,850 B = 2275x1469x3 u16): contains the input ramp transformed — 2.97% of samples differ from the fed ramp (per channel 3.2/2.9/2.9%), channel means 2150 / 2015 / 2972 vs fed 2137 / 2000 / 3000. So GEM really ran on our input.
- Harness: probe32.c. Next: feed a noisy real image and loop all blocks to build the true in->out pair.

## 20. Block exchange: input consumed, output buffer stays zero (26 Dec)

Ran the block processor (0x100030e0) against a real synthetic 1469x2275 grainy frame
(src.bin, gradient + sigma 150 noise). Sequence per iteration:

  cb7c(20051850)  -> output buffer Ob
  cb7c(0)         -> second buffer Sb (fallback when first alloc returns 0)
  cb74(rect x 252..1721 y 350..2577, buf)  -> host supplies 2227 input rows  (fed from src.bin)
  cb78(rect w=1469 y 0..2275, Ob)          -> DLL hands Ob back: all zeros
  ... then cb74 with y 2601..2625 (24 rows), then empty rects y 2625..2625 forever

Copy loop between the two callbacks (0x100032e4..0x1000335e) copies WORDs from Sb
([esp+0x1c]) into Ob ([esp+0x10]) with a 0x60-byte row stride. Sb came out zero-sized
because cb7c returned 0 ("failure") so the DLL took its fallback branch and asked for a
second buffer of size esi = rng[3]*width*ebx — computed 0 with our struct.
So the processed rows live in Sb, which our rng struct makes empty. Next: correct the
rng struct (arg3) so Sb gets a real size; then cb78's Ob should carry data.

Loop exit: [obj+0x1d8] != 0 -> break; that dword is the return value of the last cb74/cb78.
cb78 returning 1 ends the loop cleanly (verified: blk -> 1).

Also: probe36 continued the loop to 31 iterations - Ob stayed zero throughout, and cb7c(0)
keeps being requested because our cb7c always returns 0.

### 20a. cb7c return value is a success/failure flag (26 Dec)

cb7c returning 1 (instead of 0) makes DRAGProcess return -16 (0xfffffff0) and the block call
produce no cb74/cb78 at all -> cb7c must return 0 on success. The `cmp eax,0 / jne` in the
block function is therefore "if the FIRST alloc failed (non-zero = failure) take the
fallback branch", and with cb7c=0 the second cb7c(esi) is a real second buffer whose size
esi = rng[3]*width*ebx currently computes to 0 with our rng struct. The rng field that
feeds ebx is the remaining unknown (rng struct layout we guessed as {?, w, h, ch}).

## 21. Block-call argument order confirmed; second-alloc size still 0 (26 Dec)

Tried the alternate argument order (rng, req) instead of (req, rng):
  - with (rng, req): first cb7c size=0, second 20051850, cb74 x 1721..252 (inverted rect) -> wrong.
  - with (req, rng): first cb7c 20051850 (1469*2275*3*2), rect x 252..1721 correct -> CONFIRMED correct order.
Setting rng[4..7] = 1721,252,350,2625 (hoping the +0x10 rect the block fn reads from arg3) did not change
the second allocation size (still 0), so the struct arg3 is not indexed the way the disassembly
reads off the pushed-frame offsets suggest; mapping arg->offset needs a debugger or a live dump of
the frame inside the DLL rather than more guessing.

Net: session ends with the block loop runnable, correct arg order known, second buffer still
zero-sized so cb78's output buffer remains empty. Next concrete move: put a breakpoint (the debug
API harness worked before) on 0x100031a9 while the block function runs and read the register
values, which settles the struct layout in one shot instead of trial and error.

## 22. Block output semantics: flat-field test and copy-site registers (26 Dec)

- Flat input (all 1000): block output is 1000 everywhere except 16-px-wide zero holes in every row
  (row0 at cols 360-375, 834-848, 1308-1322; holes shift left 48 px per row). So the block output
  *is* a copy of the input image, stored in a strided/tiled layout, not a filtered image.
- Breakpoint at the copy site (DRAGNKL1+0x331c) on the noisy source: eax=dst 0353ad60,
  ecx=src 04849150 (Sb), ebx=2227 rows, edx=1469 words/row. The loop copies 1469 words then
  advances dst by 0x60 bytes, in an outer strip loop (0x100032e0..0x1000335e) - the strided
  layout that produces the diagonal holes.
- The previous "no correlation" result was this layout artefact, not GEM processing: the block
  function at 0x100030e0 is the host<->DLL row-transfer stage (pack/unpack), not the grain filter.

Open: where the grain-reduction stage lives. Next: follow DRAGProcess' vtable worker
(0x10002980) or the GetDRAGProcessInstructions table entries other than 0x100030e0.

## 23. DRAGProcess stage with real input: progress to 100%, empty output rect (26 Dec)

Set g_inblk (cb74 fills rows from src.bin during the DRAGProcess stage too):

- DRAGProcess #0 calls cb74[0] exactly once with the FULL frame rect (x 252..1721, y 350..2625) -> the
  DLL takes the whole 2275-row input frame in the first call.
- Progress then climbs 42% -> 71% -> 93% -> 100% over DRAGProcess #0..#3 with the 3x262144 +
  947232 + 2663040 + 887680 working allocations.
- Near the end cb78 is called ONCE with a zero rect (w=0, y 0..0, buf = the 16-byte n=8 alloc).
  - returning 1 from cb78 there makes DRAGProcess return -16 (0xfffffff0)
  - returning 0 lets it finish at 100% and DRAGComplete -> 1
- So with correct input the DRAGProcess path runs to completion, but the output rectangles it
  offers are empty: the "rows ready" state the DLL reads is never advanced by anything we do.
  (Likely tied to DRAGSetAvailableInputRow / the +0x1cc/+0x1d0 counters: we always hand it
  n >= total rows in one call.)
- The 0x100030e0 block transfer remains the only proven row in/out path (rect-strided copy, §22).

Next: the "rows available" protocol of the DRAGProcess loop, i.e. what makes cb78 receive a
non-empty rect (the .ds driver at 0x10019dfd is the reference).

## 24. The .ds driver loop decoded (26 Dec)

Thunk map (6-byte jmp [IAT] entries at 0x1011da20+):
  2c=DRAGSetAvailableInputRow  32=DRAGUnload  38=DRAGDelete  3e=DRAGNew  44=DRAGLoad
  4a=DRAGBegin  50=DRAGSetStatisticsImageInfo  56=DRAGInit  5c=DRAGEnd  62=DRAGComplete
  68=DRAGProcess  26=DRAGAbort

Driver (0x10019d90..0x10019fc1), per iteration:
  1. DRAGProcess(obj, edx, &a, &err)           (0x10019e3f)
  2. if 0: progress = (rowsDone*100 + edx)/total  or edx if [esi+0x2c]
  3. DRAGComplete(obj)  (0x10019ee6) -> if == 0  => not finished => jump to 0x10019fa1 (loop)
  4. if != 0: rowsDone+1; done = rowsDone >= total;
       [esi+0x24]=[esi+0x2d]=done
       DRAGEnd(obj, &err)  (0x10019f2c, thunk 5c)
       DRAGEnd error paths: -19 and -16 handled, else Strato error
  5. if done==0 -> loop again; else call [esi+0x20]->vtable+0x64 to release
So the driver DOES call DRAGEnd(obj,&err) right after DRAGComplete returns non-zero - exactly
what probe24 did and which then crashed at 0x100039a0 on the *next* DRAGProcess. The driver
never calls DRAGProcess again after DRAGEnd - the sequence ends there (loop exits because
done==0). Our harness looped DRAGProcess after DRAGEnd; that was the bug.

Implication: to get the output, run the driver's real sequence: DRAGProcess* -> DRAGComplete!=0
-> DRAGEnd(obj,&err) -> read what DRAGEnd (or the buffers) left behind.

### 24a. Harness now replicates the driver loop; DRAGEnd faults on vtable==0 (26 Dec)

probe48: DRAGNew(2)/Init/Begin -> loop DRAGProcess(100) with DRAGComplete each iter:
  #0 a3=36 C=0, #1 42/0, #2 71/0, #3 97/0 (cb80 frees everything, cb7c(0)->16B, cb78 empty
  rect), #4 a3=100 C=1 -> done at iter 4.
Then DRAGEnd(obj,&err) -> page fault at 0x10002d43: `call [eax+0x1c]` with eax=0,
i.e. [obj] (the vtable pointer at 0x10059300) has been cleared by the completing pass.
DRAGEnd body: if [esi+0x40]!=0 { eax=[esi]; [esi+0x40]=0; call [eax+0x1c]; call [edx+0x28];
  call [eax+0x24]; *(err)=[esi+0x1d8] } -> returns 0.
Next: instrument [obj] after each DRAGProcess to find what zeroes it (probably the last
DRAGProcess's cleanup, meaning the .ds order (Complete!=0 -> End) works only in their
specific state, or our Complete(obj,0) extra arg is corrupting).

## 25. DRAGEnd fix + small-block layout run (26 Dec)

- **DRAGEnd is cdecl** `(obj, int *err)` (0x100011b0 -> 0x10002d30). Our probe had it as thiscall, so ECX took &err and the vtable lookup dereferenced the stack pointer -> fault at 0x10002d43. Fixed: DRAGEnd -> 0, errcode 0. The full driver sequence (Process -> Complete -> End) now runs clean.
- With DRAGEnd fixed the block call's **second alloc is a real 20,051,850 bytes** (was 0) - DRAGEnd's cleanup (vtable +0x1c/0x28/0x24) is what makes the next block call size correctly.
- Smaller block experiment (48x48 patch, coords48.bin with value = c*10000+y*100+x): cb7c 655,200 (=48*2275*3*2) and 655,200 again; cb74 rect x 252..300 y 350..398; cb78 rect w=48 y 0..48; gem_out.bin 655,200 B, first 6912 values are our patch **permuted**: row0 = [s[c=1,y=24,:24][::-1], s[c=1,y=24,:24]], row1 = [11123...] etc. So the DLL's row/strip copy reads the host buffer with its own stride/order (mirrored 24-halves), and the values pass through unchanged for this patch (no filtering on a 48-wide block).
- Conclusion: the block exchange is genuinely running; to get a true in->out pair we need to feed rows in the layout the DLL expects (disassemble 0x100030e0's row consumption) OR match the input buffer to what cb74 gets (rect w=1469 full frame did produce a nonzero but scrambled out).

Files: probe50/51.c, p50.log, p51.log, coords48.bin, gem_out.bin in wine32 drive_c/drag.

## 26. The block processor (0x100030e0) is a tiling copy, not the filter (26 Dec)

- Fed a 48x48 coordinate-pattern image (value = y*100+x*1 + channel) built in interleaved (y,x,c) order
  through cb74, captured cb78's buffer (gem_out.bin, 655,200 B = 48 x 2275 x 3 x u16).
- Every output value maps back to a source value **unchanged** - it is a copy, not filtering.
- The copy re-arranges the image into **16-pixel mirrored tiles**: out "row" (48 samples = 16 px x 3 ch)
  is src[y][8k+7 .. 8k][::-1] followed by src[y][8k .. 8k+7][..] - i.e. an 8-px- wide strip reflected to 16.
  Tiles come in a permuted order across two rows at a time (y=24 then y=3, y=25 then y=2, ...).
- Conclusion: 0x100030e0 = the mirror-padding tile gather (feeding the block FFT), NOT GEM itself.
  The earlier "gem_out" from that call is not a GEM result.
- .ds imports only 12 exports: DRAGProcess, DRAGSetAvailableInputRow, DRAGUnload, DRAGComplete,
  DRAGNew, DRAGLoad, DRAGInit, DRAGBegin, DRAGSetStatisticsImageInfo, DRAGDelete, DRAGEnd, DRAGAbort.
  So the filtered pixels can only come back through the info callbacks (cb74/cb78).
  In all harness runs cb78 has only ever been called with an empty rect (w=0) => the DLL never had
  output rows "ready" under our call pattern. Finding the call pattern that makes cb78 return real
  rows is the open problem.

## 27. Export table has the whole engine API; DRAGCore direct path found (26 Dec)

Full export list (48 entries) is far richer than the 12 .ds imports: DRAGCore(0xe4f0),
InitDRAGCore, InitDRAGBlock, InitDRAGPhase, InitDRAGRow, InitDRAGImageProcess,
InitDRAGImageNormalize, Exported_ArrangeForDRAG, Exported_ArrangeForFFT,
Exported_Complex_2D_FLPT_FFT/_New/_IFFT, FixupEdgeBuffers, FixupTopAndLeftEdges,
SetGrainResidue, SetGrayLevelAdjustment, SetROCAdjustment, GetDRAGProcessInstructions...

The .ds only calls 12 of them (Process, SetAvailableInputRow, Unload, Complete, New,
Load, Init, Begin, SetStatisticsImageInfo, Delete, End, Abort) - everything else is
called internally.

DRAGCore call site (0x10003a53, inside the DRAGProcess worker): cdecl,
  DRAGCore(state+4, state+0xc4, ds:0x1007118c, ds:0x10072254)  (4 args)
Second caller at 0x1000466e. This is the block kernel that the vtable dispatches to,
and it can be called from the harness once the state block is set up (or with a
fork of the live object's tail) - the direct route to a filtered in->out pair.

Also: DRAGComplete returns 1 = "input exhausted" (compares obj+0x1dc against
obj+0xa8-1 or obj+0xec-1), 0 = keep looping (0x10002ce0). The .ds treats non-zero
as end-of-stage. Confirmed in harness: one-shot 2900 rows -> Complete 0,0,0,0,1.

info.bin contents (0x11c): +0x04 ch=1, +0x0c bits=16, +0x10 dpi=2000, +0x14 y=2978,
+0x3c 1973, +0x40 2979, +0x44 3 (mode), +0x48 1721, +0x4c 252, +0x50 350, +0x54 2625.

## 28. DRAGCore is a 35-opcode instruction interpreter; its call args (26 Dec)

- DRAGCore (0x1000e4f0) reads an **opcode byte** from its 3rd argument (`mov al,[ebp]`, ebp=arg3)
  and dispatches through a 35-entry jump table (0x10011438, indices 0..0x22 → handlers 0x1000e5ba,
  0x1000e831, 0x1000e937, 0x1000ea9e, 0x1000eb99, 0x1000ece3, 0x1000ef75, …). So the engine is a
  scripted pipeline: a program list of small structs each starting with an opcode, executed one at
  a time by DRAGCore.
- Called from 0x10003a53 (inside the DRAGProcess worker) as:
  `DRAGCore(state+4, state+0xc4, g_1007118c, g_10072254)` where
    state      = malloc block: [state]=vtable 0x100594e0, [state+4..0xc0] = 48 row pointers
                 (each 0xb7a = 2938 B = one 1469-px 16-bit row), and the rest outside.
    arg3 (0x1007119c) = global instruction/param block, first byte = opcode 0 at this call.
    arg4 = 1.
- In the DRAGProcess loop (our harness, 100 % run) DRAGCore is entered **once** (opcode 0).
- Export table (48) lists the whole pipeline builder: InitDRAGPhase, InitDRAGBlock, InitDRAGRow,
  InitDRAGImageProcess, InitDRAGImageNormalize, InitDRAGCore, GetDRAGProcessInstructions,
  Exported_Complex_2D_FLPT_FFT/_New/_IFFT, Exported_ArrangeForDRAG/ForFFT, FixupEdgeBuffers,
  FixupTopAndLeftEdges, SetGrainResidue, SetROCAdjustment, SetGrayLevelAdjustment, SetREV*, ...
  (addresses in objdump -p). The .ds imports only 12 of them; the rest are the plugin API.

## 29. GetDRAGProcessInstructions: the 9-stage program builder (26 Dec)

`GetDRAGProcessInstructions(stage 0..8, void *out)` returns a pointer (0x1d00000 = arena) and fills
an instruction struct: byte 0 = opcode, then fields; for stage 0 it also copies a 0x22-byte constant
table to out+0x94 (rep movsd from 0x10069124).

Observed opcodes (harness, after DRAGBegin, ch=1 info):
  stage 0 -> op 0x07, [4]=0 [8]=0 [c]=0 [10]=1 [14]=1, tail 4 dwords 0x00040000×3 + 0x0e7420
  stage 1 -> op 0x01  (with 0x0028a280 / 0x000d8b80 / 0x00040000 fields)
  stage 2 -> returns 8, writes nothing (different signature or no-op for this config)
  stage 3 -> op 0x01
  stage 4,5,6 -> op 0x01
  stage 7 -> returns 8, writes nothing
  stage 8 -> op 0x01 (0x22 = 34 field)
Stage 2 and 7 are the odd ones; everything else is a small descriptor the DRAGCore interpreter
executes. The earlier single DRAGCore call had opcode 0, i.e. stage 0's *global* param block — that
is the "init block" pass, not the filter.

## 30. Ghidra headless on DRAGNKL1.dll: descriptor names, geometry, the coring (26 Dec)

Installed openjdk-21-jdk-headless + Ghidra 11.3.2 (tools/), ran analyzeHeadless with a
DumpDecomp.java post-script: 624 functions, 1.3 MB of C in tools/decomp_dragnkl1.c.

- The 7 descriptors at 0x1007119c each carry their own stage NAME at +0x94; dumped at runtime
  (probe70): op0 "Measure Grain Strength vs Density", op1 "Track Max 3x3 Freq vs. Mag weighted by
  Grain Strength", op2 "Measure 3x3 Freq vs. Mag weighted by Grain Strength", op3 "Track Max 3x3
  Freq vs. Mag", op4 "Measure 3x3 Freq vs. Mag", op5 "Determine Fade Correction Color Leakage
  values", op6 "Create normalized, downsized, median filtered image". Nothing after 6: the
  measurement program is exactly these 7. opcode 0x0a = the reduction itself.
- "3x3 Freq" is a 3x3 neighbourhood in FREQUENCY. The transform is a 16x16 pixel block
  (FUN_10013f40 gathers 16 rows x 16 uint16), mean removed (x 1/256), windowed (LUT DAT_1032a620),
  forward FFT = 16 row transforms (FUN_1001e7e0) + 16 column (FUN_1001ed60), unpacked to a
  17x17 magnitude grid with DC at (8,8); FUN_10013190 squares the magnitudes and smooths with
  [0.25, 0.5, 0.25] per axis (.rdata 0x10059bf0/59b84/59bf8).
- Per channel: 289 floats magnitudes (0x484) and 289 complex (0x908) - the 0x121 stride everywhere.
- Track Max (FUN_1001a210) = running maximum over the frame of the smoothed magnitude plane, per
  channel; the weighted variant divides by grain strength first.
- Measure Grain Strength vs Density (FUN_10019bf0) = a 500-magnitude-bin x 289 histogram at
  DAT_101802e0, scaled by 1/(sqrt(0.4*max)*const); FUN_100194b0/FUN_100195b0 turn it into the
  grain curve AND the inter-channel correlation matrix (normalised dot products of channel
  spectra) - the model is multi-channel, as the ASF patent describes.
- Coring: FUN_10013dd0 -> FUN_10013cc0 (blend) over FUN_10013520 (gain) and FUN_10012da0
  (estimator). FUN_10012c10 builds the per-bin weight, a radial Lorentzian on the 17x17 grid:
  w[i,j] = 1/(1 + 0.04*((i-8)^2+(j-8)^2)), 0.04 = 0.2^2 (double at 0x10059b50; a float read there
  was the low half of the double and showed as 0.0). The blend rebuilds each channel's magnitude
  from the other two: (A*w + (0.7*B + 0.4*C)*(1-w)) / ((1-w) + w*w) - 0.7 at 0x10059c00 and 0.4
  at 0x10059c30, both read as floats from the section bytes and both fmuls inside FUN_10013cc0's
  range (10013ce6..10013d1e). B = the next channel, C = the one after. 0.9 at 0x10059bfc is used
  by a sibling branch (10013062, 10013a31), not by the GEM blend. The
  estimator's scalar is LLMMSE-style ((acc*s/(1+acc*s))*0.5 + 1.0)*0.36, s = 0.25/sqrt(sum w)*1.2.
- Opcode 0x0a sequence: FUN_10013f40 gather, FUN_100167c0 prepare, FUN_10012850 fwd FFT,
  FUN_10016dd0 weight, FUN_10013dd0 core, FUN_10016dd0 unweight, FUN_10012ad0 iFFT + synthesis
  window (DAT_1032a220) + restore mean, FUN_10013f90 write back, FUN_10018780 scatter to host.
- Not transcribed yet: the packed real-FFT index permutation (FUN_1001d090), the runtime-built
  16x16 LUTs (DAT_1032a620, DAT_1032aa20), the FUN_100136a0 branch for modes 4/5/0xb..0x12.

## 31. Native GEM in nkscan, calibrated to the ladder (26 Dec)

nkfilm/gem.py, committed (5720aa4). Structure follows the DLL: density domain; stage-6 reference
(median 3x3, downsized, re-expanded); grain strength vs density curve per 16x16 tile (quiet 20 %
of each bin); noise PSD measured through the SAME 16x16 windowed transform with the same
[0.25 0.5 0.25] smoothing; per-block per-bin gain = clip(1 - k*N/P, floor, 1); 16x16 hop 8
overlap-add with the mean carried through the same normaliser (identity round trip verified to
1e-5). LEVEL_FLOOR = sqrt of the measured Nikon retention (0.89/0.78/0.68/0.45), LEVEL_K fitted
(0.4/1.0/2.0/5.0). CLI: `nkfilm gem --rgb X.tif --level 3` -> X_GEM.tif; api.gem().
tests/gem_ladder.py on gx0.tif, 2000x2000 crop, green channel:

  lvl  hi% (target)     mean 0->1     std 0->1
   1   78.9 (79)        132.6->132.2  56.77->56.64
   2   60.3 (60)        132.6->131.7  56.77->56.58
   3   45.6 (46)        132.6->131.3  56.77->56.61
   4   20.4 (20)        132.6->130.5  56.77->56.72

The cross-channel blend was NOT in that build; it was ported next, see 31b.

### 31b. The blend ported, slider floors refit (26 Dec)

nkfilm/gem.py now runs all three channels in lockstep: per-block transform, gain (FUN_10013520
shape: g = min(p4*0.5*(1-r)*M, 1+r), g = g*(1-p3) + p3, p3 in 0.36..0.54), then the blend above,
then inverse + synthesis window. LEVEL_FLOOR refit on the same 2000x2000 crop because the blend
restores high-frequency amplitude and the old floors no longer landed on the ladder:
LEVEL_FLOOR = {1:0.747, 2:0.652, 3:0.570, 4:0.373} with LEVEL_K = {1:0.4, 2:1.0, 3:2.0, 4:5.0}.

  lvl  hi% (target)    vhi% (target)   mean 0->1       std 0->1
   1   79.1 (79)        71.5 (155)     132.6->131.4    56.77->57.34
   2   59.9 (60)        53.8 (102)     132.6->131.1    56.77->57.20
   3   45.8 (46)        40.8 (66)      132.6->130.8    56.77->57.10
   4   20.5 (20)        17.3 (21)      132.6->130.4    56.77->56.92

Std now rises slightly at low settings and falls back, the same direction as the measured Nikon
ladder (72.3-73.4 counts over 0..4); the blend-less build had it falling monotonically.
vhi is not matched: we attenuate it more than hi; the measured ladder has it +55 % at GEM 1.
Left open, not fitted - the five scans are not registered and no attenuation-only gain can rise.
Publishable write-up: nkscan-film/GEM.md.

### 31a. Full-frame run, gx0.tif 5959x3946x3, level 2 (26 Dec)

72.1 s total = 3.06 s/Mpx for all three channels. hi-band retention in the 2000x2000 crop
59.5 % (target 60). Mean 109.2 -> 108.2, std 73.51 -> 73.66. The 1-count mean drop is the
density domain (E[-log] != -log(E)); a near-identity run (k=1e-6) is bit-exact, so the shift is
the coring, not the transform. Output kept at gem-re/serve/gx0_gem2_native.tif for a visual check.


## 32. Estimator, grid and histogram ported; p4 refit (27 Dec)

- FUN_10012da0 (disassembly, not the decompiler): acc = sum_bins w*(dot01+dot12)
  with dot = re*re + im*im and green the reference; s = max(acc,1.0);
  acc2 = s * (0.25/sqrt(sum w)) * 1.2; p3 = ((acc2/(1+acc2))*b + 1)*a, with
  (a,b) = (0.36,0.5) for GEM modes 6,7,8,0xc,0xd,0xe,0x11,0x12,10; (0.36,0.4)
  for mode 2; (0.1,1.0) fallback. Floats: 1.0 @0x10059b88, 0.9 @0x10059bfc,
  0.7 @0x10059c00. The routine also writes a coherence-corrected magnitude
  |R|' = |R| + 0.9*w*dot01/(|R||G|+1) + 0.7*w*dot02/(|R||B|+1), and the
  G-B term without w.
- Gain end of FUN_10013520: g = min(p4 * T1 * M, 1+r), T1 = 0.5*max(1-r, 0.6)
  (0.6 @0x10059be0), r = c*sqrt(((i-8)^2+(j-8)^2)/10240), then g = g*(1-p3)+p3.
  So p3 is a floor, not a blend weight.
- FUN_1001d090 does 509 moves dest 2..511 src 1..541: packed 16-wide rows ->
  17x17 centred grid, row drift 2*floor(k/2). Only the first 187 bins (11 rows
  of 17, 0x2ec bytes) are walked; rows 11..16 mirror rows 5..0.
- FUN_10019bf0 histogram: b = floor(sqrt(mag/grain)*1/(sqrt(0.4*X)*0.002004008)+0.5),
  500 bins, 0<b<499, DC skipped. FUN_100194b0: ratio = 3N/(0.25*3N+S) against
  0.2/0.4/0.6/0.8/1.0.
- Native ladder at crop 2000 with LEVEL_P4 = 1.42/0.83/0.42/0.02:
  GEM 1..4 hi% = 79.0 / 60.9 / 46.4 / 27.3 (targets 79 / 60 / 46 / 20).
  GEM 4 cannot reach 20: p3 saturates at 0.54 (mode 6) or 0.432 (mode 2,
  measured 25.5%), so the coring floor is ~27%. Open: stages 1-4 choosing p4
  per block, and the mode-per-level mapping.


## 33. FUN_100136a0 called directly; the port now matches the DLL (27 Dec)

probe84.c calls FUN_10012c10 for the tables then FUN_100136a0 itself on a
synthetic 3x289 complex buffer (mode 8, strengths 0/0.3/0.5/1.0). Dumps:
tab_w.bin (0x10328fa0), tab_t1.bin (0x10328660), tab_t2.bin (0x10329d80),
core_in.bin, core_out_0..3.bin, all in GEM-RE/testdata.

Verified:
- w table = 1/(1+0.04*d2) in every bin except DC, where the DLL writes 0.0
- t1 = 0.5*max(1-r, 0.6), r = sqrt(d2)/8   (exact)
- t2 = 1 + r, not 1 + t1 (fstps pops before the faddl)   (exact)
- coring output matches dll_gem_coring: max |gDLL-gPy| 5.96e-8 at strength 0
  (float32 rounding) and 0.0 at 0.3/0.5/1.0

Three port bugs fixed by that comparison: DC weight 0 (was 1.0), cAC 0.7 in
all three channels (was 0.9 in A and C), and the 1+r cap.

Ladder at the 2000 crop with the verified coring is now monotonic:
80.5 / 65.3 / 54.4 / 44.3 against 79 / 60 / 46 / 20. Level 4 is unreachable
by any strength (the a=0.125 knee pins p3 at 0.1875). Next: the scale the
spectrum is on when the coring reads it.

## 34. The GEM path is the mode-3 chain; the gain map was half empty (27 Dec)

- FUN_10013dd0 dispatches on the mode block 0x1032ae20: modes 4,5,0xb,6,7,8,0xc,
  0xd,0xe,10,0x11,0x12 -> FUN_100136a0 alone; all others (0,1,2,3) -> the chain
  FUN_10012da0 -> FUN_10013190 -> FUN_10013320 -> FUN_10013520 -> FUN_10013cc0.
- Mode 3's instruction string is "Apply grain reduction only", and the info
  blob captured from a real Nikon Scan GEM session has mode = 3.  So Digital
  GEM on its own is the chain with (a,b)=(0.1,1.0), not FUN_100136a0.
- Bug found: the gain map was written only to centred rows 0..8 of the 17x17
  grid, rows 9..16 left at 1.0 -> half the spectrum escaped the filter.  The
  DLL restores Hermitian symmetry by conjugation after the call
  (puVar3[1] = -imag), so the gain must mirror row 8+k = row 8-k.
- With the mirror and the VST (input LUT) domain the ladder lands on Nikon's
  numbers with FUN_10013520's p4 per level: {1: 1.66, 2: 1.225, 3: 0.91,
  4: 0.322} at the 2000-px crop, band 200..600 cycles.
- p4 is FUN_10013520's param_4 = descriptor/ctx field, not derived in the DLL.
