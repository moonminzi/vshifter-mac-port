// 원본 편집 명령 이식. 각 함수 위 주석의 번호는 원본 메뉴 ID, vNNNN 은 start.ax 전역 변수 번호.
// 원본은 HSP 정수/실수 연산을 섞어 쓴다. int() 는 0 쪽으로 자르기, limit 는 양끝 포함.
#include "EditOps.h"

#include <cmath>
#include <cstring>
#include <map>

namespace editops {
namespace {

using vslib::CtrlPnt;
using vslib::Item;

constexpr double kPi = 3.141592653589793;

int limitI(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
double limitF(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
int16_t toI16(int v) { return (int16_t)limitI(v, -32768, 32767); }
double db(double r) { return 20.0 * std::log(r) / std::log(10.0); }

// ---- 음계 [관찰] f0043 표, cf0097/cf0101/cf0102/cf0103/cf0105 ------------------------
const int kMajor[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};                // v140
const int kJust[12]  = {0, 12, 4, 16, -14, -2, -10, 2, 14, -16, 18, -12};   // v142
const int kPyth[12]  = {0, -10, 4, -6, 8, -2, 12, 2, -8, 6, -4, 10};        // v143
const int kMean[12]  = {0, 17, -7, 10, -14, 3, -20, -3, 14, -10, 7, -17};   // v144

int mod12(int v) { return ((v % 12) + 12) % 12; }

// 사용자 정의 음률 (음률 4) [관찰] cf0101 의 _GetPrjItemUserTune 표. run/prepare 가 Context 에서 넣는다
const int8_t* gUserTune = nullptr;

bool inScale(int note, int key) {                 // cf0097
    if (key == 0) return true;
    return kMajor[mod12(note - (key - 1))] != 0;
}

double noteCent(int note, double fA4, int key, int tune) {   // cf0101
    const double a = fA4 != 440.0 ? 1200.0 * std::log(fA4 / 440.0) / std::log(2.0) : 0.0;
    int off = 0;
    if (key != 0) {
        const int k = key - 1;
        const int* t = tune == 1 ? kJust : tune == 2 ? kPyth : tune == 3 ? kMean : nullptr;
        if (t) off = t[mod12(note - k)] - t[mod12(9 - k)];
        else if (tune == 4 && gUserTune) off = gUserTune[mod12(note - k)] - gUserTune[mod12(9 - k)];
    }
    return note * 100.0 + a + off;
}

int noteCentI(int note, double fA4, int key, int tune) {     // cf0102
    return (int)(noteCent(note, fA4, key, tune) + 0.5);
}

int nearestNote(int cent, double fA4, int key, int tune) {   // cf0103
    int a = 0;
    if (fA4 != 440.0) {
        const double v = 1200.0 * std::log(fA4 / 440.0) / std::log(2.0);
        a = v >= 0.0 ? (int)(v + 0.5) : (int)(v - 0.5);
    }
    int n = (cent - a + 50) / 100;
    const int d0 = std::abs(noteCentI(n - 1, fA4, key, tune) - cent);
    const int d1 = std::abs(noteCentI(n, fA4, key, tune) - cent);
    const int d2 = std::abs(noteCentI(n + 1, fA4, key, tune) - cent);
    if (d0 < d1) --n;
    if (d2 < d1) ++n;
    return n;
}

int snapSemitone(int cent, double fA4, int key, int tune) {  // cf0105
    return noteCentI(nearestNote(cent, fA4, key, tune), fA4, key, tune);
}

// 스케일 안 음 중 가장 가까운 것 (n-1..n+1). 221/222/224/274 공통
int snapScale(int cent, double fA4, int key, int tune) {
    int best = cent, bd = 1200;
    int n = nearestNote(cent, fA4, key, tune) - 1;
    for (int k = 0; k < 3; ++k, ++n) {
        if (!inScale(n, key)) continue;
        const int v = noteCentI(n, fA4, key, tune);
        if (std::abs(v - cent) < bd) { best = v; bd = std::abs(v - cent); }
    }
    return best;
}

// ---- 명령 표 --------------------------------------------------------------------
const char* kKeys = "-\nC/Am\nDb/Bbm\nD/Bm\nEb/Cm\nE/C#m\nF/Dm\nGb/Ebm\nG/Em\nAb/Fm\nA/F#m\nBb/Gm\nB/G#m";
// 230 의 스케일 목록 [관찰] v3399: 장·단조 쌍 12 + 장조 12 + 단조 12
const char* kKeys37 = "-\nC/Am\nDb/Bbm\nD/Bm\nEb/Cm\nE/C#m\nF/Dm\nGb/Ebm\nG/Em\nAb/Fm\nA/F#m\nBb/Gm\nB/G#m"
                      "\nC\nDb\nD\nEb\nE\nF\nGb\nG\nAb\nA\nBb\nB"
                      "\nAm\nBbm\nBm\nCm\nC#m\nDm\nEbm\nEm\nFm\nF#m\nGm\nG#m";
// 아이템 설정의 키 목록 [관찰] f0319: 1..12 장조, 13..24 단조 (keyType = 1)
// 아이템 설정의 기준 음 (원본 baseNote: 기준 음=주파수 로 A4 를 정한다). C3..B5, 21 = A4
const char* kBaseNotes = "C3\nC#3\nD3\nD#3\nE3\nF3\nF#3\nG3\nG#3\nA3\nA#3\nB3"
                         "\nC4\nC#4\nD4\nD#4\nE4\nF4\nF#4\nG4\nG#4\nA4\nA#4\nB4"
                         "\nC5\nC#5\nD5\nD#5\nE5\nF5\nF#5\nG5\nG#5\nA5\nA#5\nB5";
// 원본 아이템 설정 창의 "일괄 변경" 체크 상자
const char* kApplyTo = "이 아이템\n모든 아이템";
const char* kKeyItem = "-\nC\nDb\nD\nEb\nE\nF\nGb\nG\nAb\nA\nBb\nB"
                       "\nAm\nBbm\nBm\nCm\nC#m\nDm\nEbm\nEm\nFm\nF#m\nGm\nG#m";

Param P(const char* label, const char* unit, Type t, double v, const char* choices = nullptr) {
    Param p;
    p.label = juce::String::fromUTF8(label);
    p.unit = juce::String::fromUTF8(unit);
    p.type = t;
    p.value = v;
    if (choices) p.choices = juce::StringArray::fromLines(juce::String::fromUTF8(choices));
    return p;
}

Command C(int id, const char* name, const char* title = "", std::vector<Param> params = {}, bool sel = true, bool key = false) {
    Command c;
    c.id = id;
    c.name = juce::String::fromUTF8(name);
    c.title = juce::String::fromUTF8(title);
    c.params = std::move(params);
    c.needsSelection = sel;
    c.keyParam = key;
    return c;
}

std::map<int, Command>& table() {
    static std::map<int, Command> t = [] {
        std::map<int, Command> m;
        auto add = [&](Command c) { m[c.id] = std::move(c); };
        const double r3 = std::pow(10.0, 3.0 / 20.0), rm3 = std::pow(10.0, -3.0 / 20.0);
        // 피치
        add(C(214, "초기화"));
        add(C(215, "센트 지정 피치 시프트...", "센트 지정 피치 시프트", {P("피치 시프트 양", "cent", Type::Int, 0)}));
        add(C(216, "도수 지정 피치 시프트...", "도수 지정 피치 시프트",
              {P("스케일", "", Type::Combo, 0, kKeys), P("피치 시프트 양", "도", Type::Int, 3)}, true, true));
        add(C(217, "피치 설정...", "피치 설정", {P("피치", "", Type::Pitch, 6000)}));
        add(C(219, "평균화"));
        add(C(218, "평활화...", "평활화",
              {P("평활화 모드", "", Type::Combo, 0, "추종 모드\n흔들림 보정 모드"), P("강도 (1~20)", "", Type::Int, 5)}));
        add(C(220, "비브라토 추가...", "비브라토 추가",
              {P("진폭", "cent", Type::Int, 50), P("주기", "ms", Type::Int, 200), P("어택 타임", "ms", Type::Int, 200),
               P("릴리스 타임", "ms", Type::Int, 200), P("위상", "도", Type::Int, 0)}));
        add(C(221, "퀀타이즈...", "퀀타이즈",
              {P("스케일", "", Type::Combo, 0, kKeys), P("퀀타이즈 단위", "", Type::Combo, 0, "반음\n스케일")}, true, true));
        add(C(222, "평균값을 퀀타이즈...", "평균값을 퀀타이즈",
              {P("스케일", "", Type::Combo, 0, kKeys), P("퀀타이즈 단위", "", Type::Combo, 0, "반음\n스케일")}, true, true));
        add(C(223, "자동 보정...", "자동 보정", {P("스케일", "", Type::Combo, 0, kKeys)}, true, true));
        add(C(224, "케로케로 보이스...", "케로케로 보이스",
              {P("스케일", "", Type::Combo, 0, kKeys), P("강도 (1~10)", "", Type::Int, 5)}, true, true));
        add(C(275, "편집 가능 (피치 있음)으로"));
        add(C(276, "편집 금지 (피치 없음)으로"));
        // 포먼트
        add(C(234, "초기화"));
        add(C(235, "포먼트 시프트...", "포먼트 시프트", {P("포먼트 시프트 양", "cent", Type::Int, 0)}));
        add(C(236, "포먼트 설정...", "포먼트 설정", {P("포먼트", "cent", Type::Int, 0)}));
        // 볼륨
        add(C(237, "초기화"));
        add(C(238, "볼륨 변경...", "볼륨 변경", {P("볼륨 변경량", "dB", Type::Ratio, 1.0)}));
        add(C(239, "볼륨 설정...", "볼륨 설정", {P("볼륨", "dB", Type::Ratio, 1.0)}));
        add(C(240, "뮤트"));
        add(C(241, "페이드 인"));
        add(C(242, "페이드 아웃"));
        add(C(243, "페이드 인→페이드 아웃...", "페이드 인→페이드 아웃",
              {P("페이드 인", "ms", Type::Int, 100), P("페이드 아웃", "ms", Type::Int, 100)}));
        add(C(244, "페이드 아웃→페이드 인...", "페이드 아웃→페이드 인",
              {P("페이드 아웃", "ms", Type::Int, 100), P("페이드 인", "ms", Type::Int, 100)}));
        add(C(245, "다이내믹스에 반영"));
        // 팬
        add(C(246, "초기화"));
        add(C(247, "팬 변경...", "팬 변경", {P("팬 변경량", "", Type::Float, 0.0)}));
        add(C(248, "팬 설정...", "팬 설정", {P("팬", "", Type::Float, 0.0)}));
        // 다이내믹스
        add(C(249, "초기화"));
        add(C(250, "노멀라이즈"));
        add(C(251, "다이내믹스 변경...", "다이내믹스 변경", {P("다이내믹스 변경량", "dB", Type::Ratio, 1.0)}));
        add(C(252, "뮤트"));
        add(C(253, "비브라토 추가...", "비브라토 추가",
              {P("진폭", "dB", Type::Ratio, 1.0), P("주기", "ms", Type::Int, 200), P("어택 타임", "ms", Type::Int, 200),
               P("릴리스 타임", "ms", Type::Int, 200), P("위상", "도", Type::Int, 0)}));
        add(C(254, "컴프레서...", "컴프레서",
              {P("스레시홀드", "dB", Type::Ratio, 0.5), P("레시오", "", Type::Float, 4.0), P("어택 타임", "ms", Type::Int, 0),
               P("릴리스 타임", "ms", Type::Int, 0), P("게인", "dB", Type::Ratio, 1.0)}));
        add(C(255, "리미터...", "리미터",
              {P("스레시홀드", "dB", Type::Ratio, 0.5), P("어택 타임", "ms", Type::Int, 0), P("릴리스 타임", "ms", Type::Int, 0),
               P("게인", "dB", Type::Ratio, 1.0)}));
        add(C(256, "증폭률 제한...", "증폭률 제한", {P("최대 증폭률", "dB", Type::Ratio, 100.0)}));
        add(C(257, "자동 조정...", "다이내믹스 자동 조정",
              {P("타깃 아이템", "", Type::Item, 0), P("타깃 음량", "dB", Type::Ratio, 0.5), P("레시오", "", Type::Float, 4.0),
               P("어택/릴리스 타임", "ms", Type::Int, 100), P("최대 게인", "dB", Type::Ratio, r3),
               P("최소 게인", "dB", Type::Ratio, rm3)}));
        // 타이밍
        add(C(258, "재생 위치에 제어점 추가", "", {}, false));
        add(C(259, "선택 구간에 제어점 추가"));
        add(C(260, "노트 위치에 제어점 추가", "", {}, false));
        add(C(261, "어택 검출...", "어택 검출", {P("문턱값 (1~100)", "", Type::Int, 60)}, false));
        add(C(262, "제어점 삭제", "", {}, false));
        const char* units = "4분음표\n8분음표\n16분음표\n32분음표\n64분음표\n사용자 지정";
        add(C(263, "편집 전 제어점 퀀타이즈...", "편집 전 제어점 퀀타이즈",
              {P("퀀타이즈 단위", "", Type::Combo, 0, units), P("사용자 지정", "tick (4분음표=480)", Type::Int, 480)}, false));
        add(C(264, "지난 설정으로 편집 전 제어점 퀀타이즈", "", {}, false));
        add(C(265, "편집 후 제어점 퀀타이즈...", "편집 후 제어점 퀀타이즈",
              {P("퀀타이즈 단위", "", Type::Combo, 0, units), P("사용자 지정", "tick (4분음표=480)", Type::Int, 480)}, false));
        add(C(266, "지난 설정으로 편집 후 제어점 퀀타이즈", "", {}, false));
        add(C(267, "초기화", "", {}, false));
        add(C(268, "트리밍"));
        add(C(269, "삭제"));
        // *PIT (피치 오검출 수정)
        add(C(270, "피치 초기화"));
        add(C(271, "피치 변경...", "*PIT 변경", {P("피치 변경량", "cent", Type::Int, 0)}));
        add(C(272, "피치 설정...", "*PIT 설정", {P("피치", "", Type::Pitch, 6000)}));
        add(C(273, "피치 평균화"));
        add(C(274, "퀀타이즈...", "퀀타이즈",
              {P("스케일", "", Type::Combo, 0, kKeys), P("퀀타이즈 단위", "", Type::Combo, 0, "반음\n스케일")}, true, true));
        // 숨소리·EQ1·EQ2·HEQ
        add(C(278, "초기화"));
        add(C(279, "브레스 변경...", "브레스 변경", {P("브레스 변경량", "", Type::Float, 0.0)}));
        add(C(280, "브레스 설정...", "브레스 설정", {P("브레스", "", Type::Float, 0.0)}));
        add(C(281, "초기화"));
        add(C(282, "EQ1 변경...", "EQ1 변경", {P("EQ1 변경량", "", Type::Float, 0.0)}));
        add(C(283, "EQ1 설정...", "EQ1 설정", {P("EQ1", "", Type::Float, 0.0)}));
        add(C(284, "초기화"));
        add(C(285, "EQ2 변경...", "EQ2 변경", {P("EQ2 변경량", "", Type::Float, 0.0)}));
        add(C(286, "EQ2 설정...", "EQ2 설정", {P("EQ2", "", Type::Float, 0.0)}));
        add(C(287, "초기화"));
        add(C(288, "HEQ 변경...", "HEQ 변경", {P("HEQ 변경량", "", Type::Float, 0.0)}));
        add(C(289, "HEQ 설정...", "HEQ 설정", {P("HEQ", "", Type::Float, 0.0)}));
        // 노트
        add(C(225, "노트 결합", "", {}, false));
        add(C(226, "노트 분할 (재생 위치)", "", {}, false));
        add(C(227, "노트 모두 선택", "", {}, false));
        add(C(228, "노트 선택 해제", "", {}, false));
        add(C(232, "케로케로 보이스 (노트)...", "케로케로 보이스", {P("스케일", "", Type::Combo, 0, kKeys)}, true, true));
        add(C(229, "노트 센트 시프트...", "피치 시프트 (센트 지정)", {P("피치 시프트 양", "cent", Type::Int, 0)}, false));
        add(C(230, "노트 도수 시프트...", "피치 시프트 (도수 지정)",
              {P("스케일", "", Type::Combo, 0, kKeys37), P("피치 시프트 양", "도", Type::Int, 3)}, false, true));
        add(C(231, "노트 자동 보정...", "자동 보정", {P("스케일", "", Type::Combo, 0, kKeys)}, false, true));
        add(C(233, "다른 아이템에 맞춤...", "다른 아이템에 맞춤", {P("아이템", "", Type::Item, 0)}, false));
        add(C(177, "노트 검출", "", {}, false));
        add(C(178, "노트 가져오기 (MIDI)...", "", {}, false));
        add(C(179, "노트 내보내기 (MIDI)...", "", {}, false));
        // 유무성
        add(C(277, "유무성 재판정...", "유무성 판정",
              {P("다이내믹스 문턱", "dB (-80~-1)", Type::Int, -40), P("주기성 문턱", "0~10000", Type::Int, 2500)}, false));
        // 라벨
        add(C(181, "라벨 추가 (선택 구간·재생 위치)", "", {}, false));
        add(C(290, "라벨 편집...", "라벨 편집",
              {P("시작 시각", "", Type::Time, 0), P("끝 시각", "", Type::Time, 0), P("이름", "", Type::Text, 0)}, false));
        add(C(291, "라벨 삭제", "", {}, false));
        add(C(182, "라벨 가져오기 (txt)...", "", {}, false));
        add(C(183, "라벨 내보내기 (txt)...", "", {}, false));
        // 선택·반복·클립보드
        add(C(188, "모두 선택", "", {}, false));
        add(C(189, "재생 위치보다 앞을 선택", "", {}, false));
        add(C(190, "재생 위치보다 뒤를 선택", "", {}, false));
        add(C(191, "선택 해제", "", {}, false));
        add(C(192, "선택 구간을 반복 구간으로"));
        add(C(193, "선택 구간 반복 재생"));
        add(C(194, "반복 해제", "", {}, false));
        add(C(195, "복사"));
        add(C(196, "붙여넣기 (지금 편집 대상)"));
        // 이동
        add(C(197, "재생 위치를 소절 오프셋으로", "", {}, false));
        add(C(198, "이전 소절로", "", {}, false));
        add(C(199, "다음 소절로", "", {}, false));
        add(C(200, "소절 번호로 이동...", "소절 번호로 이동", {P("소절", "", Type::Int, 1)}, false));
        add(C(201, "이전 라벨로", "", {}, false));
        add(C(202, "다음 라벨로", "", {}, false));
        // 아이템
        add(C(168, "아이템 설정...", "아이템 설정",
              {P("키", "", Type::Combo, 0, kKeyItem),
               P("음률", "", Type::Combo, 0, "평균율\n순정률\n피타고라스 음률\n중전음률\n사용자 정의"),
               P("사용자 정의 음률", "C..B cent, 쉼표로", Type::Text, 0),
               P("기준 음", "", Type::Combo, 21, kBaseNotes), P("기준 주파수", "Hz", Type::Float, 440.0),
               P("소절 오프셋", "", Type::Time, 0), P("타임 스트레치", "배 (0.01~100)", Type::Float, 1.0),
               P("적용 대상", "키·음률·기준 주파수", Type::Combo, 0, kApplyTo)}, false));
        {
            const char* bands[15] = {"25", "40", "63", "100", "160", "250", "400", "630", "1.0k", "1.6k", "2.5k", "4.0k", "6.3k", "10k", "16k"};
            std::vector<Param> e1, e2, h;
            for (int i = 0; i < 15; ++i) {
                e1.push_back(P((std::string(bands[i]) + " Hz").c_str(), "dB", Type::Float, 0.0));
                e2.push_back(P((std::string(bands[i]) + " Hz").c_str(), "dB", Type::Float, 0.0));
                h.push_back(P((std::to_string(i + 1) + " 배음").c_str(), "dB", Type::Float, 0.0));
            }
            for (auto* v : {&e1, &e2, &h}) v->push_back(P("적용 대상", "", Type::Combo, 0, kApplyTo));
            add(C(169, "아이템 EQ1 (밝기)...", "아이템 EQ1 설정 (-24~24 dB)", e1, false));
            add(C(1690, "아이템 EQ2 (명료도)...", "아이템 EQ2 설정 (-24~24 dB)", e2, false));
            add(C(170, "아이템 HEQ...", "아이템 HEQ 설정 (-96~96 dB)", h, false));
        }
        add(C(171, "속성", "", {}, false));
        add(C(172, "키 분석", "", {}, false));
        add(C(173, "음역 분석", "", {}, false));
        add(C(174, "기준 주파수 분석", "", {}, false));
        add(C(176, "피치 CSV 내보내기...", "", {}, false));
        add(C(184, "아이템을 WAV로 내보내기...", "", {}, false));
        add(C(186, "선택 구간을 WAV로 내보내기...", "", {}, false));
        for (int id : {188, 189, 190, 191, 192, 193, 194, 195, 198, 199, 200, 201, 202, 171, 172, 173, 174, 176, 179, 183, 184, 186})
            m[id].edits = false;
        for (int id : {171, 172, 173, 174}) m[id].result = true;
        for (int id : {176, 178, 179, 182, 183, 184, 186}) m[id].file = true;
        return m;
    }();
    return t;
}

// ---- 실행 문맥 --------------------------------------------------------------------
struct Run {
    Context& c;
    Item& it;
    int s, n, e;          // e = s + n (원본 v3356)
    int fs, ps, nf;
    double fA4;

    CtrlPnt& at(int f) { return it.ctrl[(size_t)f]; }
    bool voiced(int f) { return f >= 0 && f < nf && at(f).fixEdit == 0; }

    // cf0066 GetStretchEdtSec: 원본 시각(초) → 편집 시각(초)
    double edtSecOfFrame(double frame) const { return it.orgToEdit(frame * fs / ps) / fs; }
    double edtSmp(double org) const { return it.orgToEdit(org); }   // cf0064
    double orgSmp(double edt) const { return it.editToOrg(edt); }   // cf0063

    void setPitOrg(int f, int v) {
        at(f).pitOrg = toI16(v);
        if (c.clearPit) at(f).pitEdit = toI16(v);
    }

    // 원본 공통: 어택·릴리스 엔벨로프 (220/253/243)
    static double envelope(double t, double T, int att, int rel) {
        double g = 1.0;
        if (att != 0 && t < 0.001 * att) g = t / (0.001 * att);
        if (rel != 0 && (T - t) < 0.001 * rel) g = std::min(g, (T - t) / (0.001 * rel));
        return g;
    }
};

// 원본 cf0082: 위치(샘플)를 tick 격자에 반올림
double quantizeTick(const vslib::Project& p, int fs, double x, int unit) {
    const double tempo = p.hdr.tempo > 0 ? p.hdr.tempo : 120.0;
    const int meas = p.hdr.beatDen > 0 ? p.hdr.beatDen : 4;
    const double beat = 60.0 / tempo * meas / 4.0;
    const double tick = beat * fs * unit / 960.0;
    return x >= 0 ? tick * (int)(x / tick + 0.5) : tick * (int)(x / tick - 0.5);
}

// 시간 제어점 단조 보정 (원본 L1399~L1402): 뒤→앞으로 다음보다 작게, 앞→뒤로 이전보다 크게
void monotonic(std::vector<vslib::TimeCtrl>& v, bool org, int lo = 0, int hi = 1 << 30) {
    const int n = (int)v.size();
    auto get = [&](int i) -> double& { return org ? v[(size_t)i].org : v[(size_t)i].edt; };
    for (int k = 0; k < n - 1; ++k) {
        const int i = n - 2 - k;
        if (i < lo || i > hi) continue;
        if (get(i) >= get(i + 1)) get(i) = get(i + 1) - 1.0;
    }
    for (int k = 0; k < n - 1; ++k) {
        const int i = 1 + k;
        if (i < lo || i > hi) continue;
        if (get(i) <= get(i - 1)) get(i) = get(i - 1) + 1.0;
    }
}

int tickUnit(int sel, int custom) {
    if (sel != 5) return 960 >> limitI(sel, 0, 5);
    return custom * 2;
}

// ---- 클립보드 [관찰] 195/196: 프레임마다 편집 시각(선택 시작 기준 초)과 값 11개 ------------------
struct Clip {
    double t;
    int fix, pit, frm;
    double vol, pan, dyn;
    int pitOrg, bre, bri, clr, heq;
};
std::vector<Clip>& clipboard() { static std::vector<Clip> c; return c; }

// ---- 소절 [관찰] cf0109/cf0110/cf0111, f0369, cf0116 ---------------------------------------
struct Meter {
    double unit;     // cf0111: 4분음표 하나(박 단위)의 초
    int quarter;     // 4분음표 = 960 tick 기준 한 박의 tick
    int measLen;     // 한 소절의 tick
};
Meter meter(const vslib::Project& p) {
    const double tempo = p.hdr.tempo > 0 ? p.hdr.tempo : 120.0;
    const int num = p.hdr.beatNum > 0 ? p.hdr.beatNum : 4;
    const int den = p.hdr.beatDen > 0 ? p.hdr.beatDen : 4;
    double c110 = 60.0 / tempo;
    if (num == 6 || num == 9 || num == 12) c110 /= 3.0;
    Meter m;
    m.unit = c110 * den / 4.0;
    m.quarter = 960 * 4 / den;
    m.measLen = m.quarter * num;
    if (m.measLen <= 0) m.measLen = 3840;
    return m;
}
void measureOf(const Meter& m, double sec, int& meas, int& rem) {
    const double x = sec / m.unit * 960.0 + 1e-6;   // 소절 머리에 맞춘 뒤의 반올림 오차 보정
    const int tick = x >= 0 ? (int)x : -(int)(-x) - 1;
    meas = tick >= 0 ? tick / m.measLen : -((-tick + m.measLen - 1) / m.measLen);
    rem = tick - meas * m.measLen;
}
double measureStart(const Meter& m, int meas) { return (double)meas * m.measLen / 960.0 * m.unit; }

// ---- 표시 [관찰] cf0104 음 이름, cf0108 Hz ------------------------------------------------
juce::String noteName(int note) {
    static const char* n[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int oct = note >= 0 ? note / 12 - 1 : -((-note + 11) / 12) - 1;
    return juce::String(n[mod12(note)]) + juce::String(oct);
}
juce::String hzText(double cent) {
    const double hz = 440.0 * std::pow(2.0, (cent - 6900.0) / 1200.0);
    return juce::String(hz, hz < 100.0 ? 3 : hz < 1000.0 ? 2 : 1) + "Hz";
}

// 216/230 공통: 도수 이동 표 (1200 cent 안 위치 → 더할 cent)
std::vector<int> degreeMap(int k, int sh, double fA4, int tune) {
    int sc[8] = {}, m = 0;
    for (int i = 0; i < 12 && m < 7; ++i)
        if (inScale(60 + i, k)) sc[m++] = noteCentI(60 + i, fA4, k, tune);
    sc[7] = sc[0] + 1200;
    int dst[8] = {};
    for (int i = 0; i < 7; ++i) {
        const int q = i + sh + 70;
        dst[i] = sc[q % 7] + 1200 * (q / 7 - 10);
    }
    dst[7] = dst[0] + 1200;
    std::vector<int> map(1200, 0);
    for (int i = 0; i < 7; ++i) {
        const int a = sc[i], w = sc[i + 1] - a, b = dst[i], wb = dst[i + 1] - b;
        for (int j = 0; j < w; ++j) {
            const int x = a + j;
            map[(size_t)(((x % 1200) + 1200) % 1200)] = b + (int)((double)j / w * wb) - x;
        }
    }
    return map;
}

// cf0012: 조 판정 점수 (정규화 0..1). 반환 = 가장 높은 조 1..12
int keyScores(const Item& it, int a, int len, double out[12]) {
    const int nf = (int)it.ctrl.size();
    if (len <= 0) { a = 0; len = nf; }
    double hist[12] = {};
    for (int f = a; f < a + len && f < nf; ++f) {
        const auto& p = it.ctrl[(size_t)f];
        if (p.fixEdit != 0) continue;
        hist[mod12(nearestNote(p.pitOrg, 440.0, 0, 0))] += p.dynOrg;
    }
    double lo = 0, hi = 0;
    int best = 1;
    for (int k = 0; k < 12; ++k) {
        double v = 0;
        for (int d : {0, 2, 4, 5, 7, 9, 11}) v += hist[(d + k) % 12] / 7.0;
        for (int d : {1, 3, 6, 8, 10}) v -= hist[(d + k) % 12] / 5.0;
        out[k] = v;
        if (v < lo || k == 0) lo = v;
        if (v > hi || k == 0) { hi = v; best = k + 1; }
    }
    for (int k = 0; k < 12; ++k) out[k] = hi > lo ? (out[k] - lo) / (hi - lo) : 0.0;
    return best;
}

// 라벨 텍스트 (원본은 Shift-JIS 0x40 바이트. 여기서는 UTF-8 로 저장)
juce::String labelText(const vslib::LabelData& d) {
    char buf[0x41] = {};
    std::memcpy(buf, d.text, 0x40);
    return juce::String::fromUTF8(buf);
}
void setLabelText(vslib::LabelData& d, const juce::String& s) {
    std::memset(d.text, 0, sizeof(d.text));
    const auto u = s.toUTF8();
    size_t n = std::strlen(u.getAddress());
    if (n > 0x3f) n = 0x3f;
    while (n > 0 && (((unsigned char)u.getAddress()[n]) & 0xC0) == 0x80) --n;   // 글자 중간에서 자르지 않는다
    std::memcpy(d.text, u.getAddress(), n);
}

// 라벨: 선택 표시(flag) 된 것, 없으면 재생 위치를 덮는 것
int targetLabel(const Item& it, int playFrame) {
    vslib::LabelData d{};
    for (int i = 0; i < it.hdr.nLabel; ++i) {
        vslib::GetLabel(it, i, &d);
        if (d.flag != 0) return i;
    }
    for (int i = 0; i < it.hdr.nLabel; ++i) {
        vslib::GetLabel(it, i, &d);
        if (playFrame >= d.pos && playFrame <= d.length) return i;
    }
    return -1;
}

// 아이템 위치 변환 (프로젝트 샘플 ↔ 원본 프레임)
double prjOfFrame(const vslib::Project& p, int idx, double frame) {
    const Item& it = *p.items[idx];
    const int fs = it.hdr.sampFreq > 0 ? it.hdr.sampFreq : p.hdr.sampFreq;
    const int ps = it.hdr.ctrlPntPs > 0 ? it.hdr.ctrlPntPs : vslib::kFramesPerSecond;
    const double pfs = p.hdr.sampFreq > 0 ? p.hdr.sampFreq : fs;
    return p.prjItems[idx].offset + it.orgToEdit(frame * fs / ps) * pfs / fs;
}
double frameOfPrj(const vslib::Project& p, int idx, double x) {
    const Item& it = *p.items[idx];
    const int fs = it.hdr.sampFreq > 0 ? it.hdr.sampFreq : p.hdr.sampFreq;
    const int ps = it.hdr.ctrlPntPs > 0 ? it.hdr.ctrlPntPs : vslib::kFramesPerSecond;
    const double pfs = p.hdr.sampFreq > 0 ? p.hdr.sampFreq : fs;
    return it.editToOrg((x - p.prjItems[idx].offset) * fs / pfs) / fs * ps;
}

} // namespace

const std::vector<Group>& groups() {
    static const std::vector<Group> g = {
        {juce::String::fromUTF8("피치"), {214, 215, 216, 217, 219, 218, 220, 221, 222, 223, 224, 0, 275, 276}},
        {juce::String::fromUTF8("포먼트"), {234, 235, 236}},
        {juce::String::fromUTF8("볼륨"), {237, 238, 239, 240, 0, 241, 242, 243, 244, 0, 245}},
        {juce::String::fromUTF8("팬"), {246, 247, 248}},
        {juce::String::fromUTF8("다이내믹스"), {249, 250, 251, 252, 0, 253, 254, 255, 256, 257}},
        {juce::String::fromUTF8("타이밍"), {258, 259, 260, 261, 262, 0, 263, 264, 265, 266, 0, 267, 268, 269}},
        {juce::String::fromUTF8("*PIT (피치 오검출)"), {270, 271, 272, 273, 274}},
        {juce::String::fromUTF8("브레스"), {278, 279, 280}},
        {juce::String::fromUTF8("EQ1 (밝기)"), {281, 282, 283}},
        {juce::String::fromUTF8("EQ2 (명료도)"), {284, 285, 286}},
        {juce::String::fromUTF8("HEQ"), {287, 288, 289}},
        {juce::String::fromUTF8("유무성"), {275, 276, 277}},
        {juce::String::fromUTF8("노트"), {177, 0, 225, 226, 227, 228, 0, 229, 230, 231, 232, 233, 0, 178, 179}},
        {juce::String::fromUTF8("라벨"), {181, 290, 291, 0, 182, 183}},
    };
    return g;
}

const std::vector<Group>& itemGroups() {
    static const std::vector<Group> g = {
        {juce::String::fromUTF8("선택·반복·클립보드"), {188, 189, 190, 191, 0, 192, 193, 194, 0, 195, 196}},
        {juce::String::fromUTF8("이동"), {198, 199, 200, 0, 201, 202, 0, 197}},
        {juce::String::fromUTF8("아이템 설정"), {168, 169, 1690, 170, 0, 171}},
        {juce::String::fromUTF8("분석"), {172, 173, 174}},
        {juce::String::fromUTF8("내보내기"), {184, 186, 0, 176}},
    };
    return g;
}

Command* find(int id) {
    auto& t = table();
    auto i = t.find(id);
    return i == t.end() ? nullptr : &i->second;
}

bool changesTiming(int id) { return (id >= 258 && id <= 269) || id == 168; }

int detectKey(const Context& c) {
    if (!c.proj || c.item < 0 || !c.proj->items[c.item]) return 1;
    const Item& it = *c.proj->items[c.item];
    const double fA4 = c.proj->prjItems[c.item].freqA4 > 0 ? c.proj->prjItems[c.item].freqA4 : 440.0;
    const int nf = (int)it.ctrl.size();
    int a = c.s, len = c.n;
    if (len <= 0) { a = 0; len = nf; }
    double hist[12] = {};
    for (int f = a; f < a + len && f < nf; ++f) {
        const auto& p = it.ctrl[(size_t)f];
        if (p.fixEdit != 0) continue;
        const int note = nearestNote(p.pitOrg, fA4, 0, 0);
        hist[mod12(note)] += p.dynOrg;
    }
    double lo = 0, hi = 0;
    int best = 1;
    for (int k = 0; k < 12; ++k) {
        double v = 0;
        for (int d : {0, 2, 4, 5, 7, 9, 11}) v += hist[(d + k) % 12] / 7.0;
        for (int d : {1, 3, 6, 8, 10}) v -= hist[(d + k) % 12] / 5.0;
        if (v < lo || k == 0) lo = v;
        if (v > hi || k == 0) { hi = v; best = k + 1; }
    }
    return best;
}

juce::String run(int id, Context& c, const std::vector<double>& val) {
    gUserTune = c.userTune;
    if (!c.proj || c.item < 0 || !c.proj->items[c.item]) return juce::String::fromUTF8("아이템이 없습니다.");
    Item& it = *c.proj->items[c.item];
    Command* cmd = find(id);
    if (!cmd) return "unknown command";
    if (cmd->needsSelection && c.n <= 0) return juce::String::fromUTF8("먼저 구간을 선택하세요.");
    auto v = [&](size_t i) { return i < val.size() ? val[i] : (i < cmd->params.size() ? cmd->params[i].value : 0.0); };
    for (size_t i = 0; i < cmd->params.size() && i < val.size(); ++i) cmd->params[i].value = val[i];

    const int fs = it.hdr.sampFreq > 0 ? it.hdr.sampFreq : c.proj->hdr.sampFreq;
    const int ps = it.hdr.ctrlPntPs > 0 ? it.hdr.ctrlPntPs : vslib::kFramesPerSecond;
    const int nf = (int)it.ctrl.size();
    c.s = limitI(c.s, 0, nf);
    c.n = limitI(c.n, 0, nf - c.s);
    const double fA4 = c.proj->prjItems[c.item].freqA4 > 0 ? c.proj->prjItems[c.item].freqA4 : 440.0;
    Run r{c, it, c.s, c.n, c.s + c.n, fs, ps, nf, fA4};
    const int s = r.s, e = r.e;
    const int key = c.key, tune = c.tune;
    juce::Random rng;

    switch (id) {
    // ---------------------------------------------------------------- 피치
    case 214:
        for (int f = s; f < e; ++f) r.at(f).pitEdit = r.at(f).pitOrg;
        break;
    case 215: {
        const int d = (int)v(0);
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) r.at(f).pitEdit = toI16(limitI(r.at(f).pitEdit + d, 0, 12800));
        break;
    }
    case 216: {
        const int k = limitI((int)v(0), 0, 12);
        const int deg = limitI((int)v(1), -15, 15);
        if (k == 0) return juce::String::fromUTF8("스케일을 고르세요.");
        int sh = 0;
        if (deg >= 1) sh = deg - 1;
        if (deg <= -1) sh = deg + 1;
        int sc[8] = {}, m = 0;
        for (int i = 0; i < 12 && m < 7; ++i)
            if (inScale(60 + i, k)) sc[m++] = noteCentI(60 + i, fA4, k, tune);
        sc[7] = sc[0] + 1200;
        int dst[8] = {};
        for (int i = 0; i < 7; ++i) {
            const int q = i + sh + 70;
            dst[i] = sc[q % 7] + 1200 * (q / 7 - 10);
        }
        dst[7] = dst[0] + 1200;
        std::vector<int> map(1200, 0);
        for (int i = 0; i < 7; ++i) {
            const int a = sc[i], w = sc[i + 1] - a, b = dst[i], wb = dst[i + 1] - b;
            for (int j = 0; j < w; ++j) {
                const int x = a + j;
                map[(size_t)(((x % 1200) + 1200) % 1200)] = b + (int)((double)j / w * wb) - x;
            }
        }
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) {
                const int p = r.at(f).pitEdit;
                r.at(f).pitEdit = toI16(limitI(p + map[(size_t)(((p % 1200) + 1200) % 1200)], 0, 12800));
            }
        break;
    }
    case 217: {
        const int p = limitI((int)v(0), 0, 12800);
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) r.at(f).pitEdit = toI16(p);
        break;
    }
    case 219: {
        int sum = 0, cnt = 0;
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) { sum += r.at(f).pitEdit; ++cnt; }
        if (cnt > 0)
            for (int f = s; f < e; ++f)
                if (r.voiced(f)) r.at(f).pitEdit = toI16(sum / cnt);
        break;
    }
    case 218: {
        const int mode = (int)v(0);
        const int st = limitI((int)v(1), 1, 20);
        std::vector<int> out((size_t)r.n, 0);
        if (mode == 0) {
            // 추종 모드: 1극 IIR, 무성에서 초기화
            const double a = 1.0 - std::pow(0.7, 1.0 + 0.6 * st);
            const double norm = 1.0 / (1.0 - a);
            bool reset = true;
            double y = 0.0;
            for (int f = s; f < e; ++f) {
                if (r.voiced(f)) {
                    const int x = r.at(f).pitEdit;
                    if (reset) { y = norm * x; reset = false; }
                    y = a * y + x;
                    out[(size_t)(f - s)] = (int)(y / norm + 0.5);
                } else {
                    reset = true;
                }
            }
        } else {
            // 흔들림 보정 모드: 유성 구간 안 ±2·강도 프레임 삼각 가중 평균
            for (int f = s; f < e; ++f) {
                if (!r.voiced(f)) continue;
                int a = f;
                for (int k = 0; k < st * 2; ++k) {
                    if (a == 0 || r.at(a - 1).fixEdit == 1) break;
                    --a;
                }
                int b = f;
                for (int k = 0; k < st * 2; ++k) {
                    if (b == nf - 1 || r.at(b + 1).fixEdit == 1) break;
                    ++b;
                }
                double sum = 0, w = 0;
                for (int k = a; k <= b; ++k) {
                    const double g = 1.0 - (double)std::abs(k - f) / (st * 2);
                    sum += g * r.at(k).pitEdit;
                    w += g;
                }
                out[(size_t)(f - s)] = w > 0 ? (int)(sum / w + 0.5) : r.at(b).pitEdit;
            }
        }
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) r.at(f).pitEdit = toI16(out[(size_t)(f - s)]);
        break;
    }
    case 220: {
        const int amp = (int)v(0);
        const int per = limitI((int)v(1), 10, 10000);
        const int att = limitI((int)v(2), 0, 10000);
        const int rel = limitI((int)v(3), 0, 10000);
        const int ph = (int)v(4);
        const double t0 = r.edtSecOfFrame(s), T = r.edtSecOfFrame(e) - t0;
        for (int f = s; f < e; ++f) {
            if (!r.voiced(f)) continue;
            const double t = r.edtSecOfFrame(f) - t0;
            const double g = Run::envelope(t, T, att, rel);
            const double x = g * amp * std::sin(2.0 * kPi * (t / (0.001 * per) + ph / 360.0));
            const int d = x >= 0.0 ? (int)(x + 0.5) : (int)(x - 0.5);
            r.at(f).pitEdit = toI16(limitI(r.at(f).pitEdit + d, 0, 12800));
        }
        break;
    }
    case 221: {
        const int k = limitI((int)v(0), 0, 12);
        const int unit = (int)v(1);
        for (int f = s; f < e; ++f) {
            if (!r.voiced(f)) continue;
            const int p = r.at(f).pitEdit;
            // 반음 단위는 원본도 아이템 조(v3349)로 계산한다
            r.at(f).pitEdit = toI16(unit == 0 ? snapSemitone(p, fA4, key, tune) : snapScale(p, fA4, k, tune));
        }
        break;
    }
    case 222: {
        const int k = limitI((int)v(0), 0, 12);
        const int unit = (int)v(1);
        int sum = 0, cnt = 0;
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) { sum += r.at(f).pitEdit; ++cnt; }
        if (cnt > 0) {
            const int avg = sum / cnt;
            const int q = unit == 0 ? snapSemitone(avg, fA4, key, tune) : snapScale(avg, fA4, k, tune);
            const int d = q - avg;
            for (int f = s; f < e; ++f)
                if (r.voiced(f)) r.at(f).pitEdit = toI16(r.at(f).pitEdit + d);
        }
        break;
    }
    case 223: {
        const int k = limitI((int)v(0), 0, 12);
        int W = 30;
        std::vector<double> off((size_t)r.n, 0.0);
        for (int f = s; f < e; ++f) {
            const int a = limitI(f - W, 0, nf - 1), b = limitI(f + W, 0, nf - 1);
            double sum = 0, w = 0;
            for (int i = a; i <= b; ++i)
                if (r.voiced(i)) {
                    const double g = 1.0 - (double)std::abs(i - f) / W;
                    sum += g * r.at(i).pitEdit;
                    w += g;
                }
            if (w > 0.0) {
                const double mean = sum / w;
                const int q = snapSemitone((int)(mean + 0.5), fA4, k, tune);
                off[(size_t)(f - s)] = q - mean;
            }
        }
        W = 20;
        for (int j = 0; j < r.n; ++j) {
            const int a = limitI(j - W, 0, r.n - 1), b = limitI(j + W, 0, r.n - 1);
            double sum = 0, w = 0;
            for (int i = a; i <= b; ++i)
                if (r.voiced(s + i)) {
                    const double g = 1.0 - (double)std::abs(i - j) / W;
                    sum += g * off[(size_t)i];
                    w += g;
                }
            if (w > 0.0 && r.voiced(s + j)) {
                const double x = sum / w;
                const int d = x >= 0.0 ? (int)(x + 0.5) : (int)(x - 0.5);
                r.at(s + j).pitEdit = toI16(limitI(r.at(s + j).pitEdit + d, 0, 12800));
            }
        }
        break;
    }
    case 224: {
        const int k = limitI((int)v(0), 0, 12);
        const int st = limitI((int)v(1), 1, 10);
        // 1) 강도 10 IIR (400 cent 넘게 뛰면 다시 시작. 무성에서는 초기화하지 않음)
        {
            const double a = 1.0 - std::pow(0.7, 1.0 + 0.6 * 10);
            const double norm = 1.0 / (1.0 - a);
            std::vector<int> out((size_t)r.n, 0);
            bool reset = true;
            double y = 0.0;
            for (int f = s; f < e; ++f) {
                if (!r.voiced(f)) continue;
                const int x = r.at(f).pitEdit;
                if (reset) { y = norm * x; reset = false; }
                if (std::abs((int)(y / norm + 0.5) - x) > 400) y = norm * x;
                y = a * y + x;
                out[(size_t)(f - s)] = (int)(y / norm + 0.5);
            }
            for (int f = s; f < e; ++f)
                if (r.voiced(f)) r.at(f).pitEdit = toI16(out[(size_t)(f - s)]);
        }
        // 2) 스케일 퀀타이즈
        auto quant = [&] {
            for (int f = s; f < e; ++f)
                if (r.voiced(f)) r.at(f).pitEdit = toI16(snapScale(r.at(f).pitEdit, fA4, k, tune));
        };
        quant();
        // 3) 음이 바뀌는 곳에 무작위 장식음 (300 ms 동안 같은 음이 이어질 때)
        const int win = ps * 300 / 1000;
        int pos = s;
        while (pos <= s + r.n - 1 - win) {
            const auto& p0 = r.at(pos);
            const auto& p1 = r.at(pos + 1);
            const int pit1 = p1.pitEdit;
            if ((p0.fixEdit | p1.fixEdit) == 0 && p0.pitEdit != pit1) {
                bool broken = false;
                int last = pit1;
                for (int i = 0; i < win; ++i) {
                    const auto& q = r.at(pos + 1 + i);
                    last = q.pitEdit;
                    if (q.fixEdit == 1 || q.pitEdit != pit1) { broken = true; break; }
                }
                if (!broken && (st - 1) > rng.nextInt(10)) {
                    int type = rng.nextInt(3);
                    if ((st - 1) < rng.nextInt(10)) type = 0;
                    int a = 0, b = 0, amt = 0;
                    if (type == 0) { a = 0; b = ps * 150 / 1000; amt = -125; }
                    else if (type == 1) { a = 0; b = ps * 75 / 1000; amt = 125; }
                    else { a = ps * 75 / 1000; b = ps * 150 / 1000; amt = -125; }
                    if (last < pit1) amt = -amt;   // 원본 그대로 (끝까지 같은 음이면 뒤집히지 않는다)
                    for (int i = a; i <= b; ++i) {
                        auto& q = r.at(pos + 1 + i);
                        q.pitEdit = toI16(q.pitEdit + amt);
                    }
                }
                pos += win;
            } else {
                ++pos;
            }
        }
        // 4) 다시 퀀타이즈
        quant();
        break;
    }
    case 275:
        for (int f = s; f < e; ++f) r.at(f).fixEdit = 0;
        break;
    case 276:
        for (int f = s; f < e; ++f) r.at(f).fixEdit = 1;
        break;
    // ---------------------------------------------------------------- 포먼트
    case 234:
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) r.at(f).frm = 0;
        break;
    case 235:
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) r.at(f).frm = toI16(limitI(r.at(f).frm + (int)v(0), -2400, 2400));
        break;
    case 236:
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) r.at(f).frm = toI16(limitI((int)v(0), -2400, 2400));
        break;
    // ---------------------------------------------------------------- 볼륨
    case 237: for (int f = s; f < e; ++f) r.at(f).vol = 1.0; break;
    case 238: for (int f = s; f < e; ++f) r.at(f).vol = limitF(r.at(f).vol * v(0), 0.0, 2.0); break;
    case 239: for (int f = s; f < e; ++f) r.at(f).vol = limitF(v(0), 0.0, 2.0); break;
    case 240: for (int f = s; f < e; ++f) r.at(f).vol = 0.0; break;
    case 241:
    case 242:
    case 243:
    case 244: {
        const double t0 = r.edtSecOfFrame(s), T = r.edtSecOfFrame(e) - t0;
        const double floorDb = 20.0 * std::log(1.0 / 32768.0) / std::log(10.0);
        const int p0 = limitI((int)v(0), 0, 10000), p1 = limitI((int)v(1), 0, 10000);
        for (int f = s; f < e; ++f) {
            const double t = r.edtSecOfFrame(f) - t0;
            double g = 0.0;
            if (id == 241 || id == 242) {
                const double x = T > 0 ? t / T : 0.0;
                if (!c.logFade) g = id == 241 ? x : 1.0 - x;
                else g = std::pow(10.0, ((id == 241 ? 1.0 - x : x) * floorDb) / 20.0);
            } else {
                if (id == 243) {
                    g = Run::envelope(t, T, p0, p1);
                } else {
                    g = 0.0;
                    if (p0 != 0 && t < 0.001 * p0) g = 1.0 - t / (0.001 * p0);
                    if (p1 != 0 && (T - t) < 0.001 * p1) g = std::max(g, 1.0 - (T - t) / (0.001 * p1));
                }
                if (c.logFade) g = std::pow(10.0, ((1.0 - g) * floorDb) / 20.0);
            }
            r.at(f).vol = limitF(g, 0.0, 1.0);
        }
        break;
    }
    case 245:
        for (int f = s; f < e; ++f) {
            r.at(f).dynEdit = limitF(r.at(f).dynEdit * r.at(f).vol, 0.0, 1.0);
            r.at(f).vol = 1.0;
        }
        break;
    // ---------------------------------------------------------------- 팬
    case 246: for (int f = s; f < e; ++f) r.at(f).pan = 0.0; break;
    case 247: for (int f = s; f < e; ++f) r.at(f).pan = limitF(r.at(f).pan + v(0), -1.0, 1.0); break;
    case 248: for (int f = s; f < e; ++f) r.at(f).pan = limitF(v(0), -1.0, 1.0); break;
    // ---------------------------------------------------------------- 다이내믹스
    case 249: for (int f = s; f < e; ++f) r.at(f).dynEdit = r.at(f).dynOrg; break;
    case 250: {
        double mx = 0.0;
        for (int f = s; f < e; ++f) mx = std::max(mx, r.at(f).dynEdit);
        if (mx > 0.0)
            for (int f = s; f < e; ++f) r.at(f).dynEdit *= 1.0 / mx;
        break;
    }
    case 251: for (int f = s; f < e; ++f) r.at(f).dynEdit = limitF(r.at(f).dynEdit * v(0), 0.0, 1.0); break;
    case 252: for (int f = s; f < e; ++f) r.at(f).dynEdit = 0.0; break;
    case 253: {
        const double ampDb = db(v(0));
        const int per = limitI((int)v(1), 10, 10000);
        const int att = limitI((int)v(2), 0, 10000);
        const int rel = limitI((int)v(3), 0, 10000);
        const int ph = (int)v(4);
        const double t0 = r.edtSecOfFrame(s), T = r.edtSecOfFrame(e) - t0;
        for (int f = s; f < e; ++f) {
            if (!r.voiced(f)) continue;
            const double t = r.edtSecOfFrame(f) - t0;
            const double g = Run::envelope(t, T, att, rel);
            const double x = g * ampDb * std::sin(2.0 * kPi * (t / (0.001 * per) + ph / 360.0));
            r.at(f).dynEdit = limitF(r.at(f).dynEdit * std::pow(10.0, x / 20.0), 0.0, 1.0);
        }
        break;
    }
    case 254:
    case 255: {
        const bool comp = id == 254;
        const double thr = limitF(v(0), 0.0, 1.0);
        const double ratio = comp ? limitF(v(1), 1.0, 100.0) : 1.0;
        const size_t o = comp ? 1 : 0;
        const double att = 0.001 * limitI((int)v(1 + o), 0, 5000);
        const double rel = 0.001 * limitI((int)v(2 + o), 0, 5000);
        const double gain = limitF(v(3 + o), 0.0, 10000.0);
        const double thrDb = limitF(db(thr), -360.0, 0.0);
        double cur = 1.0, peak = 1.0;
        for (int f = s; f < e; ++f) {
            const double dt = r.edtSecOfFrame(f) - r.edtSecOfFrame(f - 1.0);
            const double d = r.at(f).dynEdit;
            double g = 1.0;
            if (d > thr) {
                if (comp) {
                    const double inDb = limitF(db(d), -360.0, 0.0);
                    g = std::pow(10.0, (thrDb + (inDb - thrDb) / ratio) / 20.0) / d;
                } else {
                    g = thr / d;
                }
            }
            if (g == cur) {
                if (d <= thr) peak = 1.0;
            } else if (g < cur) {
                cur = att == 0.0 ? g : limitF(cur - (1.0 - g) * dt / att, g, 1.0);
                if (g < peak) peak = g;
            } else {
                cur = rel == 0.0 ? g : limitF(cur + (1.0 - peak) * dt / rel, 0.0, g);
            }
            r.at(f).dynEdit = limitF(d * cur * gain, 0.0, 1.0);
        }
        break;
    }
    case 256:
        for (int f = s; f < e; ++f) r.at(f).dynEdit = std::min(r.at(f).dynEdit, r.at(f).dynOrg * v(0));
        break;
    case 257: {
        int nItem = c.proj->hdr.nItem;
        const int target = limitI((int)v(0), 0, std::max(0, nItem - 1));
        const double level = limitF(v(1), 0.0, 1.0);
        const double ratio = limitF(v(2), 1.0, 100.0);
        const int ms = limitI((int)v(3), 0, 5000);
        const double gmax = limitF(v(4), 0.0, 10000.0), gmin = limitF(v(5), 0.0, 10000.0);
        std::vector<double> g((size_t)r.n, 1.0), sm((size_t)r.n, 1.0);
        const Item* tg = target != c.item && target < nItem ? c.proj->items[target].get() : nullptr;
        for (int f = s; f < e; ++f) {
            const double d = r.at(f).dynEdit;
            if (d == 0.0) continue;
            double want = level;
            if (tg) {
                double t = r.edtSecOfFrame(f);
                t += c.proj->prjItems[c.item].offset / fs;
                t -= c.proj->prjItems[target].offset / fs;
                const double len = (double)tg->editSample() / fs;
                if (t >= 0.0 && t < len) {
                    const double org = tg->editToOrg(t * fs) / fs;
                    const int tn = (int)tg->ctrl.size();
                    const int fi = limitI((int)(org * ps), 0, tn - 1);
                    want = tn > 0 ? tg->ctrl[(size_t)fi].dynEdit * level : level;
                }
            }
            const double wDb = limitF(db(want), -360.0, 0.0);
            const double inDb = limitF(db(d), -360.0, 0.0);
            g[(size_t)(f - s)] = std::pow(10.0, (wDb + (inDb - wDb) / ratio) / 20.0) / d;
        }
        for (auto& x : g) x = limitF(x, gmin, gmax);
        int w = ms / 5;
        if (w == 0) w = 1;
        for (int f = s; f < e; ++f) {
            const int a = std::max(f - w * 3, s), b = std::min(f + w * 3, e - 1);
            double sum = 0, ws = 0;
            for (int i = a; i <= b; ++i) {
                const double x = (double)(i - f) / w * 2.0 * kPi;
                const double k = x != 0.0 ? std::sin(x) / x : 1.0;
                sum += g[(size_t)(i - s)] * k;
                ws += k;
            }
            sm[(size_t)(f - s)] = ws != 0.0 ? sum / ws : 1.0;
        }
        for (int f = s; f < e; ++f) r.at(f).dynEdit = limitF(r.at(f).dynEdit * sm[(size_t)(f - s)], 0.0, 1.0);
        break;
    }
    // ---------------------------------------------------------------- 타이밍
    case 258: {
        const double edt = c.playSample - c.proj->prjItems[c.item].offset;
        vslib::AddTimeCtrl(it, r.orgSmp(edt), edt);
        vslib::UpdateRhythmTimeCtrl(it);
        break;
    }
    case 259: {
        for (int f : {s, e}) {
            const double org = (double)fs * f / ps;
            vslib::AddTimeCtrl(it, org, r.edtSmp(org));
        }
        vslib::UpdateRhythmTimeCtrl(it);
        break;
    }
    case 260: {
        const int nn = it.hdr.nNote;
        for (int i = 0; i < nn; ++i) {
            vslib::NoteData d{};
            if (vslib::GetNoteData(it, i, &d) != vslib::kOk) continue;
            for (int f : {d.start, d.start + d.length}) {
                const double org = (double)fs * f / ps;
                vslib::AddTimeCtrl(it, org, r.edtSmp(org));
            }
        }
        double prev = -1.0;
        for (size_t i = 0; i < it.time.size();) {
            if (it.time[i].org == prev) {
                it.time.erase(it.time.begin() + (long)i);
                it.hdr.nTimeCtrl = (int32_t)it.time.size();
            } else {
                prev = it.time[i].org;
                ++i;
            }
        }
        vslib::UpdateRhythmTimeCtrl(it);
        break;
    }
    case 261:
        it.hdr._136 = (int16_t)limitI((int)v(0), 1, 100);
        vslib::DetectAttackTctrl(it, false);
        vslib::UpdateRhythmTimeCtrl(it);
        break;
    case 262: {
        // 원본: 선택이 없으면 v3355 = v3356 = 재생 위치 프레임 근처 (구간 [s, e] 양끝 포함)
        const int n = (int)it.time.size();
        for (int k = 0; k < n - 2; ++k) {
            const int i = n - 2 - k;
            const int fr = (int)(it.time[(size_t)i].org / fs * ps + 0.5);
            if (fr >= s && fr <= e) {
                it.time.erase(it.time.begin() + i);
                it.hdr.nTimeCtrl = (int32_t)it.time.size();
            }
        }
        vslib::UpdateRhythmTimeCtrl(it);
        break;
    }
    case 263:
    case 264:
    case 265:
    case 266: {
        const bool before = id <= 264;
        // 264/266 은 263/265 에서 마지막으로 쓴 값 그대로 (원본 v3327/v3328 공유)
        Command* src = find(before ? 263 : 265);
        const int u = tickUnit(limitI((int)src->params[0].value, 0, 5), limitI((int)src->params[1].value, 1, 960));
        const double off = c.proj->prjItems[c.item].offset;   // 원본 v3372 (마디 오프셋 설정이 꺼져 있을 때)
        const auto orig = it.time;
        auto t = it.time;
        const int n = (int)t.size();
        for (int i = 1; i <= n - 2; ++i) {
            double org = orig[(size_t)i].org, edt = orig[(size_t)i].edt;
            const int fr = (int)(org / fs * ps + 0.5);
            if (fr < s || fr > e) continue;
            if (before) {
                const double o0 = org;
                org = quantizeTick(*c.proj, fs, org + off, u) - off;
                if (org - o0 > 0.0) {
                    const auto& nx = orig[(size_t)i + 1];
                    const double q = (nx.org - org) / (nx.org - o0);
                    edt += (1.0 - q) * (nx.edt - edt);
                } else if (o0 != orig[(size_t)i - 1].org) {
                    const auto& pv = orig[(size_t)i - 1];
                    const double q = (org - pv.org) / (o0 - pv.org);
                    edt -= (1.0 - q) * (edt - pv.edt);
                }
            } else {
                edt = quantizeTick(*c.proj, fs, edt + off, u) - off;
            }
            t[(size_t)i] = {org, edt};
        }
        if (before) monotonic(t, true);
        monotonic(t, false);
        for (int i = 1; i <= n - 2; ++i) it.time[(size_t)i] = t[(size_t)i];
        vslib::UpdateRhythmTimeCtrl(it);
        break;
    }
    case 267: {
        int a = -1, b = -1;
        const int n = (int)it.time.size();
        for (int i = 1; i < n; ++i) {
            const int fr = limitI((int)(it.time[(size_t)i].org / fs * ps + 0.5), 0, nf - 1);
            if (s <= fr && fr <= s + r.n) {
                if (a == -1) a = i;
                b = i;
            }
        }
        if (a >= 0) {
            auto t = it.time;
            for (int i = a; i <= b; ++i) t[(size_t)i].edt = t[(size_t)i].org;
            monotonic(t, false, a, b);
            for (int i = a; i <= b; ++i) it.time[(size_t)i] = t[(size_t)i];
            vslib::UpdateRhythmTimeCtrl(it);
        }
        break;
    }
    case 268:
    case 269: {
        const double o0 = (double)fs * s / ps, o1 = (double)fs * e / ps;
        const double e0 = r.edtSmp(o0), e1 = r.edtSmp(o1);
        vslib::AddTimeCtrl(it, o0, e0);
        vslib::AddTimeCtrl(it, o1, e1);
        for (auto& t : it.time) {
            if (id == 268) {
                t.edt = limitF(t.edt - e0, 0.0, e1 - e0);
            } else if (t.edt > e0) {
                t.edt = t.edt < e1 ? e0 : t.edt - (e1 - e0);
            }
        }
        vslib::UpdateRhythmTimeCtrl(it);
        break;
    }
    // ---------------------------------------------------------------- *PIT
    case 270:
        for (int f = s; f < e; ++f) r.setPitOrg(f, r.at(f).pitAnalyze[0]);
        break;
    case 271:
        for (int f = s; f < e; ++f) r.setPitOrg(f, limitI(r.at(f).pitOrg + (int)v(0), 0, 12800));
        break;
    case 272:
        for (int f = s; f < e; ++f) r.setPitOrg(f, limitI((int)v(0), 0, 12800));
        break;
    case 273: {
        int sum = 0, cnt = 0;
        for (int f = s; f < e; ++f)
            if (r.voiced(f)) { sum += r.at(f).pitOrg; ++cnt; }
        if (cnt > 0)
            for (int f = s; f < e; ++f)
                if (r.voiced(f)) r.setPitOrg(f, sum / cnt);
        break;
    }
    case 274: {
        const int k = limitI((int)v(0), 0, 12);
        const int unit = (int)v(1);
        for (int f = s; f < e; ++f) {
            if (!r.voiced(f)) continue;
            const int p = r.at(f).pitOrg;
            r.setPitOrg(f, unit == 0 ? snapSemitone(p, fA4, key, tune) : snapScale(p, fA4, k, tune));
        }
        break;
    }
    // ---------------------------------------------------------------- 브레스·EQ1·EQ2·HEQ
    case 278: case 281: case 284: case 287:
    case 279: case 282: case 285: case 288:
    case 280: case 283: case 286: case 289: {
        const int base = id < 281 ? 278 : id < 284 ? 281 : id < 287 ? 284 : 287;
        const int op = id - base;   // 0 초기화 1 변경 2 설정
        for (int f = s; f < e; ++f) {
            auto& p = r.at(f);
            int16_t& x = base == 278 ? p.breathiness : base == 281 ? p.brightness : base == 284 ? p.clearness : p.heq;
            const int d = (int)(100.0 * v(0));
            x = toI16(op == 0 ? 0 : op == 1 ? limitI(x + d, -10000, 10000) : limitI(d, -10000, 10000));
        }
        break;
    }
    // ---------------------------------------------------------------- 노트
    case 225: {
        const int nn = it.hdr.nNote;
        int first = -1, last = -1, start = -1, end = -1;
        for (int i = 0; i < nn; ++i) {
            vslib::NoteData d{};
            vslib::GetNoteData(it, i, &d);
            if (d.flag == 1) {
                if (first == -1) { first = i; start = d.start; }
                last = i;
                end = d.start + d.length;
            }
        }
        if (first < 0 || first >= last) return juce::String::fromUTF8("결합할 노트를 여러 개 선택하세요.");
        for (int k = 0; k < last - first; ++k) vslib::DelNoteData(it, first + 1);
        vslib::NoteData d{};
        vslib::GetNoteData(it, first, &d);
        d.length = end - start;
        vslib::SetNoteData(it, first, d);
        break;
    }
    case 226: {
        const double edt = c.playSample - c.proj->prjItems[c.item].offset;
        const int pf = limitI((int)(r.orgSmp(edt) / fs * ps + 0.5), 0, nf);
        const int nn = it.hdr.nNote;
        int idx = -1;
        vslib::NoteData d{};
        for (int i = 0; i < nn; ++i) {
            vslib::GetNoteData(it, i, &d);
            if (pf > d.start && pf < d.start + d.length) { idx = i; break; }
        }
        if (idx < 0) return juce::String::fromUTF8("재생 위치에 노트가 없습니다. 나눌 위치로 재생 위치를 옮기세요.");
        int a = pf;
        while (a > 0 && r.at(a - 1).fixEdit == 1) {
            --a;
            if (a == d.start) break;
        }
        int b = pf;
        while (b < nf && r.at(b).fixEdit == 1) {
            ++b;
            if (b == d.start + d.length) break;
        }
        vslib::DelNoteData(it, idx);
        if (a - d.start > 0) vslib::AddNoteData(it, d.start, a - d.start, (int16_t)d.pitch);
        if (d.start + d.length - b > 0) vslib::AddNoteData(it, b, d.start + d.length - b, (int16_t)d.pitch);
        break;
    }
    case 227:
    case 228: {
        const int nn = it.hdr.nNote;
        for (int i = 0; i < nn; ++i) {
            vslib::NoteData d{};
            vslib::GetNoteData(it, i, &d);
            d.flag = id == 227 ? 1u : 0u;
            vslib::SetNoteData(it, i, d);
        }
        break;
    }
    case 232: {
        const int k = limitI((int)v(0), 0, 12);
        const int nn = it.hdr.nNote;
        for (int i = 0; i < nn; ++i) {
            vslib::NoteData d{};
            vslib::GetNoteData(it, i, &d);
            if (d.flag != 1) continue;
            const int q = snapSemitone((int)d.pitch, fA4, k, tune);
            for (int f = d.start; f < d.start + d.length && f < nf; ++f)
                if (r.voiced(f)) r.at(f).pitEdit = toI16(q);
        }
        break;
    }
    // ---------------------------------------------------------------- 노트 (가중치 적용) 229~233
    case 229:
    case 230:
    case 231:
    case 233: {
        std::vector<double> w((size_t)std::max(nf, it.hdr.nCtrlPnt) + 1, 0.0);
        auto shiftNote = [&](int i, double shift) {   // 원본: CreateNoteWeight 후 pitEdit += int(w·shift)
            int rg[2] = {0, 0};
            if (vslib::CreateNoteWeight(it, w.data(), i, i, rg) != 0) return;
            for (int f = rg[0]; f < rg[1] && f < nf; ++f)
                if (r.voiced(f)) r.at(f).pitEdit = toI16(r.at(f).pitEdit + (int)(w[(size_t)f] * shift));
        };
        std::vector<int> map;
        int k = 0, kind = 0, sh = 0;
        const Item* dst = nullptr;
        int ti = -1;
        if (id == 230) {
            const int sel = (int)v(0);
            k = sel <= 0 ? 0 : limitI((sel - 1) % 12 + 1, 0, 12);
            kind = sel <= 0 ? 0 : (sel - 1) / 12;    // v3557: 0 쌍 1 장조 2 단조
            const int deg = limitI((int)v(1), -15, 15);
            if (k == 0) return juce::String::fromUTF8("스케일을 고르세요.");
            if (deg >= 1) sh = deg - 1;
            if (deg <= -1) sh = deg + 1;
            map = degreeMap(k, sh, fA4, tune);
        }
        if (id == 231) k = limitI((int)v(0), 0, 12);
        if (id == 233) {
            ti = (int)v(0);
            if (ti < 0 || ti >= c.proj->hdr.nItem || ti == c.item || !c.proj->items[ti])
                return juce::String::fromUTF8("맞출 다른 아이템을 고르세요.");
            dst = c.proj->items[ti].get();
        }
        int touched = 0;
        for (int i = 0; i < it.hdr.nNote; ++i) {
            vslib::NoteData d{};
            vslib::GetNoteData(it, i, &d);
            if (d.flag != 1) continue;
            const int pitch = (int)d.pitch;
            double shift = 0.0;
            if (id == 229) shift = (int)v(0);
            if (id == 230) {
                int x = map[(size_t)(((pitch % 1200) + 1200) % 1200)];
                if (kind != 0) {
                    const int nn = nearestNote(pitch, fA4, k, tune);
                    const int pos = mod12(nn - (k - 1) + (kind == 2 ? 3 : 0));   // v3558
                    if ((sh == 2 || sh == -5) && pos == 2) x += 200;
                    if ((sh == 4 || sh == -3) && pos == 2) x += 200;
                    if ((sh == 4 || sh == -3) && (pos == 4 || pos == 9 || pos == 11)) x += 100;
                }
                shift = x;
            }
            if (id == 231) shift = snapSemitone(pitch, fA4, k, tune) - pitch;
            if (id == 233) {
                // cf0013: 이 아이템의 원본 프레임 → 프로젝트 시각 → 대상 아이템의 원본 프레임
                auto mapFrame = [&](int f) {
                    const double x = prjOfFrame(*c.proj, c.item, f);
                    const int dnf = (int)dst->ctrl.size();
                    const double lim = prjOfFrame(*c.proj, ti, 0) +
                                       (double)dst->editSample() * c.proj->hdr.sampFreq / std::max(1, dst->hdr.sampFreq);
                    const double xc = std::min(std::max(x, prjOfFrame(*c.proj, ti, 0)), lim);
                    return limitI((int)frameOfPrj(*c.proj, ti, xc), 0, std::max(0, dnf - 1));
                };
                const int a = mapFrame(d.start), b = mapFrame(d.start + d.length);
                double sw = 0, sp = 0;
                for (int f = a; f < b; ++f) {
                    const auto& q = dst->ctrl[(size_t)f];
                    if (q.fixEdit != 0) continue;
                    sw += q.dynEdit;
                    sp += q.dynEdit * q.pitEdit;
                }
                if (sw <= 0) continue;
                shift = (int)(sp / sw) - pitch;
            }
            shiftNote(i, shift);
            ++touched;
        }
        if (touched == 0) return juce::String::fromUTF8("선택한 노트가 없습니다. 노트를 클릭하거나 '노트 모두 선택'을 먼저 하세요.");
        vslib::SetNotePitch(it);
        break;
    }
    case 177:
        vslib::DetectNote(it);
        break;
    // ---------------------------------------------------------------- 유무성 재판정 (cf0014)
    case 277: {
        if ((it.hdr.flags & 1) == 0) return juce::String::fromUTF8("이 아이템은 분석 정보가 없어 다시 판정할 수 없습니다.");
        it.hdr._13a = (int16_t)limitI((int)v(0), -80, -1);
        it.hdr._13e = (int16_t)(uint16_t)limitI((int)v(1), 0, 10000);
        vslib::AnalyzeFixFlg(it, s, e);
        vslib::SetNotePitch(it);
        break;
    }
    // ---------------------------------------------------------------- 라벨 181/290/291
    case 181: {
        int a = s, b = e;
        if (!c.hasSel) a = b = limitI((int)frameOfPrj(*c.proj, c.item, c.playSample), 0, nf);
        const char empty[0x40] = {};
        vslib::AddLabel(it, a, b, empty);
        for (int i = 0; i < it.hdr.nLabel; ++i) {
            vslib::LabelData d{};
            vslib::GetLabel(it, i, &d);
            d.flag = (d.pos == a && d.length == b) ? 1 : 0;
            vslib::SetLabel(it, i, d);
        }
        break;
    }
    case 290: {
        const int idx = targetLabel(it, (int)frameOfPrj(*c.proj, c.item, c.playSample));
        if (idx < 0) return juce::String::fromUTF8("편집할 라벨이 없습니다. 재생 위치를 라벨 위로 옮기세요.");
        vslib::LabelData d{};
        vslib::GetLabel(it, idx, &d);
        int a = limitI((int)(parseTime(cmd->params[0].text) * ps), 0, nf);
        int b = limitI((int)(parseTime(cmd->params[1].text) * ps), 0, nf);
        if (a > b) std::swap(a, b);
        d.pos = a;
        d.length = b;
        setLabelText(d, cmd->params[2].text);
        vslib::SetLabel(it, idx, d);
        vslib::SortLabels(it);
        break;
    }
    case 291: {
        bool any = false;
        for (int i = it.hdr.nLabel - 1; i >= 0; --i) {
            vslib::LabelData d{};
            vslib::GetLabel(it, i, &d);
            if (d.flag != 0) { vslib::DelLabel(it, i); any = true; }
        }
        if (!any) {
            const int idx = targetLabel(it, (int)frameOfPrj(*c.proj, c.item, c.playSample));
            if (idx < 0) return juce::String::fromUTF8("지울 라벨이 없습니다. 재생 위치를 라벨 위로 옮기세요.");
            vslib::DelLabel(it, idx);
        }
        break;
    }
    // ---------------------------------------------------------------- 선택 188~191
    case 188: c.selA = 0; c.selB = nf; break;
    case 189:
    case 190: {
        const int pf = limitI((int)frameOfPrj(*c.proj, c.item, c.playSample), 0, nf);
        c.selA = id == 189 ? 0 : pf;
        c.selB = id == 189 ? pf : nf;
        break;
    }
    case 191: c.selA = 0; c.selB = 0; break;
    // ---------------------------------------------------------------- 반복 192~194
    case 192:
    case 193:
        c.loopA = prjOfFrame(*c.proj, c.item, s);
        c.loopB = prjOfFrame(*c.proj, c.item, e);
        if (id == 193) { c.startPlay = true; c.seekSample = c.loopA; }
        break;
    case 194: c.loopClear = true; break;
    // ---------------------------------------------------------------- 복사·붙여넣기 195/196
    case 195: {
        auto& cb = clipboard();
        cb.clear();
        const double t0 = r.edtSecOfFrame(s);
        for (int f = s; f < e; ++f) {
            const auto& p = r.at(f);
            cb.push_back({r.edtSecOfFrame(f) - t0, p.fixEdit, p.pitEdit, p.frm, p.vol, p.pan, p.dynEdit,
                          p.pitOrg, p.breathiness, p.brightness, p.clearness, p.heq});
        }
        break;
    }
    case 196: {
        const auto& cb = clipboard();
        if (cb.empty()) return juce::String::fromUTF8("복사한 내용이 없습니다.");
        if (c.mode == 5) return juce::String::fromUTF8("타이밍은 붙여넣을 수 없습니다.");
        const double t0 = r.edtSecOfFrame(s);
        size_t k = 0;
        for (int f = s; f < e; ++f) {
            const double rel = r.edtSecOfFrame(f) - t0;
            while (k + 1 < cb.size() && cb[k].t < rel) ++k;
            const Clip& q = cb[k];
            auto& p = r.at(f);
            switch (c.mode) {
            case 0: if (q.fix == 0) p.pitEdit = toI16(q.pit); else p.fixEdit = 1; break;
            case 1: if (q.fix == 0) p.frm = toI16(q.frm); else p.fixEdit = 1; break;
            case 2: p.vol = q.vol; break;
            case 3: p.pan = q.pan; break;
            case 4: p.dynEdit = q.dyn; break;
            case 6: if (q.fix == 0) r.setPitOrg(f, q.pitOrg); else p.fixEdit = 1; break;
            case 7: p.breathiness = toI16(q.bre); break;
            case 8: p.brightness = toI16(q.bri); break;
            case 9: p.clearness = toI16(q.clr); break;
            case 10: p.heq = toI16(q.heq); break;
            case 11: p.fixEdit = (int16_t)q.fix; break;   // 이 앱의 유무성 편집 화면
            default: break;
            }
        }
        vslib::SetNotePitch(it);
        break;
    }
    // ---------------------------------------------------------------- 소절·라벨 이동 197~202
    case 197: {
        const double pfs = c.proj->hdr.sampFreq > 0 ? c.proj->hdr.sampFreq : fs;
        c.proj->prjItems[c.item].measOffset = (c.playSample - c.proj->prjItems[c.item].offset) / pfs;
        break;
    }
    case 198:
    case 199:
    case 200: {
        const double pfs = c.proj->hdr.sampFreq > 0 ? c.proj->hdr.sampFreq : fs;
        const auto& pi = c.proj->prjItems[c.item];
        const double base = pi.measOffset != 0.0 ? pi.offset + pi.measOffset * pfs : 0.0;
        const Meter m = meter(*c.proj);
        int meas = 0, rem = 0;
        measureOf(m, (c.playSample - base) / pfs, meas, rem);
        int target = id == 198 ? (rem > 0 ? meas : meas - 1) : id == 199 ? meas + 1 : (int)v(0) - 1;
        c.seekSample = std::max(0.0, measureStart(m, target) * pfs + base);
        break;
    }
    case 201:
    case 202: {
        const double pfs = c.proj->hdr.sampFreq > 0 ? c.proj->hdr.sampFreq : fs;
        const double tol = 0.001 * pfs;
        const int n = it.hdr.nLabel;
        for (int k = 0; k < n; ++k) {
            const int i = id == 201 ? n - 1 - k : k;
            vslib::LabelData d{};
            vslib::GetLabel(it, i, &d);
            const double x = prjOfFrame(*c.proj, c.item, d.pos);
            if ((id == 201 && x < c.playSample - tol) || (id == 202 && x > c.playSample + tol)) { c.seekSample = x; break; }
        }
        if (c.seekSample < 0) return juce::String::fromUTF8(id == 201 ? "앞쪽에 라벨이 없습니다." : "뒤쪽에 라벨이 없습니다.");
        break;
    }
    // ---------------------------------------------------------------- 아이템 설정 168 (f0319)
    case 168: {
        auto& pi = c.proj->prjItems[c.item];
        const int ki = limitI((int)v(0), 0, 24);
        pi.key = ki > 12 ? ki - 12 : ki;
        pi.keyType = (int8_t)(ki > 12 ? 1 : 0);
        pi.tune = limitI((int)v(1), 0, 4);
        juce::StringArray ut;
        ut.addTokens(cmd->params[2].text, ",", "");
        for (int i = 0; i < 12; ++i) pi.userTune[i] = (int8_t)limitI(i < ut.size() ? ut[i].trim().getIntValue() : 0, -128, 127);
        // 기준 음=주파수 → A4 (기준 음과 A4 사이는 고른 음률로 계산한다, cf0101)
        pi.baseNote = (uint16_t)(48 + limitI((int)v(3), 0, 35));
        pi.baseFreq = limitF(v(4), 20.0, 4000.0);
        pi.baseType = 3;   // 원본 창 값
        {
            const int8_t* saveUt = gUserTune;
            gUserTune = pi.userTune;
            const double off = noteCent(69, 440.0, pi.key, pi.tune) - noteCent(pi.baseNote, 440.0, pi.key, pi.tune);
            gUserTune = saveUt;
            pi.freqA4 = limitF(pi.baseFreq * std::pow(2.0, off / 1200.0), 220.0, 880.0);
        }
        pi.measOffset = parseTime(cmd->params[5].text);
        if ((int)v(7) == 1)
            for (int k = 0; k < c.proj->hdr.nItem; ++k) {
                if (k == c.item || !c.proj->items[k]) continue;
                auto& q = c.proj->prjItems[k];
                q.key = pi.key; q.keyType = pi.keyType; q.tune = pi.tune;
                std::memcpy(q.userTune, pi.userTune, sizeof(q.userTune));
                q.baseNote = pi.baseNote; q.baseFreq = pi.baseFreq; q.baseType = pi.baseType; q.freqA4 = pi.freqA4;
            }
        const double want = limitF(v(6), 0.01, 100.0);
        const int nt = (int)it.time.size();
        if (nt >= 2 && it.time[(size_t)nt - 1].org > 0) {
            const double cur = it.time[(size_t)nt - 1].edt / it.time[(size_t)nt - 1].org;
            if (std::abs(want - cur) > 1e-6 && cur > 0) {
                const double f = want / cur;
                for (int i = 1; i < nt; ++i) it.time[(size_t)i].edt *= f;
                vslib::UpdateRhythmTimeCtrl(it);
            }
        }
        break;
    }
    case 169:
    case 1690:
    case 170: {
        int16_t* curve = id == 169 ? it.hdr.brightCurve : id == 1690 ? it.hdr.clearCurve : it.hdr.heqCurve;
        const int lim = id == 170 ? 960 : 240;
        for (int i = 0; i < 15; ++i) {
            const double x = v((size_t)i) * 10.0;
            curve[i] = (int16_t)limitI((int)(x >= 0 ? x + 0.5 : x - 0.5), -lim, lim);
        }
        if ((int)v(15) == 1)
            for (int k = 0; k < c.proj->hdr.nItem; ++k) {
                if (k == c.item || !c.proj->items[k]) continue;
                auto& h = c.proj->items[k]->hdr;
                std::memcpy(id == 169 ? h.brightCurve : id == 1690 ? h.clearCurve : h.heqCurve, curve, sizeof(int16_t) * 15);
            }
        break;
    }
    // ---------------------------------------------------------------- 분석 171~174
    case 171: {
        const auto& pi = c.proj->prjItems[c.item];
        char path[0x101] = {};
        std::memcpy(path, pi.path, 0x100);
        const double org = (double)it.hdr.orgSample / std::max(1, fs), edt = (double)it.editSample() / std::max(1, fs);
        c.info << juce::String::fromUTF8("파일: ") << juce::String::fromUTF8(path) << "\n"
               << juce::String::fromUTF8("샘플링 주파수: ") << fs << " Hz,  " << it.hdr.channel << " ch\n"
               << juce::String::fromUTF8("길이: ") << formatTime(org) << juce::String::fromUTF8("  (편집 후 ") << formatTime(edt) << ")\n"
               << juce::String::fromUTF8("시작 위치: ") << formatTime(pi.offset / std::max(1, c.proj->hdr.sampFreq)) << "\n"
               << juce::String::fromUTF8("제어점: ") << nf << " (" << ps << juce::String::fromUTF8("/초)\n")
               << juce::String::fromUTF8("노트: ") << it.hdr.nNote << juce::String::fromUTF8(",  라벨: ") << it.hdr.nLabel
               << juce::String::fromUTF8(",  시간 제어점: ") << (int)it.time.size() << "\n"
               << juce::String::fromUTF8("A4 = ") << juce::String(fA4, 2) << " Hz";
        break;
    }
    case 172: {
        double sc[12];
        const int best = keyScores(it, s, c.n, sc);
        if (c.action == 1) {
            c.proj->prjItems[c.item].key = best;
            c.proj->prjItems[c.item].keyType = 0;
            break;
        }
        static const char* names[12] = {"C/Am", "Db/Bbm", "D/Bm", "Eb/Cm", "E/C#m", "F/Dm", "Gb/Ebm", "G/Em", "Ab/Fm", "A/F#m", "Bb/Gm", "B/G#m"};
        c.info << juce::String::fromUTF8("판정 결과: ") << names[best - 1] << "\n\n";
        for (int k = 0; k < 12; ++k)
            c.info << juce::String(names[k]).paddedRight(' ', 7) << juce::String::repeatedString(juce::String::fromUTF8("█"), (int)(sc[k] * 20 + 0.5))
                   << "  " << juce::String(sc[k], 2) << "\n";
        c.actions.add(juce::String::fromUTF8("아이템 설정에 적용"));
        break;
    }
    case 173: {
        int lo = -1, hi = -1;
        for (int f = 0; f < nf; ++f) {
            if (!r.voiced(f)) continue;
            if (lo < 0 || r.at(f).pitEdit < r.at(lo).pitEdit) lo = f;
            if (hi < 0 || r.at(f).pitEdit > r.at(hi).pitEdit) hi = f;
        }
        if (lo < 0) return juce::String::fromUTF8("피치가 있는 구간이 없습니다.");
        if (c.action == 1 || c.action == 2) {
            const int f = c.action == 1 ? lo : hi;
            c.selA = std::max(0, f - ps / 2);
            c.selB = std::min(nf, f + ps / 2);
            c.seekSample = prjOfFrame(*c.proj, c.item, f);
            break;
        }
        const double pfs = c.proj->hdr.sampFreq > 0 ? c.proj->hdr.sampFreq : fs;
        auto line = [&](const char* what, int f) {
            const int p = r.at(f).pitEdit;
            const int nn = nearestNote(p, fA4, key, tune);
            const int dc = p - noteCentI(nn, fA4, key, tune);
            c.info << juce::String::fromUTF8(what) << formatTime(prjOfFrame(*c.proj, c.item, f) / pfs) << "   "
                   << noteName(nn) << (dc >= 0 ? " +" : " ") << dc << " cent   " << hzText(p) << "\n";
        };
        line("최저  ", lo);
        line("최고  ", hi);
        c.actions.add(juce::String::fromUTF8("최저 위치로"));
        c.actions.add(juce::String::fromUTF8("최고 위치로"));
        break;
    }
    case 174: {
        double hist[100] = {};
        double mx = 0;
        for (int f = s; f < e; ++f) {
            if (!r.voiced(f)) continue;
            const int p = r.at(f).pitOrg;
            const int d = p - noteCentI(nearestNote(p, fA4, key, tune), fA4, key, tune);
            hist[((d % 100) + 100) % 100] += r.at(f).dynOrg;
        }
        for (double h : hist) mx = std::max(mx, h);
        if (mx <= 0) return juce::String::fromUTF8("피치가 있는 구간이 없습니다.");
        int bestD = 0;
        double bestV = -1e300;
        for (int d = 0; d < 100; ++d) {
            double sum = 0;
            for (int b = 0; b < 100; ++b) sum += hist[b] / mx * std::cos(2.0 * kPi * (b - d) / 100.0);
            if (sum > bestV) { bestV = sum; bestD = d; }
        }
        if (bestD >= 50) bestD -= 100;
        auto& pi = c.proj->prjItems[c.item];
        const double newA4 = fA4 * std::pow(2.0, bestD / 1200.0);
        if (c.action == 1) {
            const double a = limitF(newA4, 220.0, 880.0);
            if (pi.baseFreq > 0) pi.baseFreq = pi.baseFreq * a / fA4;
            pi.freqA4 = a;
            break;
        }
        const int refNote = key ? (pi.keyType == 0 ? 60 + key - 1 : 69 + key - 1) : 69;
        const double disp = 440.0 * std::pow(2.0, (noteCent(refNote, fA4, key, tune) - 100.0 * refNote) / 1200.0) *
                            std::pow(2.0, bestD / 1200.0);
        c.info << (bestD >= 0 ? "+" : "") << bestD << " cent\nA4 = " << juce::String(disp, 2) << " Hz\n"
               << juce::String::fromUTF8("(적용하면 A4 = ") << juce::String(newA4, 2) << " Hz)";
        c.actions.add(juce::String::fromUTF8("아이템 설정에 적용"));
        break;
    }
    default:
        return "unknown command";
    }
    return {};
}

