#pragma once
// 편집 화면: 가로축은 편집 후 시각 (원본처럼 타이밍 편집을 반영). 데이터 위치는 원음 프레임(5 ms). 편집 대상(피치·유무성·포먼트·다이내믹스·볼륨·팬·숨소리·밝기·명료도)을
// 골라 같은 도구(그리기·선택)로 고친다. 피치일 때는 피아노 롤(세로 = cent, 6900 = A4)과 노트를 보여 준다.
#include <juce_gui_extra/juce_gui_extra.h>
#include "Session.h"

class PitchEditor : public juce::Component, private juce::Timer {
public:
    enum class Tool { Draw, Select, Line, Note };   // 원본 147~150 (선택·펜·직선·노트)

    // 원본 편집 창 보기 메뉴 (v3677) 와 도구 옵션
    struct View {
        bool measureGrid = true;     // 61 소절 격자 (템포 박자선)
        bool secondGrid = true;      // 62 초 격자
        bool itemTime = false;       // 158 트랙 시간 / 159 아이템 시간 (눈금자)
        bool autoScroll = true;      // 138
        bool showLabels = true;      // 163
        bool showFreq = false;       // 164 주파수 눈금
        bool logVolDyn = false;      // 165 VOL·DYN 로그 축 (dB)
        bool logWave = false;        // 166 파형 로그 축
        bool layers = false;         // 140 다른 아이템 겹쳐 보기
        bool layerNotes = true;      // 142 겹친 아이템의 노트
        bool layerOriginal = false;  // 143 겹친 아이템의 원래 피치
        bool showScale = false;      // 167 음계 표시 (아이템 키 밖의 줄을 어둡게)
        bool showSpectrum = true;    // 175 분석 결과
        bool semitoneDraw = false;   // 139 반음 단위로 그리기
        int stabilize = 0;           // 151~156 펜 안정화 0..5
        bool layerWave = false;      // 141 겹친 아이템의 파형
        bool layerLabels = false;    // 144 겹친 아이템의 라벨
        bool popup = false;          // 145 커서 위치 값 팝업
        bool showClipboard = false;  // 146 선택 구간에 클립보드 데이터
        // 원본 설정 창 [표시]·[편집]
        int scaleFormat = 0;         // 음계 표시 형식 0 A4  1 라4  2 hiA
        int pitGrid = 0;             // PIT 격자 0 0cent  1 노트 도구일 때만 ±50cent  2 ±50cent
        bool notesAllTools = true;   // 노트 도구가 아닐 때도 노트 표시
        float lineWidth = 1.9f;      // 그래프 선 굵기
        int autoScrollMode = 0;      // 0 한 페이지씩  1 한 소절씩  2 항상 가운데
        int redrawHz = 30;           // 화면 갱신 빈도
        bool tiltWheel = true;       // 가로 휠(틸트) 사용
        // 스크롤 설정 (원본 CMD_SCROLL_SETTING): [휠/틸트][가로 스크롤, 가로 확대, 세로 스크롤, 세로 확대] = 보조키 (1 Alt 2 Ctrl/⌘ 4 Shift)
        int wheelMods[2][4] = {{4, 2, 0, 1}, {0, 6, 7, 7}};
        // 그래프 색 (원본 v713: 편집 전 PIT, 편집 후 PIT, FRM, VOL, PAN, 편집 전 DYN, 편집 후 DYN, TIME, PIT 해석값, BRE, EQ1, EQ2, HEQ, 재생 위치)
        juce::Colour colours[14];
        // 확장 설정 [표시]
        bool showItemInfo = false;   // 아이템 정보를 화면 안에
        juce::Image background;      // 배경 그림
        int backgroundAlpha = 20;    // 0..100 %
        int backgroundPos = 0;       // 0 맞춤 1 왼위 2 위 3 오른위 4 오른 5 오른아래 6 아래 7 왼아래 8 왼 9 가운데
        View();
        static juce::Colour defaultColour(int i);
    };
    View view;
    enum class Param { Pitch, Voicing, Formant, Dynamics, Volume, Pan, Breath, Bright, Clear, Timing, OrgPitch, Heq, Count };
    bool clearPit = true;   // 원본 설정 clearPit: *PIT 를 고치면 편집 피치도 같이

