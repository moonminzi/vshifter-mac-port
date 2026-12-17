// 원본 편집 명령 이식. 각 함수 위 주석의 번호는 원본 메뉴 ID, vNNNN 은 start.ax 전역 변수 번호.
// 원본은 HSP 정수/실수 연산을 섞어 쓴다. int() 는 0 쪽으로 자르기, limit 는 양끝 포함.
#include "EditOps.h"

#include <cmath>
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
        {juce::String::fromUTF8("노트"), {225, 226, 227, 228, 0, 232}},
    };
    return g;
}

Command* find(int id) {
    auto& t = table();
    auto i = t.find(id);
    return i == t.end() ? nullptr : &i->second;
}

bool changesTiming(int id) { return id >= 258 && id <= 269; }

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
    default:
        return "unknown command";
    }
    return {};
}

} // namespace editops