// ---- 기본값 채우기 ------------------------------------------------------------------------
void prepare(int id, const Context& c) {
    gUserTune = c.userTune;
    Command* cmd = find(id);
    if (!cmd || !c.proj || c.item < 0 || !c.proj->items[c.item]) return;
    const Item& it = *c.proj->items[c.item];
    const auto& pi = c.proj->prjItems[c.item];
    const int ps = it.hdr.ctrlPntPs > 0 ? it.hdr.ctrlPntPs : vslib::kFramesPerSecond;
    if (cmd->keyParam && !cmd->params.empty()) {
        // 원본: 아이템 조(v3349)가 있으면 그것, 없으면 cf0012(아이템 전체)
        double sc[12];
        cmd->params[0].value = pi.key != 0 ? pi.key : keyScores(it, 0, 0, sc);
    }
    switch (id) {
    case 277: {
        int a = it.hdr._13a, b = (uint16_t)it.hdr._13e;
        if (a == 0 && b == 0) a = -40;
        cmd->params[0].value = a;
        cmd->params[1].value = b;
        break;
    }
    case 290: {
        const int idx = targetLabel(it, (int)frameOfPrj(*c.proj, c.item, c.playSample));
        if (idx < 0) break;
        vslib::LabelData d{};
        vslib::GetLabel(it, idx, &d);
        cmd->params[0].text = formatTime((double)d.pos / ps);
        cmd->params[1].text = formatTime((double)d.length / ps);
        cmd->params[2].text = labelText(d);
        break;
    }
    case 168: {
        cmd->params[0].value = pi.key == 0 ? 0 : pi.key + (pi.keyType != 0 ? 12 : 0);
        cmd->params[1].value = limitI(pi.tune, 0, 4);
        juce::StringArray ut;
        for (int i = 0; i < 12; ++i) ut.add(juce::String((int)pi.userTune[i]));
        cmd->params[2].text = ut.joinIntoString(",");
        if (pi.baseType != 0 && pi.baseFreq > 0 && pi.baseNote >= 48 && pi.baseNote <= 83) {
            cmd->params[3].value = pi.baseNote - 48;
            cmd->params[4].value = pi.baseFreq;
        } else {
            cmd->params[3].value = 21;
            cmd->params[4].value = pi.freqA4 > 0 ? pi.freqA4 : 440.0;
        }
        cmd->params[5].text = formatTime(pi.measOffset);
        cmd->params[7].value = 0;
        const int nt = (int)it.time.size();
        cmd->params[6].value = nt >= 2 && it.time[(size_t)nt - 1].org > 0 ? it.time[(size_t)nt - 1].edt / it.time[(size_t)nt - 1].org : 1.0;
        break;
    }
    case 169:
    case 1690:
    case 170: {
        const int16_t* curve = id == 169 ? it.hdr.brightCurve : id == 1690 ? it.hdr.clearCurve : it.hdr.heqCurve;
        for (int i = 0; i < 15; ++i) cmd->params[(size_t)i].value = 0.1 * curve[i];
        cmd->params[15].value = 0;
        break;
    }
    default: break;
    }
}

