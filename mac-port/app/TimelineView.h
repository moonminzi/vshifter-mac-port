#pragma once
// 원본 주 창 (트랙 화면): 트랙마다 한 줄, 아이템을 시간 위에 블록으로 놓는다.
// 편집 도구(65)로 아이템을 끌어 옮기고(트랙 사이도), 선택 도구(66)로 시간 구간을 고른다.
// 맞춤(63)은 원본 67~85 음표 단위 (온·2·4·8·16·32·64분, 점음표, 셋잇단).
#include <juce_gui_extra/juce_gui_extra.h>
#include <set>
#include "Session.h"

class TimelineView : public juce::Component, private juce::Timer {
public:
    enum class Tool { Edit, Select };

    explicit TimelineView(Session&);
    ~TimelineView() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify(const juce::MouseEvent&, float) override;
    bool keyPressed(const juce::KeyPress&) override;

    // 원본 49~52
    void zoomBy(double factor);
    void zoomFit();
    void scrollPage(int dir);        // 원본 53/54 PgUp/PgDn
    void scrollToEdge(bool end);     // 원본 55/56 Home/End
    void zoomTracks(double factor);
    void setTool(Tool t) { tool = t; repaint(); }
    Tool getTool() const { return tool; }

    // 맞춤 단위: 0..18 = 원본 67..85
    bool snap = true;
    int snapUnit = 3;
    bool measureGrid = true, secondGrid = false;   // 61/62
    bool autoScroll = true;
    int autoScrollMode = 0;                         // 0 한 페이지씩  1 한 소절씩  2 항상 가운데
    static const char* snapName(int unit);
    double snapLength() const;                      // 샘플
    double snapSample(double sample) const;

    // 선택
    std::set<int> selectedItems, selectedTracks;
    void selectAllItems();
    void selectNone() { selectedItems.clear(); repaint(); }
    void selectAllTracks();
    std::vector<int> itemSelection() const { return {selectedItems.begin(), selectedItems.end()}; }
    std::vector<int> trackSelection() const;    // 트랙을 고르지 않았으면 선택 아이템의 트랙
    int focusTrack() const;                     // 붙여넣기·추가할 트랙
    void forgetItems() { selectedItems.clear(); }   // 아이템 번호가 바뀌었을 때
    // 파일을 끌어다 놓은 자리 → 트랙·시각 (본문 밖이면 false)
    bool dropTarget(juce::Point<int> local, int& track, double& sample) const {
        if (!body().contains(local)) return false;
        track = juce::jlimit(0, numTracksOrNew(), trackAt((float)local.y));
        sample = juce::jmax(0.0, snapSample(sampleAt((float)local.x)));
        return true;
    }

    // 동기 스크롤 (원본 162)
    void setLeftSample(double s0);
    double getLeftSample() const { return leftSample; }
    std::function<void(double)> onScrolled;

    std::function<void(int item)> onOpenItem;                      // 두 번 누르면 편집 탭으로
    std::function<void(int track, double sample)> onAddAt;         // 빈 곳을 두 번 누르면 오디오 추가
    std::function<void(juce::Point<int>, int item, int track)> onContextMenu;
    std::function<void()> onSelectionChanged;

    juce::Colour playColour{0xd9ffffff};

private:
    void timerCallback() override;
    juce::Rectangle<int> body() const;
    juce::Rectangle<int> ruler() const;
    juce::Rectangle<int> headers() const;
    float xOf(double sample) const;
    double sampleAt(float x) const;
    int trackAt(float y) const;
    float yOfTrack(int t) const;
    int itemAt(juce::Point<float> p) const;
    juce::Rectangle<float> itemRect(int i) const;
    void paintRuler(juce::Graphics&, juce::Rectangle<int>);
    void paintHeaders(juce::Graphics&, juce::Rectangle<int>);
    void paintItem(juce::Graphics&, int i, juce::Rectangle<float>);
    void clampView();
    double beatSamples() const;
    int numTracksOrNew() const { return s.numTracks(); }

    Session& s;
    Tool tool = Tool::Edit;
    double sampPerPx = 400.0;
    double leftSample = 0.0;
    int trackH = 58;
    float trackScroll = 0.0f;   // 픽셀
    static constexpr int kHeaderW = 168, kRulerH = 26;

    enum class Drag { None, Move, Band, Pan, Seek, Range };
    Drag drag = Drag::None;
    juce::Point<float> downPos, curPos;
    double downSample = 0.0, moveDelta = 0.0;
    int moveTracks = 0;
    double anchorOffset = 0.0;   // 끌기 시작한 아이템의 원래 위치 (맞춤 기준)
    double rangeA = 0.0;
    double lastScrolled = -1.0;
    double lastPlay = -1.0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TimelineView)
};

// 편집 탭 (원본 편집 창 탭, 117~121 닫기). 빈 곳을 위아래로 끌면 타임라인 높이를 바꾼다.
class EditTabBar : public juce::Component {
public:
    juce::StringArray names;
    int current = -1;
    std::function<void(int)> onSelect, onClose;
    std::function<void(int tab, juce::Point<int>)> onMenu;
    std::function<void(int dy, bool finished)> onResize;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;

private:
    std::vector<juce::Rectangle<float>> tabRects() const;
    bool resizing = false;
};
