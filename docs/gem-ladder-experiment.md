# Nikon Scan 4.0.3 Digital GEM experiment - live scanner, Windows VM

Date: 25 Dec 2026, M90q host, Win7 x86 VM (qemu, FireWire controller passed through).
Frame: roll01 frame 1 (the three-people sofa shot), 4000 dpi, 8-bit RGB, 5959x3946.

## How the ladder was produced

Nikon Scan 4's Digital GEM slider is only editable while the **scanner window** is
the active window; after a Scan the settings for the image you just got are locked
(greyed). Each GEM value therefore needs its own scan: set value (slider arrows or
by keyboard while inactive), Scan, File -> Save As, TIFF uncompressed 70,754,726 B.

- GEM slider range is 0-4 (ROC 0-10). ROC kept fixed at 5 (default) across the whole ladder.
- "Enable Post Processing" checkbox = ROC + GEM on.
- Preferences -> Single Scan: Auto focus and Auto exposure for negative film were
  switched OFF for the second ladder (gx*) after the first (gem*) showed scan-to-scan
  exposure drift of ~2-3%. They did not stop the drift entirely (each Scan still
  re-meters / the carrier re-positions the frame, so images are 1-3 px shifted and
  a few counts apart in mean).
- Files uploaded from the VM to host by HTTP POST (powershell WebClient.UploadFile
  to 10.0.2.2:8123, qemu slirp host alias), multipart wrapper stripped in python.

## Files (in gem_pairs/)

- gem0.tif  - ROC 0, GEM 0 (the first accidental setting; not part of the clean ladder)
- gem1..gem4.tif - ROC 5, GEM 1..4, auto focus/exposure ON (first attempt)
- gx0..gx4.tif   - ROC 5, GEM 0..4, auto focus/exposure OFF (second attempt)

All six/ten are distinct images (sha256 differs in every case).

## Measurement: radial power spectrum (shift invariant)

Green channel, 2000x2000 crop (rows 500-2500, cols 1500-3500), Hann window, FFT.
"hi" = radial band 200-600 px^-1, "vhi" = 600-1000 px^-1.

| GEM | hi power | vs GEM0 | vhi power |
|----:|---------:|--------:|----------:|
| 0   | 268.7e6  | 100%    | 88.6e6    |
| 1   | 213.0e6  | 79%     | 137.6e6   |
| 2   | 160.4e6  | 60%     | 90.6e6    |
| 3   | 123.5e6  | 46%     | 58.3e6    |
| 4   |  53.9e6  | 20%     | 18.9e6    |

High-frequency energy falls monotonically with GEM 0->4 (about 5x less at GEM 4).
Overall image mean/std barely move (std ~72.3-73.4 counts): GEM targets the
fine-grain band, not the tonal structure.

GEM 1's very-high-frequency (vhi) reading is an outlier (higher than GEM 0) and
the scans are not pixel-registered to each other, so the *inverse* move of the
vhi band at GEM 1 should not be over-read. The hi band trend is clean and matches
the visual comparison (gx_compare.png in serve/).

## What this gives

- A real input->output paired set for GEM at each slider step, all in 8-bit RGB
  TIFF, from the actual Nikon Scan 4.0.3 pipeline with ROC fixed at 5.
- Not a byte-exact pair: separate scans mean slight exposure and registration
  differences remain. A true pair would need Nikon Scan's own "Apply grain
  reduction only. Unnormalize the result." path called directly from DRAGNKL1
  (see FINDINGS.md) rather than the GUI.

## State left behind

- VM still running, Nikon Scan 4 open with the numbered image windows.
- Preferences -> Single Scan: Auto focus and Auto exposure for negative film left OFF.
- HTTP helper on 8123 stopped.