// ---- 시각 문자열 [관찰] cf0112 / cf0113 ------------------------------------------------------
juce::String formatTime(double sec) {
    int ms = (int)(sec * 1000.0);
    juce::String sign;
    if (ms < 0) { sign = "-"; ms = -ms; }
    return sign + juce::String::formatted("%02d:%02d.%03d", ms / 60000, (ms % 60000) / 1000, ms % 1000);
}

double parseTime(const juce::String& text) {
    juce::String t = text.trim();
    double sign = 1.0;
    if (t.startsWithChar('-')) { sign = -1.0; t = t.substring(1); }
    juce::StringArray parts;
    parts.addTokens(t, ":", "");
    double v = 0;
    for (const auto& p : parts) v = v * 60.0 + p.trim().getDoubleValue();
    return sign * v;
}

// ---- 노트 MIDI [관찰] f0154 (가져오기) / f0155·f0158 (내보내기) --------------------------------
namespace {
struct MidiEv { double ms; int status, d1, d2; int order; };

// SMF 를 읽어 모든 트랙의 채널 이벤트를 절대 시각(ms)으로. 템포 변경 반영 (원본 f0363 과 같은 결과)
bool readSmf(const juce::MemoryBlock& mb, std::vector<MidiEv>& out, juce::String& err) {
    const auto* b = (const uint8_t*)mb.getData();
    const size_t n = mb.getSize();
    auto be32 = [&](size_t i) { return (uint32_t)b[i] << 24 | (uint32_t)b[i + 1] << 16 | (uint32_t)b[i + 2] << 8 | b[i + 3]; };
    auto be16 = [&](size_t i) { return (int)(b[i] << 8 | b[i + 1]); };
    if (n < 14 || std::memcmp(b, "MThd", 4) != 0) { err = juce::String::fromUTF8("MIDI 파일이 아닙니다."); return false; }
    const int ntrk = be16(10), div = be16(12);
    if (div & 0x8000) { err = juce::String::fromUTF8("SMPTE 시간 단위 MIDI 는 읽을 수 없습니다."); return false; }
    size_t pos = 8 + be32(4);
    struct Raw { long long tick; int status, d1, d2, order; bool tempo; int usPerQ; };
    std::vector<Raw> raw;
    int order = 0;
    for (int t = 0; t < ntrk && pos + 8 <= n; ++t) {
        const size_t len = be32(pos + 4);
        if (std::memcmp(b + pos, "MTrk", 4) != 0) { pos += 8 + len; continue; }
        size_t i = pos + 8;
        const size_t end = std::min(n, i + len);
        long long tick = 0;
        int run = 0;
        auto vlq = [&]() { uint32_t v = 0; while (i < end) { const uint8_t c = b[i++]; v = (v << 7) | (c & 0x7f); if (!(c & 0x80)) break; } return v; };
        while (i < end) {
            tick += vlq();
            if (i >= end) break;
            int st = b[i];
            if (st & 0x80) ++i; else st = run;
            if (st == 0xFF) {
                if (i >= end) break;
                const int type = b[i++];
                const uint32_t l = vlq();
                if (type == 0x51 && l == 3 && i + 3 <= end) raw.push_back({tick, 0, 0, 0, order++, true, (int)(b[i] << 16 | b[i + 1] << 8 | b[i + 2])});
                i += l;
                if (type == 0x2F) break;
                continue;
            }
            if (st == 0xF0 || st == 0xF7) { i += vlq(); continue; }
            run = st;
            const int hi = st & 0xF0;
            const int nd = (hi == 0xC0 || hi == 0xD0) ? 1 : 2;
            if (i + nd > end) break;
            const int d1 = b[i], d2 = nd == 2 ? b[i + 1] : 0;
            i += nd;
            raw.push_back({tick, st, d1, d2, order++, false, 0});
        }
        pos += 8 + len;
    }
    std::stable_sort(raw.begin(), raw.end(), [](const Raw& a, const Raw& c) { return a.tick < c.tick; });
    double ms = 0, usPerQ = 500000;
    long long last = 0;
    for (const auto& r : raw) {
        ms += (double)(r.tick - last) * usPerQ / 1000.0 / div;
        last = r.tick;
        if (r.tempo) { usPerQ = r.usPerQ; continue; }
        out.push_back({ms, r.status, r.d1, r.d2, r.order});
    }
    return true;
}
} // namespace