    struct ParamInfo {
        const char* name;    // 화면 이름
        const char* hint;    // 설명 (도움말)
        double min, max, def, step, fine;
        const char* unit;
    };
    static const ParamInfo& info(Param p);

    explicit PitchEditor(Session&);
    ~PitchEditor() override;

    void setItem(int index);
    void fitView();
    void setTool(Tool t) { tool = t; updateCursor(); }
    Tool getTool() const { return tool; }
    void setParam(Param p);
    Param getParam() const { return param; }

    bool hasSelection() const { return selEnd > selStart; }
    void getSelection(int& a, int& b) const { selectionRange(a, b); }   // 선택이 없으면 아이템 전체
    void refreshView() { repaint(); }
    void zoomTimeBy(double factor);     // 129/130
    void zoomPitchBy(double factor);    // 132/133
    void oneSamplePerPixel();           // 131
    std::function<void(int labelIndex)> onLabelDoubleClick;   // 라벨을 두 번 누르면 (원본 290 라벨 편집)
    std::function<void(double frameLeftProjectSample)> onScrolled;   // 162 동기 스크롤
    void scrollToProjectSample(double sample);                         // 프로젝트 시각이 왼쪽 끝에 오도록
    void scrollPage(int dir);        // 원본 134/135 PgUp/PgDn: 한 화면씩 가로 스크롤
    void scrollToEdge(bool end);     // 원본 136/137 Home/End: 처음·끝으로 스크롤
    static juce::String noteLabel(int midi, int format);             // 음계 표시 형식
    void setRedrawRate(int hz) { view.redrawHz = hz; startTimerHz(juce::jlimit(5, 60, hz)); }
    void nudgeSelection(int direction, bool fine);   // ↑↓: 피치는 반음(fine: 10 cent), 그 밖은 step
    void transposeSelection(int cents);
    void resetSelection();     // 지금 편집 대상만 원래대로
    void snapToNotes();        // 노트마다 반음 격자에 맞춤 (비브라토 유지)
    void clearSelection() { selStart = selEnd = 0; repaint(); }
    void setSelection(int a, int b) { selStart = a; selEnd = b; repaint(); }

    // 비브라토 크기: begin으로 지금 피치를 기준으로 잡고, set(0..2)으로 몇 번이든 다시 계산, end로 확정
    void beginVibrato();
    void setVibrato(double depth);
    void endVibrato();

    std::function<void()> onEdited;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify(const juce::MouseEvent&, float scale) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    void timerCallback() override;
    vslib::Item* cur() const { return s.item(item); }
    bool isPitch() const { return param == Param::Pitch || param == Param::OrgPitch || param == Param::Timing; }   // 세로축이 cent
    double o2e(double orgFrame) const;    // 원음 프레임 → 편집 후 프레임
    double e2o(double editFrame) const;
    double editFrames() const;            // 편집 후 길이 (프레임)
    float xOfEditSample(double edt) const;
    int timeCtrlAt(float x) const;        // 원본: 타이밍 제어점에서 5 px 안 (0번 제외)
    void applyTimeDrag(float x, const juce::ModifierKeys& mods);
    mutable int segO2E = 0, segE2O = 0;
    std::vector<vslib::TimeCtrl> timeBase;
    int timeFirst = -1, timeLast = -1, timeHot = -1;
    int lastTimeDelta = 0;
    juce::Rectangle<float> plot() const;
    juce::Rectangle<float> lane() const;   // 피치가 아닌 값의 그래프 영역
    float xOf(double frame) const;
    double frameAt(float x) const;
    float yOf(double cent) const;
    double centAt(float y) const;
    float yOfValue(double v) const;
    double valueAt(float y) const;
    double playFrame() const;
    void seekToFrame(double f);
    void clampView();
    void zoomTime(double factor, float aroundX);
    double valueAtFrame(int f) const;         // 지금 편집 대상의 편집 값
    double originalAtFrame(int f) const;      // 원래 값
    void setValueAtFrame(int f, double v);
    void applyLine(int f0, double v0, int f1, double v1);
    void selectionRange(int& a, int& b) const;
    struct NoteBox { int start = 0, end = 0; double avg = 0; juce::Rectangle<float> box; };
    std::vector<NoteBox> noteBoxes() const;
    int noteAt(juce::Point<float> p) const;
    void edited();
    void updateCursor();

