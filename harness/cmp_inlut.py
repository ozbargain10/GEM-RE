"""Compare the DLL's inlut (ctx+0x2940, dumped by attachdbg23) with the port's
VST LUT for the same frame, GEM 4, 14-bit.

Usage: cmp_inlut.py dll_inlut.bin frame.tif [--dump draw_curve.npy]
"""
import sys

import numpy as np
import tifffile

sys.path.insert(0, "/home/dylan/AIWorkspace/PROJECTS/Coolscan/nkscan-film")
from perf4000 import gem  # noqa: E402


def main():
    inlut_path = sys.argv[1]
    tif_path = sys.argv[2]
    dll = np.fromfile(inlut_path, dtype=np.float32).reshape(3, 65536)

    rgb = tifffile.imread(tif_path)
    print("frame", rgb.shape, rgb.dtype)

    # Port's chain on channel 1 (green) as _gem_plane runs it
    plane = rgb[:, :, 1].astype(np.float32)
    d = gem._to_density(plane, 65535.0)
    ref = gem._smooth_reference(d)
    edges, curve = gem.measure_grain_strength(d, ref)
    vmax = int(min(plane.max(), 65535.0)) + 1
    hist = np.bincount(np.clip(plane, 0, vmax - 1).astype(np.int32).ravel(), minlength=vmax)
    lut = gem._vst_lut(edges, curve, 65535.0, vmax, hist)

    xs = [0, 1, 16, 256, 1024, 4080, 16384, 32768, 49152, 65499]
    print("x        dll_ch1      port_vst     dll/port")
    for x in xs:
        dv = dll[1, x]
        pv = lut[x] if x < len(lut) else float("nan")
        print(f"{x:6d}  {dv:10.5f}  {pv:10.5f}  {dv / pv if pv else float('nan'):8.3f}")

    dllc = dll[1, :vmax]
    n = min(len(dllc), len(lut))
    a = dllc[:n] - dllc[:n].mean()
    b = lut[:n] - lut[:n].mean()
    print("corr(dll,port) over 0..vmax:", float((a * b).sum() / np.sqrt((a * a).sum() * (b * b).sum())))


if __name__ == "__main__":
    main()