juce::String importNotesMidi(Context& c, const juce::MemoryBlock& smf) {
    if (!c.proj || c.item < 0 || !c.proj->items[c.item]) return juce::String::fromUTF8("아이템이 없습니다.");
    Item& it = *c.proj->items[c.item];
    const int ps = it.hdr.ctrlPntPs > 0 ? it.hdr.ctrlPntPs : vslib::kFramesPerSecond;
    std::vector<MidiEv> ev;
    juce::String err;
    if (!readSmf(smf, ev, err)) return err;
    const double total = ev.empty() ? 0.0 : ev.back().ms;
    for (int i = it.hdr.nNote - 1; i >= 0; --i) vslib::DelNoteData(it, i);
    double lastEnd = 0;
    for (size_t k = 0; k < ev.size(); ++k) {
        if ((ev[k].status & 0xF0) != 0x90 || ev[k].d2 == 0) continue;
        double st = ev[k].ms, en = total;
        const int note = ev[k].d1;
        for (size_t j = k + 1; j < ev.size(); ++j) {
            const int h = ev[j].status & 0xF0;
            if ((h == 0x90 || h == 0x80) && ev[j].d1 == note) { en = ev[j].ms; break; }
        }
        if (st < lastEnd) st = lastEnd;
        if (st < en) {
            const int f = (int)(st * ps / 1000.0), len = (int)((en - st) * ps / 1000.0);
            if (len > 0 && f + len < it.hdr.nCtrlPnt) vslib::AddNoteData(it, f, len, (int16_t)(note * 100));
            lastEnd = en;
        }
    }
    vslib::SetNotePitch(it);
    return {};
}

