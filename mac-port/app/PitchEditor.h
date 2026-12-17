#pragma once
// 편집 화면: 가로축은 원음 프레임(5 ms). 편집 대상(피치·유무성·포먼트·다이내믹스·볼륨·팬·숨소리·밝기·명료도)을
// 골라 같은 도구(그리기·선택)로 고친다. 피치일 때는 피아노 롤(세로 = cent, 6900 = A4)과 노트를 보여 준다.
#include <juce_gui_extra/juce_gui_extra.h>
#include "Session.h"

class PitchEditor : public juce::Component, private juce::Timer {
public:
    enum class Tool { Draw, Select };
    enum class Param { Pitch, Voicing, Formant, Dynamics, Volume, Pan, Breath, Bright, Clear, Count };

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
    bool isPitch() const { return param == Param::Pitch; }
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
    void paintValueCurve(juce::Graphics&, juce::Rectangle<float>);
    void paintRuler(juce::Graphics&, juce::Rectangle<float>);
    void paintKeys(juce::Graphics&, juce::Rectangle<float>);

    Session& s;
    int item = -1;
    Tool tool = Tool::Draw;
    Param param = Param::Pitch;
    double frameLeft = 0.0, pxPerFrame = 1.5;      // 가로
    double centTop = 8400.0, pxPerCent = 0.22;     // 세로 (피치)
    int selStart = 0, selEnd = 0;

    enum class Drag { None, Draw, Select, Move, Pan, Seek } drag = Drag::None;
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
