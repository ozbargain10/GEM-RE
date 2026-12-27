# gem-re / NikonScan VM - state at 25 Dec, 01:09 AEDT

## Done tonight

- Win7 Ultimate x86 VM built in qemu (KVM), disk `win7vm.qcow2` (5.1 GB on
  disk, 24 GB virtual), VNC on 127.0.0.1:5900, monitor socket
  `monitor.sock` (root only; use `sudo`).
- VIA VT6306 FireWire controller `0000:03:00.0` passed through with
  vfio-pci. Windows 7 sees it as **VIA 1394 OHCI Compliant Host
  Controller** in Device Manager, no warnings.
- **Nikon Scan 4.0.3 installed** from `NikonScan403.iso` (both driver sets:
  LS-4000/8000/9000 and LS-40/50/5000). Colour space chosen: sRGB.
  Desktop shortcut "Nikon Scan" created.
- Snapshot `after-nikonscan-install` taken in win7vm.qcow2.

## First launch, 01:06 AEDT

- Nikon Scan 4.0 starts, warning about temporary file folder (ignored,
  default used).
- **"Nikon Scan was unable to find any active devices."**
- Cause checked from the host: with the controller rebound to
  firewire_ohci, the FireWire bus shows only fw0 - no remote node, no
  SBP-2 unit. `nkscan.list_devices()` also []. **The LS-4000 is powered
  off (or unplugged) tonight.**

## Current state (left for the morning)

- qemu: stopped (ACPI system_powerdown).
- FireWire controller: bound to `firewire_ohci` (host mode) - nkscan
  works if the scanner is switched on.
- To run the VM: `./vm.sh firewire-vm` then `sudo ./vm.sh start`.
- To go back: `sudo ./vm.sh stop` then `./vm.sh firewire-host`.

## Next when the scanner is on

1. `./vm.sh firewire-vm && sudo ./vm.sh start`
2. Watch VNC: `vncdo -s 127.0.0.1::5900 capture shot.png` (or use any VNC
   viewer on 127.0.0.1:5900).
3. Launch Nikon Scan from the desktop; it should find the LS-4000.
4. GEM pairs: scan one frame with GEM slider 0, then 1, 2, 3, 4 (same
   exposure, same frame, preview/lower dpi is fine for the shape) and
   save TIFFs to a shared folder.
   - For shared folder: qemu user-net host is 10.0.2.2 - the guest can
     fetch files from a host `python3 -m http.server`; or add a vvfat
     drive next start.
5. Also grab: ICE on/off pair, ROC 0-10 slice, DEE (if needed).
6. Then flip back to firewire-host for the nkscan measurements
   (noise vs samples/superfine, focus sweep, dark frame).

## Files

- `vm.sh` - VM control (start/stop/status/firewire-host/firewire-vm)
- `vtype.py` - VNC text input helper with proper shift handling:
  `python3 vtype.py 127.0.0.1::5900 type 'dir d:\' key enter capture x.png`
  (use this, NOT vncdo type - vncdo loses shift so : " \ come out wrong)
- `win7vm.qcow2` - the VM disk
- `NikonScan403.iso`, `win7_ultimate_x86.iso`
- `ns_en_all/out` - unpacked Nikon Scan 4 program files (read for GEM strings)
- `FINDINGS.md` - GEM pipeline facts from strings + help file + patents