juce::MemoryBlock exportNotesMidi(const Context& c, int tpq, int pbs) {
    juce::MemoryBlock out;
    if (!c.proj || c.item < 0 || !c.proj->items[c.item]) return out;
    const Item& it = *c.proj->items[c.item];
    const int ps = it.hdr.ctrlPntPs > 0 ? it.hdr.ctrlPntPs : vslib::kFramesPerSecond;
    const int nf = it.hdr.nCtrlPnt;
    tpq = limitI(tpq, 48, 65535);
    pbs = limitI(pbs, 1, 24);
    std::vector<std::pair<int, uint32_t>> ev;   // (프레임, 상태|d1<<8|d2<<16)
    for (int i = 0; i < it.hdr.nNote; ++i) {
        vslib::NoteData d{};
        vslib::GetNoteData(it, i, &d);
        const int note = ((int)d.pitch + 50) / 100;
        ev.push_back({d.start, (uint32_t)((100 << 16) | (note << 8) | 0x90)});
        for (int k = 0; k < d.length; ++k) {
            const int f = d.start + k;
            int bend = 8192, expr = 100;
            if (f < nf) {
                const auto& p = it.ctrl[(size_t)f];
                if (p.fixEdit == 0) bend = limitI((p.pitEdit - note * 100) * 8192 / (pbs * 100), -8192, 8192) + 8192;
                expr = limitI((int)(std::sqrt(std::max(0.0, p.dynEdit)) * 127.0), 0, 127);
            }
            bend = std::min(bend, 16383);
            ev.push_back({f, (uint32_t)(((bend >> 7) << 16) | ((bend & 127) << 8) | 0xE0)});
            ev.push_back({f, (uint32_t)((expr << 16) | (11 << 8) | 0xB0)});
        }
        ev.push_back({d.start + d.length, (uint32_t)((note << 8) | 0x80)});
    }
    juce::MemoryOutputStream trk;
    auto ctl = [&](int cc, int val) { trk.writeByte(0); trk.writeByte((char)0xB0); trk.writeByte((char)cc); trk.writeByte((char)val); };
    trk.writeByte(0); trk.writeByte((char)0xC0); trk.writeByte(0);
    ctl(7, 127); ctl(10, 64); ctl(101, 0); ctl(100, 0); ctl(6, pbs); ctl(38, 0); ctl(101, 127); ctl(100, 127);
    const double unit = meter(*c.proj).unit;
    int prev = 0;
    for (const auto& e : ev) {
        const int t = (int)((double)e.first / ps * tpq / unit);
        const uint32_t d = (uint32_t)std::max(0, t - prev);
        prev = std::max(prev, t);
        if (d >= 2097152) trk.writeByte((char)(((d >> 21) & 0x7f) | 0x80));
        if (d >= 16384) trk.writeByte((char)(((d >> 14) & 0x7f) | 0x80));
        if (d >= 128) trk.writeByte((char)(((d >> 7) & 0x7f) | 0x80));
        trk.writeByte((char)(d & 0x7f));
        trk.writeByte((char)(e.second & 0xff));
        trk.writeByte((char)((e.second >> 8) & 0xff));
        trk.writeByte((char)((e.second >> 16) & 0xff));
    }
    trk.writeByte(0); trk.writeByte((char)0xFF); trk.writeByte(0x2F); trk.writeByte(0);
    juce::MemoryOutputStream o(out, false);
    o.write("MThd", 4); o.writeIntBigEndian(6); o.writeShortBigEndian(0); o.writeShortBigEndian(1); o.writeShortBigEndian((short)tpq);
    o.write("MTrk", 4); o.writeIntBigEndian((int)trk.getDataSize()); o.write(trk.getData(), trk.getDataSize());
    o.flush();
    return out;
}

