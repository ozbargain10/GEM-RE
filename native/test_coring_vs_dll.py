#!/usr/bin/env python3
"""Compare `dll_gem_coring` with the DLL's own FUN_100136a0 output.

`testdata/` holds vectors produced by calling FUN_100136a0 in DRAGNKL1.dll
directly (probe84.c, under Wine):

    tab_w.bin    the 153-bin coherence weight table      (0x10328fa0)
    tab_t1.bin   the 153-bin gain scale table, T1        (0x10328660)
    tab_t2.bin   the 153-bin gain cap table, T2          (0x10329d80)
    core_in.bin  the synthetic 3 x 289 complex input
    core_out_N.bin   the same buffer after FUN_100136a0 at strengths
                     0.0, 0.3, 0.5, 1.0 (mode 8, nchan 3)

Run:  python3 native/test_coring_vs_dll.py
Exit status is 0 only when every vector matches to float32 rounding.
"""
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gem  # noqa: E402

TD = os.path.join(HERE, "..", "testdata")
STRENGTHS = (0.0, 0.3, 0.5, 1.0)
TOL = 1e-6


def load(name, shape=None, dtype="<f4"):
    a = np.fromfile(os.path.join(TD, name), dtype=dtype)
    return a.reshape(shape) if shape else a


def main():
    fails = 0

    # 1) the three tables against the formulas in gem.py
    k = np.arange(gem.GRID) - (gem.GRID // 2)
    d2 = k[:, None] ** 2 + k[None, :] ** 2
    w17 = (1.0 / (1.0 + gem.RADIAL_K ** 2 * d2)).astype(np.float32)
    w17[gem.GRID // 2, gem.GRID // 2] = 0.0
    t1, t2 = gem._radial_gain_tables(1.0)
    for name, mine in (("tab_w.bin", w17[:gem.CORING_ROWS]),
                       ("tab_t1.bin", t1[:gem.CORING_ROWS]),
                       ("tab_t2.bin", t2[:gem.CORING_ROWS])):
        dll = load(name).reshape(gem.CORING_ROWS, gem.GRID)
        err = np.abs(dll - mine).max()
        ok = err <= TOL
        fails += not ok
        print("%-12s max|dll-mine| = %.3e  %s" % (name, err, "ok" if ok else "FAIL"))

    # 2) the coring itself, at four strengths
    raw = load("core_in.bin", (3, 289, 2))
    re = np.ascontiguousarray(raw[:, :, 0].reshape(3, gem.GRID, gem.GRID))
    im = np.ascontiguousarray(raw[:, :, 1].reshape(3, gem.GRID, gem.GRID))
    saved = gem._centred_parts
    gem._centred_parts = lambda spec: (re, im)     # same grid straight in
    try:
        mag = np.sqrt(re[:, :gem.CORING_ROWS] ** 2 + im[:, :gem.CORING_ROWS] ** 2)
        for i, s in enumerate(STRENGTHS):
            out = load("core_out_%d.bin" % i, (3, 289, 2))
            ore = out[:, :, 0].reshape(3, gem.GRID, gem.GRID)
            oim = out[:, :, 1].reshape(3, gem.GRID, gem.GRID)
            g17, _p3 = gem.dll_gem_coring(np.zeros((3, 16, 9), complex),
                                          mode=8, strength=s)
            got = g17[:, :gem.CORING_ROWS]
            mg = np.sqrt(ore[:, :gem.CORING_ROWS] ** 2 +
                         oim[:, :gem.CORING_ROWS] ** 2)
            eff = np.where(mag > 1e-6, mg / np.where(mag > 1e-6, mag, 1.0), 1.0)
            err = np.abs(eff - got).max()
            ok = err <= TOL
            fails += not ok
            print("strength %.2f  max|gDLL-gMine| = %.3e  %s"
                  % (s, err, "ok" if ok else "FAIL"))
    finally:
        gem._centred_parts = saved

    print("FAILED" if fails else "all vectors match")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
