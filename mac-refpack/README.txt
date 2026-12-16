VocalShifter LE 3.47 Mac 포팅 검증용 기준 데이터 (개인 사용, 재배포 금지)

원본 vslib.dll / world4vs3.dll(Windows)로 만든 결과입니다. Mac에서:

  cd mac-port
  cmake -B build -DVSM_BUILD_APP=OFF -DVSM_BUILD_COMPARE=ON -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j
  sh tools/compare/check_mac.sh build <이 폴더>

마지막 줄이 "통과 108, 실패 0"이면 Windows에서와 같은 결과입니다.
wav/       시험 음원
ana/       원본 분석 결과(.vshp)  → 내장 분석기 비교
builtin/   내장 합성기 19가지      → 출력 비트 비교
items/     아이템 편집 11단계       → SaveItem 바이트 비교
mix/       믹스 모드 8가지          → 믹스·peak·레벨 비트 비교
morph/     모핑 4가지 + 원본 엔진 캐시 → SNR 비교
