# Working notes from the sessions

Verbatim notes written while the work was happening, kept in the order they
were produced. The distilled write-up is [../GEM.md](../GEM.md) and the
running record with dates is [../PROGRESS.md](../PROGRESS.md); these files are
the raw material behind them.

| file | what it is |
|---|---|
| [findings-nikonscan-iso.md](findings-nikonscan-iso.md) | what is in the Nikon Scan 4.0.3 ISO: the DLLs and their roles, the exported DRAG streaming API, the stage names left in the binary, how GEM lives in `DRAGNKL1.dll` / `DRAGNKX2.dll` |
| [gem-ladder-experiment.md](gem-ladder-experiment.md) | how the GEM ladder TIFFs (`gem0..4`, `gx0..4`) were produced on the live scanner through the Windows VM: the slider behaviour, the auto focus/exposure settings, why the files are 1-3 px apart |
| [lab-results.md](lab-results.md) | the combined lab journal for the LS-4000 work: the Nikon Scan GEM ladder, the host focus sweep, multi-sampling noise, hardware ICE vs the IR dust removal, colour profiles and more |
| [state-25dec.md](state-25dec.md) | the VM build log (qemu, KVM, VIA VT6306 FireWire passthrough with vfio-pci, Nikon Scan 4.0.3 installed) and the first launch |

Two cautions when reading them:

- The GEM ladder numbers in `lab-results.md` and `gem-ladder-experiment.md`
  were taken from single Nikon Scan scans. It was later shown that Nikon Scan
  auto-focuses on every scan and that two scans at the same GEM setting differ
  by 34 % in high-band power, so **the ladder is an observation, not the
  ground truth** - the DLL's own captured output is (see `PROGRESS.md`).
- Paths inside the notes point at the scratch tree they were written in
  (`~/AIWorkspace/gem-re`, `~/AIWorkspace/gem-re/gem_pairs`, ...), which is not
  part of this repository.
