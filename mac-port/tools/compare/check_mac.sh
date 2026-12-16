#!/bin/sh
# check_mac.sh — Mac(Apple Silicon)에서 포팅본 결과를 원본 기준 데이터와 비교한다.
#
#   cmake -B build -DVSM_BUILD_APP=OFF -DVSM_BUILD_COMPARE=ON -DCMAKE_BUILD_TYPE=Release
#   cmake --build build -j
#   sh tools/compare/check_mac.sh build <mac-refpack 폴더>
#
# mac-refpack은 Windows에서 원본 vslib.dll / world4vs3.dll로 만든 기준 데이터다
# (wav/, ana/, builtin/, items/, mix/, morph/). 원본 결과(orig_*.bin)는 고치지 않고,
# 포팅본 결과(port_*.bin)를 옆에 쓴 뒤 비교한다. 엔진을 쓰는 모핑만 SNR로 본다.
set -u
# 원본 분석기는 코어 수만큼 DIO 구간을 나눈다. 기준 데이터는 6코어 PC에서 만들었다.
export VSLIB_ANALYZE_CPUS="${VSLIB_ANALYZE_CPUS:-6}"
B=$(cd "${1:?build 폴더}" && pwd)
K=$(cd "${2:?mac-refpack 폴더}" && pwd)
pass=0; fail=0
ok()  { pass=$((pass + 1)); }
bad() { fail=$((fail + 1)); echo "  FAIL: $*"; }
bincmp() { r=$("$B/bincmp" "$@"); s=$?; [ $s -eq 0 ] && ok || bad "$(basename "$1") $r"; }

echo "== 1. 자체 시험 (vslib_test)"
T=$(mktemp -d)
if "$B/vslib_test" "$K/wav/harvest_st16.wav" "$K/wav/harvest_mono24.wav" "$T/" | tail -1 | grep -q "ALL PASS"; then ok; else bad vslib_test; fi
rm -rf "$T"

echo "== 2. 내장 분석기 (원본이 분석한 제어점과 바이트 비교)"
for f in o44 o48; do
    if "$B/ana_compare" "$K/ana/$f.vshp" > "$K/ana/$f.port.txt"; then ok; else bad "ana $f (자세한 내용: ana/$f.port.txt)"; fi
done

echo "== 3. 내장 합성기 19가지 (전 샘플 비트 비교)"
for d in "$K"/builtin/*/; do
    n=$(basename "$d"); a=""
    case $n in *pa) a=parray ;; esac
    (cd "$d" && "$B/vslib_builtin_runner" "$d" $a > /dev/null) || { bad "builtin $n 실행"; continue; }
    bincmp "$d/builtin_orig.bin" "$d/builtin_port.bin"
done

echo "== 4. 아이템 편집 6개 음원 × 11단계 (SaveItem 바이트 비교)"
for d in "$K"/items/*/; do
    w=$(basename "$d")
    "$B/item_edit_runner" "$K/wav/$w.wav" "$d" > /dev/null || { bad "items $w 실행"; continue; }
    for f in "$d"/orig_i*.bin; do bincmp "$f" "$d/port_${f##*/orig_}"; done
done

echo "== 5. 믹스 모드 0~5 (믹스·peak·레벨 비트 비교)"
(cd "$K/mix" && "$B/mix_mode_runner" "$K/mix/" > /dev/null) || bad "mix 실행"
for f in "$K"/mix/orig_c*.bin; do bincmp "$f" "$K/mix/port_${f##*/orig_}"; done

echo "== 6. 모핑 (엔진 경로. Windows에서는 비트 일치, SNR 120 dB 이상이면 통과)"
(cd "$K/morph" && "$B/morph_runner" "$K/morph/" > /dev/null) || bad "morph 실행"
for f in "$K"/morph/orig_m*.bin; do
    r=$("$B/bincmp" "$f" "$K/morph/port_${f##*/orig_}" 120); s=$?
    echo "  ${f##*/}: $r"; [ $s -eq 0 ] && ok || bad "morph ${f##*/}"
done

echo
echo "통과 $pass, 실패 $fail"
[ $fail -eq 0 ]