// ---- 라벨 텍스트 파일 [관찰] f0160 / f0161: "시작초\t끝초\t이름" ------------------------------------
juce::String importLabels(Context& c, const juce::String& text) {
    if (!c.proj || c.item < 0 || !c.proj->items[c.item]) return juce::String::fromUTF8("아이템이 없습니다.");
    Item& it = *c.proj->items[c.item];
    const int ps = it.hdr.ctrlPntPs > 0 ? it.hdr.ctrlPntPs : vslib::kFramesPerSecond;
    for (int i = it.hdr.nLabel - 1; i >= 0; --i) vslib::DelLabel(it, i);
    juce::StringArray lines;
    lines.addLines(text);
    for (const auto& ln : lines) {
        if (ln.trim().isEmpty()) continue;
        juce::StringArray f;
        f.addTokens(ln, "\t", "");
        vslib::LabelData d{};
        setLabelText(d, f.size() > 2 ? f[2] : juce::String());
        vslib::AddLabel(it, (int)(f[0].getDoubleValue() * ps), (int)(f[1].getDoubleValue() * ps), d.text);
    }
    return {};
}

juce::String exportLabels(const Context& c, bool afterTiming) {
    juce::String out;
    if (!c.proj || c.item < 0 || !c.proj->items[c.item]) return out;
    const Item& it = *c.proj->items[c.item];
    const int ps = it.hdr.ctrlPntPs > 0 ? it.hdr.ctrlPntPs : vslib::kFramesPerSecond;
    const int fs = it.hdr.sampFreq > 0 ? it.hdr.sampFreq : c.proj->hdr.sampFreq;
    for (int i = 0; i < it.hdr.nLabel; ++i) {
        vslib::LabelData d{};
        vslib::GetLabel(it, i, &d);
        double a = (double)d.pos / ps, b = (double)d.length / ps;
        if (afterTiming) { a = it.orgToEdit(a * fs) / fs; b = it.orgToEdit(b * fs) / fs; }
        out << juce::String::formatted("%f\t%f\t", a, b) << labelText(d) << "\r\n";
    }
    return out;
}

