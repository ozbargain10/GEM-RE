"""Simulation of the DLL's own analysis/synthesis chain around FUN_100136a0.

Windows from FUN_100127c0:
    W(i,j) = sqrt( (cos(pi t_i) + 1) * 0.125 * (cos(pi t_j) + 1) )
    t_k = (k - 7.5) / 8,  k = 0..15
    DAT_1032a220 = DAT_1032a620 = W   (synthesis and analysis window)
    DAT_1032aa20 = W*W                 (pedestal weight)

Analysis FUN_10012850:  m = mean(block);  detail = (x - m) * W;  pedestal = m * W^2
Synthesis FUN_10012ad0: iFFT -> * W -> overlap-add (hop 8), pedestal added.
FUN_10013f90: after the iFFT, multiply by ctx+0x58 (= 49150 / LUT[max]).
"""
import sys
import numpy as np
import tifffile

sys.path.insert(0, "/home/dylan/AIWorkspace/PROJECTS/Coolscan/nkscan-film")
from nkfilm import gem  # noqa: E402

TILE, HOP = 16, 8


def win():
    t = (np.arange(TILE) - 7.5) / 8.0
    s = np.sqrt(np.maximum(1.0 + np.cos(np.pi * t), 0.0))
    return (np.sqrt(0.125) * s[:, None] * s[None, :]).astype(np.float32)


def fold_ola(blocks):
    """Overlap-add blocks (nh, nw, 16, 16) at hop 8 into an image."""
    nh, nw = blocks.shape[:2]
    H = (nh - 1) * HOP + TILE
    Wd = (nw - 1) * HOP + TILE
    y = np.zeros((H, Wd), np.float32)
    for i in range(nh):
        for j in range(nw):
            y[i * HOP:i * HOP + TILE, j * HOP:j * HOP + TILE] += blocks[i, j]
    return y


def blk(x):
    nh = (x.shape[0] - TILE) // HOP + 1
    nw = (x.shape[1] - TILE) // HOP + 1
    out = np.empty((nh, nw, TILE, TILE), np.float32)
    for i in range(nh):
        for j in range(nw):
            out[i, j] = x[i * HOP:i * HOP + TILE, j * HOP:j * HOP + TILE]
    return out


def roundtrip(plane, gain_fn=None, scale=2.0):
    W = win()
    b = blk(plane)
    mean = b.mean(axis=(2, 3), keepdims=True)
    f = np.fft.rfft2((b - mean) * W)
    if gain_fn is not None:
        f = f * gain_fn(f)
    rec = np.fft.irfft2(f, s=(TILE, TILE))
    y = fold_ola(rec * W + mean * (W ** 2)) * scale
    off = HOP
    return y[off:off + plane.shape[0] - TILE, off:off + plane.shape[1] - TILE]


def main():
    img = tifffile.imread("/home/dylan/AIWorkspace/PROJECTS/Coolscan/gem-re/gem_pairs/gx0.tif")
    plane = img[1000:1000 + 400, 1500:1500 + 400, 1].astype(np.float32)

    # 1. G = 1 round trip (identity check)
    y = roundtrip(plane, None, 2.0)
    a = plane[HOP:HOP + y.shape[0], HOP:HOP + y.shape[1]]
    d = y - a
    print("G=1 round trip: mean|diff| %.4f  max %.4f  (input mean %.1f)"
          % (np.abs(d).mean(), np.abs(d).max(), a.mean()))
    # without the x2 scale
    y1 = roundtrip(plane, None, 1.0)
    print("  unscaled mean(|y|/|x|) = %.4f" % (np.abs(y1).mean() / np.abs(a).mean()))


if __name__ == "__main__":
    main()


def bands_of(im, lo_hi):
    i = np.arange(16)
    x = (i - 7.5) / 8
    w = np.sqrt((1 + np.cos(np.pi * x))[:, None] * (1 + np.cos(np.pi * x))[None, :])
    fy = np.fft.fftfreq(16)[:, None]
    fx = np.fft.fftfreq(16)[None, :]
    rad = np.hypot(fy, fx)
    acc = [0.0] * len(lo_hi)
    for y in range(0, im.shape[0] - 15, 8):
        for xx in range(0, im.shape[1] - 15, 8):
            t = (im[y:y + 16, xx:xx + 16] - im[y:y + 16, xx:xx + 16].mean()) * w
            P = np.abs(np.fft.fft2(t)) ** 2
            for k, (lo, hi) in enumerate(lo_hi):
                acc[k] += P[(rad >= lo) & (rad < hi)].sum()
    return acc


def run_coring(plane_rgb, strength=0.2, mode=6):
    """WOLA with per-block DLL coring gains (three channels in lockstep)."""
    W = win()
    bs = [blk(plane_rgb[:, :, c].astype(np.float32)) for c in range(3)]
    means = [b.mean(axis=(2, 3), keepdims=True) for b in bs]
    fs = [np.fft.rfft2((b - m) * W) for b, m in zip(bs, means)]
    fstack = np.stack(fs)                       # (3, nh, nw, 16, 17)
    g17, p3 = gem.dll_gem_coring(fstack, mode, strength)
    gmap = gem._from_centred(g17)
    out = []
    for c in range(3):
        rec = np.fft.irfft2(fs[c] * gmap[c], s=(16, 16))
        y = fold_ola(rec * W + means[c] * (W ** 2)) * 2.0
        out.append(y[8:8 + plane_rgb.shape[0] - 16, 8:8 + plane_rgb.shape[1] - 16])
    return out, float(np.mean(p3))


if __name__ == "__main__" and len(sys.argv) > 1 and sys.argv[1] == "coring":
    img = tifffile.imread("/home/dylan/AIWorkspace/PROJECTS/Coolscan/gem-re/gem_pairs/gx0.tif")
    crop = img[1000:1000 + 400, 1500:1500 + 400].astype(np.float32)
    bands = [(0.02, 0.1), (0.1, 0.2), (0.2, 0.3), (0.3, 0.4), (0.4, 0.6), (0.6, 0.8)]
    g = crop[:, :, 1]
    a = bands_of(g, bands)
    out, p3 = run_coring(crop, strength=0.2, mode=6)
    b = bands_of(out[1], bands)
    print("p3 mean %.3f" % p3)
    print("sim WOLA+coring / gx0 :", " ".join("%.2f" % (b[k] / a[k]) for k in range(len(bands))))
    print("Nikon GEM3 / gx0      : 0.93 0.62 0.46 0.60 1.21 2.38")
