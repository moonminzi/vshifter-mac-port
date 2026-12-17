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
    Time = 6,    // 시각 "MM:SS.mmm" (text 칸, value 는 초)
    Text = 7,    // 문자열 (text 칸)
};

struct Param {
    juce::String label, unit;
    Type type = Type::Int;
    double value = 0.0;          // 지난번 값 (원본처럼 다음 실행의 기본값이 된다)
    juce::StringArray choices;   // Combo
    juce::String text;           // Time·Text 의 값
};

struct Command {
    int id = 0;
    juce::String name;           // 메뉴 이름
    juce::String title;          // 창 제목 (비면 매개변수 없음)
    std::vector<Param> params;
    bool needsSelection = true;  // 원본: (v3357 > 0) 조건
    bool keyParam = false;       // 첫 칸이 스케일 (아이템 조가 없으면 자동 판정값으로 채운다)
    bool edits = true;           // false: 데이터를 고치지 않는다 (이동·선택·분석). 되돌리기에 넣지 않음
    bool result = false;         // 결과 창을 띄운다 (Context::info / actions)
    bool file = false;           // 파일을 고르는 명령 (화면 쪽에서 처리)
};

struct Group {
    juce::String name;
    std::vector<int> ids;        // 0 = 구분선
};

const std::vector<Group>& groups();       // 편집 메뉴 (데이터 편집)
const std::vector<Group>& itemGroups();   // 아이템 메뉴 (선택·이동·아이템 설정·분석·파일)
Command* find(int id);

struct Context {
    vslib::Project* proj = nullptr;
    int item = -1;                // 아이템 번호
    int s = 0, n = 0;             // 선택 구간 [s, s+n) (원본 프레임)
    double playSample = 0.0;      // 재생 위치 (프로젝트 샘플)
    int key = 0;                  // 아이템 조 (0 = 없음, 1..12 = C..B)
    int tune = 0;                 // 음률 0 평균율 1 순정률 2 피타고라스 3 중전음률 4 사용자 정의
    const int8_t* userTune = nullptr;   // 음률 4 의 C..B 차이 (cent) [관찰] PrjItem.userTune
    bool clearPit = true;         // 원본 설정 clearPit: *PIT 를 고치면 편집 피치도 같이
    bool logFade = false;         // 원본 설정 ideVolDynLog
    bool hasSel = false;          // 사용자가 구간을 실제로 골랐는지 (없으면 s/n 은 아이템 전체)
    int mode = 0;                 // 원본 v3342 지금 편집 대상: 0 PIT 1 FRM 2 VOL 3 PAN 4 DYN 5 TIME 6 *PIT 7 BRE 8 EQ1 9 EQ2 10 HEQ
    int action = 0;               // 결과 창에서 누른 버튼 (0 = 처음 실행, 1.. = actions 번호 + 1)

    // ---- 실행 결과 (화면이 반영한다)
    double seekSample = -1.0;     // >= 0: 재생 위치를 옮긴다 (프로젝트 샘플)
    int selA = -1, selB = -1;     // selA >= 0: 선택 구간을 [selA, selB) 로
    double loopA = -1.0, loopB = -1.0;   // loopA >= 0: 반복 구간 (프로젝트 샘플)
    bool loopClear = false, startPlay = false;
    juce::String info;            // 결과 창 내용
    juce::StringArray actions;    // 결과 창 버튼
};

// 원본 cf0012: 선택 구간(없으면 아이템 전체)의 피치 분포로 장조 조를 고른다 (1..12)
int detectKey(const Context&);

// 명령 실행. values 는 params 순서의 값. 성공하면 빈 문자열.
juce::String run(int id, Context&, const std::vector<double>& values);

// 이 명령이 시간 제어점을 바꾸는지 (편집 길이가 바뀐다)
bool changesTiming(int id);

// 창을 띄우기 전에 기본값을 채운다 (아이템 설정·라벨 편집·유무성 문턱 등 지금 값에서 시작하는 창)
void prepare(int id, const Context&);

// ---- 파일 (원본 f0154/f0155/f0158, f0160/f0161, f0016). 화면이 파일을 고르고 이 함수가 내용을 만든다
juce::String importNotesMidi(Context&, const juce::MemoryBlock& smf);              // 178
juce::MemoryBlock exportNotesMidi(const Context&, int ticksPerQuarter, int bendRange); // 179
juce::String importLabels(Context&, const juce::String& text);                     // 182
juce::String exportLabels(const Context&, bool afterTiming);                       // 183
juce::String exportPitchCsv(const vslib::Project&);                                // 176

// 원본 146 "클립보드 데이터 표시": 195 로 복사한 값. mode 는 Context::mode 와 같은 번호.
// relSec(복사 시작 기준 편집 후 초)의 값을 돌려준다. 유성이 아니면 voiced=false
double clipboardLength();
bool clipboardValue(int mode, double relSec, double& value, bool& voiced);

// 시각 문자열 (원본 cf0112 / cf0113 "MM:SS.mmm")
juce::String formatTime(double sec);
double parseTime(const juce::String&);

} // namespace editops
