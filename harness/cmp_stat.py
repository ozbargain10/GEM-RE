"""Compare the port's records->stat->noise_table->inlut chain against the DLL's
dumped tables for the *same* frame.

    python cmp_stat.py <frame.tif> <dbg_stat.bin> <dbg_noise.bin> [<dbg_inlut.bin>]

All DLL dumps are 3-channel f32: stat 256x256 per channel, noise 256, inlut 65536.
"""
import sys
import numpy as np
import tifffile

sys.path.insert(0, "/home/dylan/AIWorkspace/PROJECTS/Coolscan/nkscan-film")
from perf4000 import dllmeasure  # noqa: E402


def main():
    tif, stat_p, noise_p = sys.argv[1:4]
    inlut_p = sys.argv[4] if len(sys.argv) > 4 else None
    rgb = tifffile.imread(tif)
    if rgb.ndim == 3 and rgb.shape[2] > 3:
        rgb = rgb[:, :, :3]
    r16 = rgb.astype(np.uint16)
    rec = dllmeasure.records(r16)
    st = dllmeasure.stat(rec).astype(np.float32)
    nt = dllmeasure.noise_table(st).astype(np.float32)

    dll_st = np.fromfile(stat_p, dtype=np.float32).reshape(3, 256, 256)
    dll_nt = np.fromfile(noise_p, dtype=np.float32).reshape(3, 256)

    print("stat: port", st.shape, "dll", dll_st.shape)
    for c in range(3):
        a, b = st[c].ravel(), dll_st[c].ravel()
        rho = np.corrcoef(a, b)[0, 1]
        ratio = np.median(b[a > 0] / a[a > 0]) if (a > 0).any() else float("nan")
        print(f"  ch{c} stat  rho {rho:.4f}  dll/port median {ratio:.4f}  "
              f"port[0,0] {a[0]:.4g} dll[0,0] {b[0]:.4g}")
    for c in range(3):
        a, b = nt[c], dll_nt[c]
        rho = np.corrcoef(a, b)[0, 1]
        print(f"  ch{c} noise rho {rho:.4f}  port[:4] {a[:4].round(3)} "
              f"dll[:4] {b[:4].round(3)}  max|d| {np.abs(a - b).max():.4g}")

    if inlut_p:
        dll_lut = np.fromfile(inlut_p, dtype=np.float32).reshape(3, 65536)
        port_lut, _, _ = dllmeasure.frame_inlut(r16, 1.0)
        for c in range(3):
            a, b = port_lut[c], dll_lut[c]
            rho = np.corrcoef(a, b)[0, 1]
            r = b[1:4096] / np.maximum(a[1:4096], 1e-9)
            print(f"  ch{c} inlut rho {rho:.4f}  dll/port median {np.median(r):.4f} "
                  f"(p5 {np.percentile(r, 5):.4f} p95 {np.percentile(r, 95):.4f})")


if __name__ == "__main__":
    main()
