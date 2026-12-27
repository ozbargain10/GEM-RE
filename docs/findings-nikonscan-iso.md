# Nikon Scan 4 (4.0.3, English) - what is in the box

Extracted from NikonScan403.iso (archive.org `nikon-scan-403`) with unshield.
`ns_en_all/out/` = 127 files, 27 MB (the EN installation set).

## How the parts fit together

| File | Size | Role |
|---|---:|---|
| `Twain_Source/DRAGNKL1.dll` | 495,616 | LS-1 generation (Coolscan V / LS-50, LS-4000 / LS-8000) TWAIN source, **contains the whole host-side grain reduction (GEM) + ROC + local colour pipeline** |
| `Twain_Source/DRAGNKX2.dll` | 180,224 | LS-5000 / LS-9000 (X2 = Super Coolscan 5000/9000) same pipeline |
| `Twain_Source/NikonScan4.ds` | 2,330,624 | TWAIN data source (UI + orchestration) |
| `Drivers/ICEDLL.dll` | 286,720 | ICE library (Nikon X3A/X3B/L1B targets) |
| `Drivers/ICENKNL1.dll` | 352,256 | ICE for the L1 family (LS-4000 etc.) |
| `Drivers/ICENKNX2.dll` | 442,368 | ICE for the X2 family (LS-5000 etc.) |
| `Drivers/NKDSBP2.dll` | 69,632 | FireWire SBP-2 transport |
| `Drivers/NKDUSCAN.dll` | 69,632 | USB transport |
| `Module_E/LS4000.md3` .. `LS9000.md3` | 0.8-1.1 MB | per-model firmware/kernel modules |
| `Profiles/*.icm` | 48 files | Nikon colour profiles including per-scanner per-negative/positive/reverse tables |

## GEM lives in DRAGNKL1.dll / DRAGNKX2.dll

Exported function table (DRAG* streaming API - it processes image rows as they come):

```
DRAGInit, DRAGLoad, DRAGBegin, DRAGProcess, DRAGComplete, DRAGAbort
DRAGGetCurrentInputRow, DRAGSetAvailableInputRow, DRAGGetCurrentOutputRow
DRAGSetFloatParameter, DRAGUseDefaultParameters
ClearNormalizeStatistics, GetNormalizeStatistics, DRAGSetStatisticsImageInfo
Exported_Complex_2D_FLPT_FFT, Exported_Complex_2D_FLPT_IFFT   <- FFT, frequency domain
Exported_ArrangeForFFT, FixupEdgeBuffers, InitDRAGRow, InitDRAGBlock
```

Stage labels left in the binary (the pipeline in order):

```
Apply various corrections
Apply Scanner Revelation Mask and LUT
Apply DSC/UNK Revelation Mask and LUT
Create downsized sandblasted mask
Apply Localcolor and Hist leveling LUTs
Apply ROC then Build and Apply Localcolor and Hist leveling LUTs
Apply grain reduction, ROC, Local Color
Apply grain reduction only. Unnormalize the result.
NRA Process BLUE channel
NRA Process GREEN channel
NRA Process RED channel
Create normalized, downsized, median filtered image
Determine Fade Correction Color Leakage values
Measure 3x3 Freq vs. Mag
Track Max 3x3 Freq vs. Mag
Measure 3x3 Freq vs. Mag weighted by Grain Strength
Track Max 3x3 Freq vs. Mag weighted by Grain Strength
Measure Grain Strength vs Density
Histogram
```

- "Measure Grain Strength vs Density" + "weighted by Grain Strength" matches the Kodak/ASF patent
  US5641596A (adjusting film grain properties) - grain statistics vs density, weighted thresholding.
- Presence of 2D FFT export + "3x3 freq vs mag" says the grain suppression is a frequency-domain
  (FFT) filter, not a plain spatial blur.
- Per-channel "NRA Process RGB channel" = the reduction is applied per channel.
- Two operating modes: "grain reduction, ROC, Local Color" (combined) and "grain reduction only.
  Unnormalize the result." (GEM alone, the one that produces the best (input, output) pair).
- Parameter interface: `DRAGSetFloatParameter` - float knobs (grain strength etc).

Source paths in compiler stamps: `C:\StarTeam\DFP\Software\vectorlibs\...` (the `tVecLib`
vector maths library: tVecMed3x3, tVecMed5x5, tVecMedian, tVecBlur3Decimate, tVecPow,
tVec10Pow, tVecThresholdLow/High, tVecWeightedSumOf2Vc/3Vc/4Vc, tVecVcDivLog, tVecExpInt,
tVecIntegrate..., tVecIIR) - a whole float image-processing library in the binary.

## ICE / ROC

`Drivers/ICE*.dll` are from the same StarTeam tree `H:\StarTeam\ice_roc\Engineering\Sources\ICE\`
(DICELib - CDICECore, CDICEThread, CDICEScaler, CDICEBandLimiter, CDICEDataConverter,
SDCCoreCPP/CSDCCoreAlg31/36/37). The DLLs are compiled with Intel C++ 4.5/5.0 (VC98 era).
CE names show the split: `NikonL1`, `NikonL1B`, `NikonLSA`, `NikonLSB`, `NikonX3A`, `NikonX3B`.

## Colour profiles

48 `.icm` files, including per-model per-type:
`NKLS4000LS40_{_K,_N,_P,_R}.icm`, `NKLS5000*.icm`, `NKLS50*.icm`, `NKLS8000*.icm`, `NKLS9000*.icm`,
plus generic NKAdobe/NKApple/NKCMatch/NKCIE/NKLab/NKLch/NKGray18/Gray22, NKLSPRAP, NKMED, etc.
(K = ? likely Kodachrome, N = negative, P = positive/slide, R = reverse).

## Firmware modules

`Module_E/LS4000.md3` (843,776 B), `LS5000.md3`, `LS8000.md3`, `LS9000.md3` - the per-body
device modules; these are the same class the Nikon-Coolscan-RE firmware work is about.

## From the on-disk help (NikonScan.chm, SWPaletteDigIce.htm)

- "Digital ICE is a hardware function built into the scanner. Both Digital ROC and Digital GEM are
  software functions (though tightly integrated with the hardware of the scanner) that provide
  post-processing in the Nikon Scan software."
- Digital GEM slider: **0-4**. "Digital GEM smoothes film grain patterns."
- Digital ROC slider: 0-10. Digital DEE (brightness): shadow/highlight 1-100, threshold 0-255.
- "If you set 0 for Digital ROC and Digital GEM, these functions are not applied to an image, but
  only the preparation for these function will be done to accelerate the following ... operation."
  -> the DRAGInit/InitDRAGImageProcess prep always runs; GEM 0 = skip the transform only.

## Patents

- US5641596A (Kodak, 1997) "Adjusting film grain properties in digital images": grain variance and
  spatial/colour correlation per film type measured from flat patches; grain strength vs density;
  frequency-dependent weighting. Matches the stage names found in DRAGNKL1.dll.
- US6771833B1 (Eastman Kodak) "Method and system for enhancing digital images": frequency-domain
  grain suppression with a noise-correction function capped at 1, per-intensity correction arrays.
