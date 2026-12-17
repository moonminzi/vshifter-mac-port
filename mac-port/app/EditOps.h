#pragma once
// 원본 VocalShifter LE 3.47 의 편집 메뉴 명령 (구간 편집).
// 출처: vocalshifter_le.exe 안 HSP3 스크립트 start.ax 를 복호·역어셈블한 것 (#deffunc f0072 명령 분배기).
// 명령 번호는 원본 메뉴 ID 그대로다. 매개변수 기본값도 원본 전역 변수 초기값 그대로.
#include <juce_core/juce_core.h>
#include <vector>

#include "vslib.h"

namespace editops {

// 원본 매개변수 창 f0074 의 칸 종류
enum class Type {
    Int = 0,     // 정수
    Ratio = 1,   // 화면은 dB, 저장은 배율 (20·log10 ↔ 10^(x/20))
    Float = 2,   // 실수
    Combo = 3,   // 목록 (값 = 고른 번호)
    Pitch = 4,   // 피치 (cent, 6900 = A4)
    Item = 5,    // 아이템 목록 (값 = 아이템 번호)
};

struct Param {
    juce::String label, unit;
    Type type = Type::Int;
    double value = 0.0;          // 지난번 값 (원본처럼 다음 실행의 기본값이 된다)
    juce::StringArray choices;   // Combo
};

struct Command {
    int id = 0;
    juce::String name;           // 메뉴 이름
    juce::String title;          // 창 제목 (비면 매개변수 없음)
    std::vector<Param> params;
    bool needsSelection = true;  // 원본: (v3357 > 0) 조건
    bool keyParam = false;       // 첫 칸이 스케일 (아이템 조가 없으면 자동 판정값으로 채운다)
};

struct Group {
    juce::String name;
    std::vector<int> ids;        // 0 = 구분선
};

const std::vector<Group>& groups();
Command* find(int id);

struct Context {
    vslib::Project* proj = nullptr;
    int item = -1;                // 아이템 번호
    int s = 0, n = 0;             // 선택 구간 [s, s+n) (원본 프레임)
    double playSample = 0.0;      // 재생 위치 (프로젝트 샘플)
    int key = 0;                  // 아이템 조 (0 = 없음, 1..12 = C..B)
    int tune = 0;                 // 음률 0 평균율 1 순정률 2 피타고라스 3 중전
    bool clearPit = true;         // 원본 설정 clearPit: *PIT 를 고치면 편집 피치도 같이
    bool logFade = false;         // 원본 설정 ideVolDynLog
};

// 원본 cf0012: 선택 구간(없으면 아이템 전체)의 피치 분포로 장조 조를 고른다 (1..12)
int detectKey(const Context&);

// 명령 실행. values 는 params 순서의 값. 성공하면 빈 문자열.
juce::String run(int id, Context&, const std::vector<double>& values);

// 이 명령이 시간 제어점을 바꾸는지 (편집 길이가 바뀐다)
bool changesTiming(int id);

} // namespace editops
