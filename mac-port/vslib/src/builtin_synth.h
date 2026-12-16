// vslib 내장 합성기 실행 상태 (원본 아이템 객체 item+0x224 ~ +0x278).
// [관찰] 0x1001feb0 에서 만들고 GetSndData 계열이 이어서 쓴다.
#pragma once

#include <vector>

namespace vslib {

struct BuiltinState {
    // ---- 시간영역 피치 변환 0x10026490 이어 붙이기 상태 ----
    std::vector<double> tail;   // +0x224 (fs*2) 다음 블록으로 넘길 그레인 꼬리
    int    lastEnd = 0;         // +0x228 직전 호출의 끝 위치 (start+count)
    double carry = 0;           // +0x230 다음 그레인 출력 위치 - 블록 끝
    double lastGrain = 0;       // +0x238 꼬리 길이 계산용
    double epoch = 0;           // +0x240 원음 쪽 피치 마크 위치
    double prevPeriod = 0;      // +0x248 직전 원음 쪽 이동량

    // ---- 프레임 구동 0x10029340 ----
    int N = 0;                  // +0x258 프레임 길이 (1024·2^k ≥ fs/16, 최대 32768)
    std::vector<double> in;     // +0x25c 시간영역 변환 결과 (스테레오 N)
    std::vector<double> ring;   // +0x260 중첩 가산 링 (스테레오 N)
    int inStart = 0;            // +0x264
    int ringStart = 0;          // +0x268
    std::vector<double> win;    // +0x26c 해닝 창 N
    std::vector<double> bark;   // +0x270 (N/2+1) 주파수 → 대역 번호
    std::vector<int> ip;        // +0x274 Ooura 작업 영역
    std::vector<double> w;      // +0x278 Ooura 삼각함수 표 (N/2)

    // 사용 중 정수 작업 버퍼 (원본은 호출마다 calloc)
    std::vector<int> scratch;
};

} // namespace vslib
