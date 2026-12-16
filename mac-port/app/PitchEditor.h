#pragma once
// 피치 편집 화면: 피아노 롤 바탕 위에 원래 피치(회색)와 편집한 피치(강조색), 노트, 파형을 그린다.
// 가로축은 원음 프레임(5 ms), 세로축은 cent (6900 = A4).
#include <juce_gui_extra/juce_gui_extra.h>
#include "Session.h"

class PitchEditor : public juce::Component, private juce::Timer {
public:
    enum class Tool { Draw, Select };

    explicit PitchEditor(Session&);
    ~PitchEditor() override;

    void setItem(int index);
    void fitView();
    void setTool(Tool t) { tool = t; updateCursor(); }
    Tool getTool() const { return tool; }

    bool hasSelection() const { return selEnd > selStart; }
    void transposeSelection(int cents);
    void resetSelection();     // 원래 피치로
    void snapToNotes();        // 노트마다 반음 격자에 맞춤 (비브라토 유지)
    void clearSelection() { selStart = selEnd = 0; repaint(); }
    void setSelection(int a, int b) { selStart = a; selEnd = b; repaint(); }

    std::function<void()> onEdited;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify(const juce::MouseEvent&, float scale) override;
    bool keyPressed(const juce::KeyPress&) override;

private:
    void timerCallback() override;
    vslib::Item* cur() const { return s.item(item); }
    juce::Rectangle<float> plot() const;
    float xOf(double frame) const;
    double frameAt(float x) const;
    float yOf(double cent) const;
    double centAt(float y) const;
    double playFrame() const;
    void clampView();
    void zoomTime(double factor, float aroundX);
    void applyLine(int f0, double c0, int f1, double c1);
    void selectionRange(int& a, int& b) const;
    void edited();
    void updateCursor();

    void paintGrid(juce::Graphics&, juce::Rectangle<float>);
    void paintWave(juce::Graphics&, juce::Rectangle<float>);
    void paintNotes(juce::Graphics&, juce::Rectangle<float>);
    void paintCurves(juce::Graphics&, juce::Rectangle<float>);
    void paintRuler(juce::Graphics&, juce::Rectangle<float>);
    void paintKeys(juce::Graphics&, juce::Rectangle<float>);

    Session& s;
    int item = -1;
    Tool tool = Tool::Draw;
    double frameLeft = 0.0, pxPerFrame = 1.5;      // 가로
    double centTop = 8400.0, pxPerCent = 0.22;     // 세로
    int selStart = 0, selEnd = 0;

    enum class Drag { None, Draw, Select, Move, Pan, Seek } drag = Drag::None;
    int lastFrame = 0, anchorFrame = 0;
    double lastCent = 0.0, dragStartCent = 0.0;
    juce::Point<float> dragStartPos;
    double panFrame0 = 0.0, panCent0 = 0.0;
    std::vector<int16_t> moveBase;
    int lastDelta = 0;
    juce::Point<float> hover{-1, -1};
    double lastPlayFrame = -1.0;

    static constexpr float kKeysW = 46.0f, kRulerH = 26.0f, kWaveH = 70.0f;
};
