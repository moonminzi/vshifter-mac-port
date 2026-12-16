#!/usr/bin/env python3
"""원본과 포팅본의 합성 결과(w4vs_runner가 만든 *_synthw.bin, *_synth.bin)를 비교한다.

usage: compare_synth.py <orig_dir> <port_dir>
"""
import glob
import math
import os
import sys
from array import array


def load(path):
    a = array("d")
    with open(path, "rb") as f:
        a.frombytes(f.read())
    return a


def db(x, y):
    return abs(10.0 * math.log10(max(x, 1e-300) / max(y, 1e-300)))


def compare_synthw(o, p, name):
    fft = int(o[1])
    bins = fft // 2 + 1
    rec = 5 + 2 * bins
    n = len(o) // rec
    worst = {"f0": 0.0, "gain": 0.0, "sp": 0.0, "ap": 0.0}
    for r in range(n):
        a, b = o[r * rec:(r + 1) * rec], p[r * rec:(r + 1) * rec]
        if a[0] > 0 or b[0] > 0:
            worst["f0"] = max(worst["f0"], abs(a[0] - b[0]) / max(a[0], 1e-300))
        worst["gain"] = max(worst["gain"], max(abs(a[i] - b[i]) for i in (2, 3, 4)))
        worst["sp"] = max(worst["sp"], max(db(a[5 + i], b[5 + i]) for i in range(bins)))
        worst["ap"] = max(worst["ap"], max(abs(a[5 + bins + i] - b[5 + bins + i]) for i in range(bins)))
    print(f"   synthW  frames={n} f0상대={worst['f0']:.2e} gain={worst['gain']:.2e} "
          f"sp={worst['sp']:.2e}dB ap={worst['ap']:.2e}")
    return worst["f0"] < 1e-9 and worst["gain"] < 1e-12 and worst["sp"] < 0.1 and worst["ap"] < 5e-3


def compare_wave(o, p):
    n = len(o)
    peak = max(abs(x) for x in o) or 1.0
    diff = [a - b for a, b in zip(o, p)]
    err = sum(d * d for d in diff)
    sig = sum(a * a for a in o) or 1e-300
    snr = 10 * math.log10(sig / err) if err > 0 else float("inf")
    worst = max(range(n), key=lambda i: abs(diff[i]))
    exact = sum(1 for d in diff if d == 0.0)
    print(f"   synth   samples={n // 2}x2 비트일치={exact}/{n} SNR={snr:.1f}dB "
          f"최대차={abs(diff[worst]):.2e} (peak {peak:.3f}, 위치 {worst // 2}{'R' if worst % 2 else 'L'})")
    return snr


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    od, pd = sys.argv[1], sys.argv[2]
    ok = True
    for fo in sorted(glob.glob(os.path.join(od, "*_synthw.bin"))):
        name = os.path.basename(fo)[: -len("_synthw.bin")]
        print(f"== {name}")
        okw = compare_synthw(load(fo), load(os.path.join(pd, os.path.basename(fo))), name)
        snr = compare_wave(load(os.path.join(od, name + "_synth.bin")),
                           load(os.path.join(pd, name + "_synth.bin")))
        ok = ok and okw and snr > 40
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
