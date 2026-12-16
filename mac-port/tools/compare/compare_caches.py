#!/usr/bin/env python3
"""원본(world4vs3.dll)과 포팅본이 만든 *.w4vs 캐시를 비교한다.

usage: compare_caches.py <orig_dir> <port_dir>
"""
import glob
import math
import os
import struct
import sys
from array import array


def load_doubles(path):
    a = array("d")
    with open(path, "rb") as f:
        a.frombytes(f.read())
    return a


def read_st(path):
    with open(path, "rb") as f:
        return struct.unpack("<diii", f.read(20))


def compare_case(orig_st, port_dir):
    name = os.path.basename(orig_st)[: -len("_st.w4vs")]
    port_st = os.path.join(port_dir, os.path.basename(orig_st))
    print(f"== {name}")
    if not os.path.exists(port_st):
        print("   포팅본 캐시 없음 (파일명/CRC 불일치)")
        return False
    so, sp_ = read_st(orig_st), read_st(port_st)
    hdr_ok = so == sp_
    print(f"   st     orig={so} port={sp_} {'일치' if hdr_ok else '불일치'}")
    if not hdr_ok and so[2] != sp_[2]:
        return False
    fft = so[3]
    bins = fft // 2 + 1
    base_o, base_p = orig_st[:-8], port_st[:-8]

    # 원본 헤더의 프레임 수는 여유 구간 포함 값이라 실제 파일 길이로 비교한다
    f0o, f0p = load_doubles(base_o + "_f0.w4vs"), load_doubles(base_p + "_f0.w4vs")
    if len(f0o) != len(f0p):
        print(f"   f0 파일 길이 불일치 {len(f0o)} vs {len(f0p)}")
        return False
    n = len(f0o)
    vuv = sum(1 for a, b in zip(f0o, f0p) if (a > 0) != (b > 0))
    rel = [abs(a - b) / a for a, b in zip(f0o, f0p) if a > 0 and b > 0]
    exact = sum(1 for a, b in zip(f0o, f0p) if a == b)
    print(f"   f0     frames={n} 비트일치={exact}/{n} 유무성불일치={vuv} "
          f"최대상대오차={max(rel) if rel else 0:.3e} 평균={sum(rel)/len(rel) if rel else 0:.3e}")

    def spec_diff(suffix, db):
        o, p = load_doubles(base_o + suffix), load_doubles(base_p + suffix)
        if len(o) != len(p):
            print(f"   {suffix} 길이 불일치 {len(o)} vs {len(p)}")
            return float("inf")
        worst, total, exact = 0.0, 0.0, 0
        worst_at = -1
        for i, (a, b) in enumerate(zip(o, p)):
            if a == b:
                exact += 1
                continue
            if db:
                d = abs(10.0 * math.log10(max(a, 1e-300) / max(b, 1e-300)))
            else:
                d = abs(a - b)
            total += d
            if d > worst:
                worst, worst_at = d, i
        unit = "dB" if db else ""
        print(f"   {suffix[1:3]}     비트일치={exact}/{len(o)} 최대차={worst:.3e}{unit} "
              f"(frame {worst_at // bins if worst_at >= 0 else '-'}, bin {worst_at % bins if worst_at >= 0 else '-'}) "
              f"평균차={total/len(o):.3e}{unit}")
        return worst

    sp_worst = spec_diff("_sp.w4vs", True)
    ap_worst = spec_diff("_ap.w4vs", False)
    return hdr_ok and vuv == 0 and sp_worst < 0.1 and ap_worst < 1e-3


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    orig_dir, port_dir = sys.argv[1], sys.argv[2]
    results = {}
    for st in sorted(glob.glob(os.path.join(orig_dir, "*_st.w4vs"))):
        results[os.path.basename(st)] = compare_case(st, port_dir)
    print()
    for k, v in results.items():
        print(f"{'PASS' if v else 'DIFF'}  {k}")
    return 0 if all(results.values()) else 1


if __name__ == "__main__":
    sys.exit(main())