// ---- 피치 CSV [관찰] f0016: 아이템마다 프레임마다 "피치(무성이면 0),다이내믹스" -------------------
juce::String exportPitchCsv(const vslib::Project& p) {
    juce::String out;
    for (int k = 0; k < p.hdr.nItem; ++k) {
        if (!p.items[k]) continue;
        for (const auto& q : p.items[k]->ctrl)
            out << (q.fixEdit == 0 ? (int)q.pitOrg : 0) << "," << juce::String(q.dynOrg, 6) << "\n";
    }
    return out;
}

double clipboardLength() {
    const auto& cb = clipboard();
    return cb.empty() ? 0.0 : cb.back().t;
}

bool clipboardValue(int mode, double relSec, double& value, bool& voiced) {
    const auto& cb = clipboard();
    if (cb.empty() || relSec < 0.0 || relSec > cb.back().t + 0.01) return false;
    size_t k = 0;
    while (k + 1 < cb.size() && cb[k].t < relSec) ++k;
    const Clip& q = cb[k];
    voiced = q.fix == 0;
    switch (mode) {
    case 0: value = q.pit; break;
    case 1: value = q.frm; break;
    case 2: value = q.vol; break;
    case 3: value = q.pan; break;
    case 4: value = q.dyn; break;
    case 6: value = q.pitOrg; break;
    case 7: value = q.bre; break;
    case 8: value = q.bri; break;
    case 9: value = q.clr; break;
    case 10: value = q.heq; break;
    case 11: value = q.fix; voiced = true; break;
    default: return false;
    }
    if (mode != 0 && mode != 1 && mode != 6) voiced = true;
    return true;
}

} // namespace editops