    void paintGrid(juce::Graphics&, juce::Rectangle<float>);
    void paintValueGrid(juce::Graphics&, juce::Rectangle<float>);
    void paintWave(juce::Graphics&, juce::Rectangle<float>);
    void paintNotes(juce::Graphics&, juce::Rectangle<float>);
    void paintCurves(juce::Graphics&, juce::Rectangle<float>, float alpha);
    void paintTiming(juce::Graphics&, juce::Rectangle<float>);
    void paintValueCurve(juce::Graphics&, juce::Rectangle<float>);
    void paintRuler(juce::Graphics&, juce::Rectangle<float>);
    void paintKeys(juce::Graphics&, juce::Rectangle<float>);
    void paintSpectrum(juce::Graphics&, juce::Rectangle<float>);
    void paintLayers(juce::Graphics&, juce::Rectangle<float>);
    void paintClipboard(juce::Graphics&, juce::Rectangle<float>);
    void paintPopup(juce::Graphics&, juce::Rectangle<float>);
    void paintBackground(juce::Graphics&, juce::Rectangle<float>);
    juce::Colour editColour() const;
    juce::Colour origColour() const;
    int editMode() const;   // EditOps Context::mode 번호
    double lastScrollReport = -1.0;
    double toNorm(double v) const;      // 편집 값 → 0..1 (아래 → 위). 로그 축이면 dB
    double fromNorm(double n) const;
    double frameToProject(int itemIdx, double frame) const;   // 원음 프레임 → 프로젝트 샘플
    double projectToFrame(int itemIdx, double sample) const;
    int labelAt(juce::Point<float> p) const;
    double stabilized(double target);
    juce::Image spectrumImage;
    juce::String spectrumKey;
    Session& s;
    int item = -1;
    Tool tool = Tool::Draw;
    Param param = Param::Pitch;
    double frameLeft = 0.0, pxPerFrame = 1.5;      // 가로 (편집 후 프레임)
    double centTop = 8400.0, pxPerCent = 0.22;     // 세로 (피치)
    int selStart = 0, selEnd = 0;

    enum class Drag { None, Draw, Select, Move, Pan, Seek, Line, Note, Time } drag = Drag::None;
    std::vector<double> lineBase;    // 직선 도구: 누른 순간의 값 (아이템 전체)
    int lineA = 0, lineLo = 0, lineHi = 0;
    double lineV0 = 0.0;
    int noteA = 0, noteB = 0;        // 노트 도구: 그리는 중인 노트
    double noteCent = 0.0;
    int lastFrame = 0, anchorFrame = 0;
    double lastValue = 0.0, dragStartValue = 0.0;
    juce::Point<float> dragStartPos;
    double panFrame0 = 0.0, panCent0 = 0.0;
    std::vector<double> moveBase;
    double lastDelta = 0.0;
    juce::Point<float> hover{-1, -1};
    double lastPlayFrame = -1.0;
    std::vector<int16_t> vibratoBase;
    int vibA = 0, vibB = 0;

    static constexpr float kKeysW = 52.0f, kRulerH = 26.0f, kWaveH = 70.0f;
};
