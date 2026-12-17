#include "MainComponent.h"
#include "EditOps.h"

using namespace ui;

namespace {
juce::String timeText(double seconds) {
    if (seconds < 0) seconds = 0;
    const int m = (int)(seconds / 60);
    const double sec = seconds - m * 60;
    const int si = (int)sec, cs = (int)((sec - si) * 100);
    return juce::String(m).paddedLeft('0', 2) + ":" + juce::String(si).paddedLeft('0', 2) + "." +
           juce::String(cs).paddedLeft('0', 2);
}

struct ModeEntry { int mode; const char* name; };
const ModeEntry kModes[] = {
    {1, "내장 1 · 표준"}, {0, "내장 0 · 가벼움"}, {2, "내장 2 · OLA"}, {4, "내장 4 · 리듬"}, {3, "WORLD · 고품질"},
};

const char* kAudioPatterns = "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.m4a";
} // namespace

// ---- 사이드바 ----------------------------------------------------------------
class MainComponent::TrackRow : public juce::Component {
public:
    TrackRow(MainComponent& o, int i) : owner(o), index(i) {
        muteButton.setClickingTogglesState(true);
        muteButton.onClick = [this] {
            owner.s.setTrackMute(index, muteButton.getToggleState());
            muteButton.setIcon(muteButton.getToggleState() ? icon::mute() : icon::speaker());
        };
        addAndMakeVisible(muteButton);
        moreButton.onClick = [this] { owner.showTrackPanel(index, moreButton); };
        addAndMakeVisible(moreButton);
        sync();
    }
    void sync() {
        const auto& p = owner.s.project();
        const bool muted = p.tracks[p.prjItems[index].track].mute != 0;
        muteButton.setToggleState(muted, juce::dontSendNotification);
        muteButton.setIcon(muted ? icon::mute() : icon::speaker());
        repaint();
    }
    void paint(juce::Graphics& g) override {
        const bool sel = owner.s.selected == index;
        auto r = getLocalBounds().toFloat().reduced(0, 1);
        if (sel || isMouseOver(true)) {
            g.setColour(sel ? col::active : col::hover);
            g.fillRoundedRectangle(r, 10.0f);
        }
        auto a = r.reduced(10, 0);
        strokeIcon(g, icon::music(), a.removeFromLeft(18).withSizeKeepingCentre(16, 16), sel ? col::text : col::muted);
        a.removeFromLeft(8);
        a.removeFromRight(62);
        auto* it = owner.s.item(index);
        const bool muted = muteButton.getToggleState();
        g.setColour(muted ? col::faint : (sel ? col::text : col::text.withAlpha(0.85f)));
        g.setFont(font(14.0f));
        g.drawText(owner.s.itemName(index), a.removeFromTop(a.getHeight() * 0.56f), juce::Justification::bottomLeft, true);
        if (it && it->hdr.sampFreq > 0) {
            g.setColour(col::faint);
            g.setFont(font(11.5f));
            const double sec = (double)it->editSample() / it->hdr.sampFreq;
            juce::String sub = timeText(sec).dropLastCharacters(3) + T(" · ") + juce::String(it->hdr.sampFreq / 1000.0, 1) + " kHz";
            const auto& p = owner.s.project();
            if (p.tracks[p.prjItems[index].track].solo) sub = T("솔로 · ") + sub;
            if (p.prjItems[index].offset > 0) sub << T(" · +") << juce::String(p.prjItems[index].offset / p.hdr.sampFreq, 1) << "s";
            g.drawText(sub, a, juce::Justification::topLeft, true);
        }
    }
    void resized() override {
        auto r = getLocalBounds();
        muteButton.setBounds(r.removeFromRight(32).reduced(2, 10));
        moreButton.setBounds(r.removeFromRight(30).reduced(2, 10));
    }
    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    void mouseUp(const juce::MouseEvent& e) override {
        if (e.mouseWasDraggedSinceMouseDown()) return;
        owner.s.selected = index;
        owner.refresh();
        if (e.mods.isPopupMenu()) owner.showTrackPanel(index, *this);
    }

private:
    MainComponent& owner;
    int index;
    IconButton muteButton{T("음소거"), icon::speaker()};
    IconButton moreButton{T("트랙 설정 (볼륨·팬·솔로·시작 위치·삭제)"), icon::settings()};
};

// ---- 트랙 설정 (말풍선) ---------------------------------------------------------
class MainComponent::TrackPanel : public juce::Component {
public:
    TrackPanel(MainComponent& o, int i) : owner(o), index(i) {
        auto* t = owner.s.trackOf(index);
        const auto& p = owner.s.project();
        setup(volume, 0, 200, 1, t ? t->volume * 100.0 : 100.0, " %");
        setup(pan, -100, 100, 1, t ? t->pan * 100.0 : 0.0, "");
        const double maxSec = juce::jmax(60.0, (double)owner.s.totalSamples() / juce::jmax(1, p.hdr.sampFreq) + 30.0);
        setup(start, 0, maxSec, 0.01, p.prjItems[index].offset / juce::jmax(1, p.hdr.sampFreq), " s");
        volume.setDoubleClickReturnValue(true, 100.0);
        pan.setDoubleClickReturnValue(true, 0.0);
        volume.onValueChange = [this] { edit([this](vslib::Track& tr) { tr.volume = volume.getValue() / 100.0; }); };
        pan.onValueChange = [this] { edit([this](vslib::Track& tr) { tr.pan = pan.getValue() / 100.0; }); };
        start.onValueChange = [this] { owner.s.setItemOffset(index, start.getValue()); };
        solo.setButtonText(T("솔로"));
        mute.setButtonText(T("음소거"));
        solo.setToggleState(t && t->solo, juce::dontSendNotification);
        mute.setToggleState(t && t->mute, juce::dontSendNotification);
        solo.onClick = [this] { edit([this](vslib::Track& tr) { tr.solo = solo.getToggleState() ? 1 : 0; }); };
        mute.onClick = [this] { owner.s.setTrackMute(index, mute.getToggleState()); };
        removeButton.setButtonText(T("트랙 삭제"));
        setVariant(removeButton, "chip");
        removeButton.onClick = [this] {
            auto& own = owner;
            const int idx = index;
            const auto name = owner.s.itemName(index);
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss();
            juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::WarningIcon, T("트랙 삭제"),
                name + T(" 트랙을 프로젝트에서 뺍니다. 되돌릴 수 없습니다 (원본 파일은 그대로)."),
                T("삭제"), T("취소"), nullptr,
                juce::ModalCallbackFunction::create([&own, idx](int r) { if (r == 1) { own.s.removeItem(idx); own.refresh(); } }));
        };
        for (juce::Component* c : std::initializer_list<juce::Component*>{&volume, &pan, &start, &solo, &mute, &removeButton})
            addAndMakeVisible(c);
        setSize(320, 236);
    }
    void paint(juce::Graphics& g) override {
        g.setColour(col::text);
        g.setFont(font(14.5f, true));
        g.drawText(owner.s.itemName(index), getLocalBounds().reduced(14, 0).removeFromTop(34), juce::Justification::centredLeft, true);
        g.setColour(col::muted);
        g.setFont(font(12.5f));
        for (auto* sl : {&volume, &pan, &start}) {
            const char* name = sl == &volume ? "볼륨" : sl == &pan ? "팬" : "시작 위치";
            g.drawText(T(name), juce::Rectangle<int>(14, sl->getY(), 70, sl->getHeight()), juce::Justification::centredLeft, false);
        }
    }
    void resized() override {
        auto r = getLocalBounds().reduced(14, 0);
        r.removeFromTop(36);
        for (auto* sl : {&volume, &pan, &start}) sl->setBounds(r.removeFromTop(36).withTrimmedLeft(74).reduced(0, 4));
        r.removeFromTop(8);
        auto row = r.removeFromTop(30);
        solo.setBounds(row.removeFromLeft(80));
        mute.setBounds(row.removeFromLeft(90));
        removeButton.setBounds(row.removeFromRight(100));
    }

private:
    void setup(juce::Slider& sl, double lo, double hi, double step, double v, const char* suffix) {
        sl.setSliderStyle(juce::Slider::LinearHorizontal);
        sl.setTextBoxStyle(juce::Slider::TextBoxRight, false, 64, 22);
        sl.setRange(lo, hi, step);
        sl.setTextValueSuffix(suffix);
        sl.setValue(v, juce::dontSendNotification);
    }
    void edit(const std::function<void(vslib::Track&)>& fn) {
        auto* t = owner.s.trackOf(index);
        if (!t) return;
        {
            const juce::ScopedLock sl(owner.s.lock);
            fn(*t);
            owner.s.dirty = true;
        }
        owner.s.refreshAhead();
        owner.refresh();
    }
    MainComponent& owner;
    int index;
    juce::Slider volume, pan, start;
    juce::ToggleButton solo, mute;
    juce::TextButton removeButton;
};

// ---- 비브라토 크기 (말풍선) -----------------------------------------------------
class MainComponent::VibratoPanel : public juce::Component {
public:
    explicit VibratoPanel(MainComponent& o) : owner(o) {
        depth.setSliderStyle(juce::Slider::LinearHorizontal);
        depth.setTextBoxStyle(juce::Slider::TextBoxRight, true, 60, 22);
        depth.setRange(0, 250, 1);
        depth.setTextValueSuffix(" %");
        depth.setValue(100, juce::dontSendNotification);
        depth.onDragStart = [this] { owner.pitch.beginVibrato(); active = true; };
        depth.onValueChange = [this] { if (active) owner.pitch.setVibrato(depth.getValue() / 100.0); };
        depth.onDragEnd = [this] { if (active) { owner.pitch.endVibrato(); active = false; } };
        addAndMakeVisible(depth);
        for (int k = 0; k < 3; ++k) {
            static const int vals[] = {0, 50, 150};
            static const char* names[] = {"없애기", "절반", "1.5배"};
            presets[k].setButtonText(T(names[k]));
            setVariant(presets[k], "chip");
            const int v = vals[k];
            presets[k].onClick = [this, v] {
                owner.pitch.beginVibrato();
                owner.pitch.setVibrato(v / 100.0);
                owner.pitch.endVibrato();
                depth.setValue(100, juce::dontSendNotification);
            };
            addAndMakeVisible(presets[k]);
        }
        setSize(320, 132);
    }
    void paint(juce::Graphics& g) override {
        g.setColour(col::text);
        g.setFont(font(14.5f, true));
        g.drawText(T("비브라토 · 떨림 크기"), juce::Rectangle<int>(14, 4, 290, 26), juce::Justification::centredLeft, false);
        g.setColour(col::faint);
        g.setFont(font(12.0f));
        g.drawText(T("선택 영역 (없으면 전체). 끌 때마다 지금 피치 기준으로 다시 계산"),
                   juce::Rectangle<int>(14, 28, 300, 18), juce::Justification::centredLeft, true);
    }
    void resized() override {
        depth.setBounds(10, 52, 300, 30);
        for (int k = 0; k < 3; ++k) presets[k].setBounds(14 + k * 100, 92, 92, 28);
    }

private:
    MainComponent& owner;
    juce::Slider depth;
    juce::TextButton presets[3];
    bool active = false;
};

class MainComponent::Sidebar : public juce::Component {
public:
    explicit Sidebar(MainComponent& o) : owner(o) {
        newButton.label = T("새 프로젝트");
        addButton.label = T("오디오 추가");
        openButton.label = T("프로젝트 열기");
        settingsButton.label = T("오디오 설정");
        newButton.onClick = [this] { owner.s.newProject(); owner.pitch.setItem(-1); owner.refresh(); };
        addButton.onClick = [this] { owner.addAudio(); };
        openButton.onClick = [this] { owner.openProject(); };
        settingsButton.onClick = [this] { owner.showAudioSettings(); };
        for (auto* b : {&newButton, &addButton, &openButton, &settingsButton}) addAndMakeVisible(b);
        list.setViewedComponent(&listContent, false);
        list.setScrollBarsShown(true, false);
        list.setScrollBarThickness(6);
        addAndMakeVisible(list);
    }
    void sync() {
        const int n = owner.s.numItems();
        if ((int)rows.size() != n) {
            rows.clear();
            for (int i = 0; i < n; ++i) {
                rows.push_back(std::make_unique<TrackRow>(owner, i));
                listContent.addAndMakeVisible(*rows.back());
            }
            resized();
        }
        for (auto& r : rows) r->sync();
        repaint();
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(col::sidebar);
        auto top = getLocalBounds().removeFromTop(kTopH).reduced(16, 0);
        // 로고: 둥근 사각형 안 파형 두 줄
        auto logo = top.removeFromLeft(28).withSizeKeepingCentre(28, 28).toFloat();
        juce::ColourGradient grad(col::accent, logo.getX(), logo.getY(), col::accent2, logo.getRight(), logo.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(logo, 8.0f);
        juce::Path wave;
        for (int k = 0; k <= 20; ++k) {
            const float x = logo.getX() + 5 + k * (logo.getWidth() - 10) / 20.0f;
            const float y = logo.getCentreY() + std::sin(k * 0.62f) * 5.0f * std::sin(k * 3.1416f / 20.0f);
            if (k == 0) wave.startNewSubPath(x, y); else wave.lineTo(x, y);
        }
        g.setColour(col::bg);
        g.strokePath(wave, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        top.removeFromLeft(10);
        g.setColour(col::text);
        g.setFont(font(16.0f, true));
        g.drawText("VocalShifter", top, juce::Justification::centredLeft, false);
        g.setColour(col::faint);
        g.setFont(font(11.5f, true));
        g.drawText(T("트랙"), juce::Rectangle<int>(22, trackLabelY, 200, 20), juce::Justification::centredLeft, false);
        if (rows.empty()) {
            g.setColour(col::faint);
            g.setFont(font(13.0f));
            g.drawFittedText(T("아직 트랙이 없어요.\n오디오 파일을 끌어다 놓아도 됩니다."),
                             list.getBounds().reduced(14, 6).removeFromTop(44), juce::Justification::topLeft, 3);
        }
        g.setColour(col::border);
        g.drawHorizontalLine(settingsButton.getY() - 9, 14.0f, (float)getWidth() - 14.0f);
    }
    void resized() override {
        auto r = getLocalBounds().reduced(10, 0);
        r.removeFromTop(kTopH + 4);
        for (auto* b : {&newButton, &addButton, &openButton}) b->setBounds(r.removeFromTop(38));
        r.removeFromTop(18);
        trackLabelY = r.getY();
        r.removeFromTop(26);
        settingsButton.setBounds(r.removeFromBottom(54).withSizeKeepingCentre(r.getWidth(), 38));
        r.removeFromBottom(12);
        list.setBounds(r);
        const int w = r.getWidth() - 4;
        listContent.setSize(w, juce::jmax(r.getHeight(), (int)rows.size() * 50));
        for (size_t i = 0; i < rows.size(); ++i) rows[i]->setBounds(0, (int)i * 50, w, 50);
    }

private:
    MainComponent& owner;
    IconButton newButton{T("새 프로젝트"), icon::plus()};
    IconButton addButton{T("오디오 추가"), icon::upload()};
    IconButton openButton{T("프로젝트 열기"), icon::folder()};
    IconButton settingsButton{T("오디오 설정"), icon::settings()};
    juce::Viewport list;
    juce::Component listContent;
    std::vector<std::unique_ptr<TrackRow>> rows;
    int trackLabelY = 0;
};

// ---- 아래 조작 막대 ------------------------------------------------------------
class MainComponent::Composer : public juce::Component {
public:
    explicit Composer(MainComponent& o) : owner(o) {
        drawTool.label = T("그리기");
        selectTool.label = T("선택");
        drawTool.onClick = [this] { owner.pitch.setTool(PitchEditor::Tool::Draw); owner.updateToolButtons(); };
        selectTool.onClick = [this] { owner.pitch.setTool(PitchEditor::Tool::Select); owner.updateToolButtons(); };
        snapButton.setButtonText(T("음정 맞추기"));
        resetButton.setButtonText(T("원래대로"));
        setVariant(snapButton, "chip");
        setVariant(resetButton, "chip");
        snapButton.setTooltip(T("노트마다 가까운 반음으로 옮깁니다 (비브라토는 그대로). 선택 영역이 있으면 그 안에서만."));
        resetButton.setTooltip(T("편집을 지우고 원래 피치로 (선택 영역이 있으면 그 안에서만)"));
        vibratoButton.setButtonText(T("비브라토"));
        setVariant(vibratoButton, "chip");
        vibratoButton.setTooltip(T("비브라토·떨림을 줄이거나 키웁니다"));
        vibratoButton.onClick = [this] { owner.showVibratoPanel(vibratoButton); };
        snapButton.onClick = [this] { owner.pitch.snapToNotes(); };
        resetButton.onClick = [this] { owner.pitch.resetSelection(); };
        undoButton.onClick = [this] { owner.s.undo(); owner.pitch.repaint(); };
        redoButton.onClick = [this] { owner.s.redo(); owner.pitch.repaint(); };
        rewindButton.onClick = [this] { owner.s.seek(0); };
        playButton.primaryCircle = true;
        playButton.onClick = [this] { owner.s.togglePlay(); };
        for (juce::Component* c : std::initializer_list<juce::Component*>{&drawTool, &selectTool, &snapButton, &resetButton, &vibratoButton,
                                                                          &undoButton, &redoButton, &rewindButton, &playButton})
            addAndMakeVisible(c);
    }
    void sync() {
        const bool has = owner.s.item(owner.s.selected) != nullptr;
        const bool idle = owner.s.busy.isEmpty();
        for (juce::Component* c : std::initializer_list<juce::Component*>{&drawTool, &selectTool, &snapButton, &resetButton})
            c->setEnabled(has && idle);
        const bool pitchLane = owner.pitch.getParam() == PitchEditor::Param::Pitch;
        snapButton.setEnabled(has && idle && pitchLane);
        vibratoButton.setEnabled(has && idle && pitchLane);
        resetButton.setTooltip(T("편집을 지우고 원래대로 (지금 편집 대상만, 선택 영역이 있으면 그 안에서만)"));
        undoButton.setEnabled(owner.s.canUndo() && idle);
        redoButton.setEnabled(owner.s.canRedo() && idle);
        playButton.setEnabled(owner.s.totalSamples() > 0);
        rewindButton.setEnabled(owner.s.totalSamples() > 0);
        playButton.setIcon(owner.s.isPlaying() ? icon::pause() : icon::play());
        drawTool.setToggleState(owner.pitch.getTool() == PitchEditor::Tool::Draw, juce::dontSendNotification);
        selectTool.setToggleState(owner.pitch.getTool() == PitchEditor::Tool::Select, juce::dontSendNotification);
        repaint();
    }
    void paint(juce::Graphics& g) override {
        auto r = getLocalBounds().toFloat().reduced(1);
        // 그림자 + 둥근 막대
        juce::DropShadow(juce::Colours::black.withAlpha(0.55f), 24, {0, 8}).drawForRectangle(g, getLocalBounds().reduced(8));
        g.setColour(col::raised);
        g.fillRoundedRectangle(r, 24.0f);
        g.setColour(col::border);
        g.drawRoundedRectangle(r, 24.0f, 1.0f);
        g.drawVerticalLine(divider1, 16.0f, (float)getHeight() - 16.0f);
        g.drawVerticalLine(divider2, 16.0f, (float)getHeight() - 16.0f);
        // 시간 표시
        const int sr = owner.s.sampleRate();
        const double now = sr > 0 ? (double)owner.s.position() / sr : 0.0;
        const double total = sr > 0 ? (double)owner.s.totalSamples() / sr : 0.0;
        g.setFont(mono(13.5f));
        g.setColour(col::text);
        auto ta = timeBox;
        g.drawText(timeText(now), ta.removeFromTop(ta.getHeight() / 2 + 2), juce::Justification::bottomRight, false);
        g.setColour(col::faint);
        g.setFont(mono(11.5f));
        g.drawText(timeText(total), ta, juce::Justification::topRight, false);
    }
    void resized() override {
        auto r = getLocalBounds().reduced(10, 9);
        playButton.setBounds(r.removeFromRight(r.getHeight()));
        r.removeFromRight(6);
        rewindButton.setBounds(r.removeFromRight(38));
        r.removeFromRight(10);
        timeBox = r.removeFromRight(86);
        drawTool.setBounds(r.removeFromLeft(96));
        r.removeFromLeft(2);
        selectTool.setBounds(r.removeFromLeft(80));
        r.removeFromLeft(10);
        divider1 = r.getX();
        r.removeFromLeft(10);
        snapButton.setBounds(r.removeFromLeft(108).reduced(0, 4));
        r.removeFromLeft(6);
        resetButton.setBounds(r.removeFromLeft(88).reduced(0, 4));
        r.removeFromLeft(6);
        vibratoButton.setBounds(r.removeFromLeft(88).reduced(0, 4));
        r.removeFromLeft(10);
        divider2 = r.getX();
        r.removeFromLeft(8);
        undoButton.setBounds(r.removeFromLeft(38));
        redoButton.setBounds(r.removeFromLeft(38));
    }

private:
    MainComponent& owner;
    IconButton drawTool{T("그리기 (D) · 피치에서 Shift: 반음 단위"), icon::pencil()};
    IconButton selectTool{T("선택 (S) · 영역을 끌어 고르고 안쪽을 위아래로 끌면 옮김. 노트를 잡아 끌면 그 노트를, 두 번 누르면 음정 맞추기"), icon::cursor()};
    juce::TextButton snapButton, resetButton, vibratoButton;
    IconButton undoButton{T("되돌리기 (⌘Z)"), icon::undo()};
    IconButton redoButton{T("다시 하기 (⇧⌘Z)"), icon::redo()};
    IconButton rewindButton{T("처음으로"), icon::rewind()};
    IconButton playButton{T("재생 / 정지 (Space)"), icon::play()};
    juce::Rectangle<int> timeBox;
    int divider1 = 0, divider2 = 0;
};

// ---- 메인 --------------------------------------------------------------------
MainComponent::MainComponent(bool withAudio) {
    setLookAndFeel(&laf);
    juce::LookAndFeel::setDefaultLookAndFeel(&laf);
    sidebar = std::make_unique<Sidebar>(*this);
    composer = std::make_unique<Composer>(*this);
    addAndMakeVisible(*sidebar);
    addChildComponent(pitch);
    addAndMakeVisible(*composer);
    addAndMakeVisible(sidebarToggle);
    sidebarToggle.onClick = [this] { sidebarOpen = !sidebarOpen; resized(); repaint(); };

    for (const auto& m : kModes) synthBox.addItem(T(m.name), m.mode + 1);
    synthBox.setTooltip(T("이 트랙의 합성 방식"));
    synthBox.onChange = [this] {
        const int mode = synthBox.getSelectedId() - 1;
        auto* it = s.item(s.selected);
        if (mode < 0 || !it || it->hdr.synthMode == mode) return;
        s.setSynthMode(s.selected, mode, [this](juce::String e) { if (e.isNotEmpty()) showError(e); });
    };
    addAndMakeVisible(synthBox);

    for (int k = 0; k < (int)PitchEditor::Param::Count; ++k)
        paramBox.addItem(juce::String(k + 1) + "  " + T(PitchEditor::info((PitchEditor::Param)k).name), k + 1);
    paramBox.setTooltip(T("편집 대상 (숫자 1~9, 0 = 타이밍)"));
    paramBox.onChange = [this] {
        const int id = paramBox.getSelectedId();
        if (id > 0) pitch.setParam((PitchEditor::Param)(id - 1));
        composer->sync();
        pitch.grabKeyboardFocus();
    };
    addAndMakeVisible(paramBox);

    tempoSlider.setSliderStyle(juce::Slider::LinearBar);
    tempoSlider.setRange(40, 300, 1);
    tempoSlider.setTextValueSuffix(" BPM");
    tempoSlider.setTooltip(T("템포 (끌거나 두 번 눌러 입력)"));
    tempoSlider.setColour(juce::Slider::trackColourId, col::hover);
    tempoSlider.onValueChange = [this] { s.setTempo(tempoSlider.getValue()); pitch.repaint(); };
    addAndMakeVisible(tempoSlider);
    metroButton.setButtonText(T("메트로놈"));
    setVariant(metroButton, "chip");
    metroButton.setClickingTogglesState(true);
    metroButton.setTooltip(T("재생할 때 박자 소리 + 편집 화면에 박자선 (내보내기에는 안 들어감)"));
    metroButton.onClick = [this] { s.metronome = metroButton.getToggleState(); s.refreshAhead(); pitch.repaint(); };
    addAndMakeVisible(metroButton);

    editButton.setButtonText(T("편집 ▾"));
    setVariant(editButton, "chip");
    editButton.setTooltip(T("원본 VocalShifter 편집 메뉴 (피치·포먼트·볼륨·팬·다이내믹스·타이밍·노트…). 선택 구간에 적용, 선택이 없으면 아이템 전체"));
    editButton.onClick = [this] { showEditMenu(); };
    addAndMakeVisible(editButton);
    itemButton.setButtonText(T("아이템 ▾"));
    setVariant(itemButton, "chip");
    itemButton.setTooltip(T("원본 VocalShifter 아이템·편집 메뉴: 선택·반복·복사/붙여넣기, 소절·라벨 이동, 아이템 설정·EQ, 키·음역·기준 주파수 분석, WAV 내보내기"));
    itemButton.onClick = [this] { showItemMenu(); };
    addAndMakeVisible(itemButton);

    saveButton.setButtonText(T("저장"));
    exportButton.setButtonText(T("내보내기"));
    setVariant(saveButton, "chip");
    setVariant(exportButton, "primary");
    saveButton.setTooltip(T("프로젝트 저장 (⌘S)"));
    exportButton.setTooltip(T("믹스를 WAV로 내보내기"));
    saveButton.onClick = [this] { save(false); };
    exportButton.onClick = [this] { exportMix(); };
    addAndMakeVisible(saveButton);
    addAndMakeVisible(exportButton);

    setupTimeline();
    pitch.onEdited = [this] { refresh(); };
    pitch.onLabelDoubleClick = [this](int) { runEditCommand(290); };   // 라벨 두 번 누르기 = 라벨 편집
    s.addChangeListener(this);
    if (withAudio) {
        s.attachAudio();
        loadSettings();
#if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu(this);
        macMenu = true;
#endif
    }
    if (!macMenu) {
        menuButton.setButtonText(T("메뉴 ▾"));
        setVariant(menuButton, "chip");
        menuButton.setTooltip(T("원본 주 창 메뉴: 파일·편집·보기·재생·프로젝트·트랙·아이템·옵션·도움말"));
        menuButton.onClick = [this] { showMenuPopup(); };
        addAndMakeVisible(menuButton);
    }
    setWantsKeyboardFocus(true);
    setSize(1280, 820);
    refresh();
    startTimerHz(30);
}

MainComponent::~MainComponent() {
    stopTimer();
#if JUCE_MAC
    if (macMenu) juce::MenuBarModel::setMacMainMenu(nullptr);
#endif
    saveSettings();
    s.removeChangeListener(this);
    s.pause();
    juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
    setLookAndFeel(nullptr);
}

void MainComponent::refresh() {
    syncTabs();
    pitch.setItem(s.selected);
    const bool wasVisible = pitch.isVisible(), tlWas = timeline.isVisible();
    pitch.setVisible(s.item(s.selected) != nullptr);
    timeline.setVisible(s.numItems() > 0 && showTimeline);
    tabBar.setVisible(s.numItems() > 0 && !tabIds.empty());
    if (wasVisible != pitch.isVisible() || tlWas != timeline.isVisible()) resized();
    timeline.repaint();
    tabBar.repaint();
    if (auto* it = s.item(s.selected)) synthBox.setSelectedId(it->hdr.synthMode + 1, juce::dontSendNotification);
    synthBox.setVisible(s.item(s.selected) != nullptr);
    paramBox.setVisible(s.item(s.selected) != nullptr);
    editButton.setVisible(s.item(s.selected) != nullptr);
    itemButton.setVisible(s.item(s.selected) != nullptr);
    paramBox.setSelectedId((int)pitch.getParam() + 1, juce::dontSendNotification);
    tempoSlider.setVisible(s.numItems() > 0);
    metroButton.setVisible(s.numItems() > 0);
    tempoSlider.setValue(s.tempo() > 0 ? s.tempo() : 120.0, juce::dontSendNotification);
    metroButton.setToggleState(s.metronome, juce::dontSendNotification);
    saveButton.setEnabled(s.numItems() > 0 && s.busy.isEmpty());
    exportButton.setEnabled(s.numItems() > 0 && s.busy.isEmpty());
    sidebar->sync();
    composer->sync();
    repaint();
}

void MainComponent::updateToolButtons() { composer->sync(); }

void MainComponent::changeListenerCallback(juce::ChangeBroadcaster*) {
    if (s.projectFile != lastProjectFile) {   // 열거나 저장한 프로젝트는 최근 파일로
        lastProjectFile = s.projectFile;
        if (lastProjectFile.existsAsFile()) { recent.addFile(lastProjectFile); saveSettings(); }
    }
    refresh();
}

void MainComponent::timerCallback() {
    if (s.busy.isNotEmpty()) { spin += 0.18f; repaint(composerArea().withY(kTopH).withHeight(60)); }
    if (toast.isNotEmpty() && juce::Time::getMillisecondCounter() > toastUntil) { toast.clear(); repaint(); }
    static bool wasPlaying = false;
    if (s.isPlaying() || wasPlaying) composer->sync();
    wasPlaying = s.isPlaying();
    composer->repaint();
}

juce::Rectangle<int> MainComponent::contentArea() const {
    auto r = getLocalBounds();
    if (sidebarOpen) r.removeFromLeft(kSidebarW);
    return r;
}

juce::Rectangle<int> MainComponent::composerArea() const {
    auto c = contentArea();
    const int w = juce::jmin(860, c.getWidth() - 48);
    return {c.getCentreX() - w / 2, c.getBottom() - 92, w, 64};
}

std::vector<juce::Rectangle<int>> MainComponent::suggestionCards() const {
    auto c = contentArea();
    const int w = juce::jmin(780, c.getWidth() - 80), cardW = (w - 24) / 3;
    const int y = c.getCentreY() + 10;
    std::vector<juce::Rectangle<int>> out;
    for (int k = 0; k < 3; ++k) out.push_back({c.getCentreX() - w / 2 + k * (cardW + 12), y, cardW, 96});
    return out;
}

void MainComponent::paint(juce::Graphics& g) {
    g.fillAll(col::bg);
    auto c = contentArea();
    // 위 막대 제목
    auto top = c.withHeight(kTopH);
    g.setColour(col::faint);
    g.setFont(font(13.0f));
    juce::String title = s.projectFile.existsAsFile() ? s.projectFile.getFileNameWithoutExtension() : T("제목 없음");
    if (s.dirty) title << T(" · 수정됨");
    const int titleX = itemButton.isVisible() ? itemButton.getRight() + 14 : (macMenu ? sidebarToggle.getRight() : menuButton.getRight()) + 12;
    const int titleR = metroButton.isVisible() ? metroButton.getX() - 10 : saveButton.getX() - 10;
    if (titleR - titleX > 40)
        g.drawText(title, juce::Rectangle<int>(titleX, top.getY(), titleR - titleX, kTopH), juce::Justification::centredLeft, true);

    if (s.numItems() == 0) {
        // 첫 화면
        g.setColour(col::text);
        g.setFont(font(30.0f, true));
        g.drawText(T("어떤 목소리를 다듬어 볼까요?"), c.withY(c.getCentreY() - 90).withHeight(44),
                   juce::Justification::centred, false);
        g.setColour(col::muted);
        g.setFont(font(15.0f));
        g.drawText(T("보컬 파일을 끌어다 놓거나 아래에서 골라 시작하세요."), c.withY(c.getCentreY() - 42).withHeight(24),
                   juce::Justification::centred, false);
        const char* titles[] = {"오디오 추가", "프로젝트 열기", "음정 맞추기"};
        const char* subs[] = {"WAV · AIFF · FLAC · MP3를 분석해 피치를 그립니다", "VocalShifter 프로젝트(.vshp)를 엽니다",
                              "분석 뒤 노트마다 반음 격자에 맞춥니다"};
        juce::Path icons[] = {icon::upload(), icon::folder(), icon::wand()};
        const auto cards = suggestionCards();
        const auto mouse = getMouseXYRelative();
        for (int k = 0; k < 3; ++k) {
            const auto r = cards[(size_t)k].toFloat();
            const bool hot = cards[(size_t)k].contains(mouse) && isMouseOver(true);
            g.setColour(hot ? col::hover : col::raised.withAlpha(0.6f));
            g.fillRoundedRectangle(r, 16.0f);
            g.setColour(col::border);
            g.drawRoundedRectangle(r.reduced(0.5f), 16.0f, 1.0f);
            auto a = r.reduced(18, 16);
            strokeIcon(g, icons[k], a.removeFromTop(20).removeFromLeft(20), col::muted);
            a.removeFromTop(10);
            g.setColour(col::text);
            g.setFont(font(14.5f, true));
            g.drawText(T(titles[k]), a.removeFromTop(20), juce::Justification::centredLeft, true);
            g.setColour(col::faint);
            g.setFont(font(12.5f));
            g.drawFittedText(T(subs[k]), a.toNearestInt(), juce::Justification::topLeft, 2);
        }
    } else if (!pitch.isVisible()) {
        auto hint = juce::Rectangle<int>(timeline.getX(), timeline.getBottom() + 8, timeline.getWidth(), 24);
        if (!showTimeline) hint = c.withSizeKeepingCentre(c.getWidth(), 30);
        g.setColour(col::faint);
        g.setFont(font(13.0f));
        g.drawText(T("타임라인에서 아이템을 두 번 누르면 편집 탭이 열립니다"), hint, juce::Justification::centred, false);
    }
}

void MainComponent::paintOverChildren(juce::Graphics& g) {
    auto c = contentArea();
    // 편집 화면 모서리를 둥글게 (바탕색으로 덮기)
    for (auto* comp : {(juce::Component*)&pitch, (juce::Component*)&timeline}) {
        if (!comp->isVisible()) continue;
        const auto pr = comp->getBounds().toFloat();
        juce::Path mask;
        mask.addRectangle(pr.expanded(2));
        mask.setUsingNonZeroWinding(false);
        mask.addRoundedRectangle(pr, 14.0f);
        g.setColour(col::bg);
        g.fillPath(mask);
        g.setColour(col::border);
        g.drawRoundedRectangle(pr.reduced(0.5f), 14.0f, 1.0f);
    }
    // 작업 중 표시 (알약 + 도는 원호)
    if (s.busy.isNotEmpty()) {
        g.setFont(font(13.0f));
        const int w = (int)juce::GlyphArrangement::getStringWidth(font(13.0f), s.busy) + 52;
        auto pill = juce::Rectangle<float>((float)c.getCentreX() - w / 2.0f, (float)kTopH + 6, (float)w, 34);
        g.setColour(col::raised);
        g.fillRoundedRectangle(pill, 17.0f);
        g.setColour(col::border);
        g.drawRoundedRectangle(pill, 17.0f, 1.0f);
        juce::Path arc;
        const auto sp = pill.withWidth(34).reduced(10);
        arc.addCentredArc(sp.getCentreX(), sp.getCentreY(), 7, 7, spin, 0, 4.2f, true);
        g.setColour(col::accent);
        g.strokePath(arc, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(col::text);
        g.drawText(s.busy, pill.withTrimmedLeft(36).withTrimmedRight(14), juce::Justification::centredLeft, false);
    }
    // 오류 알림
    if (toast.isNotEmpty()) {
        g.setFont(font(13.5f));
        const int w = juce::jmin(c.getWidth() - 60, (int)juce::GlyphArrangement::getStringWidth(font(13.5f), toast) + 40);
        auto box = juce::Rectangle<float>((float)c.getCentreX() - w / 2.0f, (float)composerArea().getY() - 56, (float)w, 40);
        g.setColour(juce::Colour(0xff2a1615));
        g.fillRoundedRectangle(box, 12.0f);
        g.setColour(col::danger.withAlpha(0.5f));
        g.drawRoundedRectangle(box, 12.0f, 1.0f);
        g.setColour(col::danger);
        g.drawText(toast, box.reduced(16, 0), juce::Justification::centred, true);
    }
    // 파일 끌어다 놓기
    if (dragOver) {
        auto r = c.toFloat().reduced(18);
        g.setColour(col::bg.withAlpha(0.8f));
        g.fillRect(c);
        juce::Path border;
        border.addRoundedRectangle(r, 20.0f);
        juce::Path dashed;
        const float dashes[] = {8.0f, 6.0f};
        juce::PathStrokeType(1.5f).createDashedStroke(dashed, border, dashes, 2);
        g.setColour(col::accent.withAlpha(0.7f));
        g.fillPath(dashed);
        strokeIcon(g, icon::upload(), r.withSizeKeepingCentre(40, 40).translated(0, -26), col::accent, 1.8f);
        g.setColour(col::text);
        g.setFont(font(17.0f, true));
        g.drawText(T("놓으면 트랙으로 추가합니다"), r.withSizeKeepingCentre(400, 30).translated(0, 22), juce::Justification::centred, false);
    }
}

void MainComponent::resized() {
    auto r = getLocalBounds();
    sidebar->setVisible(sidebarOpen);
    if (sidebarOpen) sidebar->setBounds(r.removeFromLeft(kSidebarW));
    auto top = r.removeFromTop(kTopH).reduced(12, 10);
    sidebarToggle.setBounds(top.removeFromLeft(36));
    top.removeFromLeft(6);
    if (!macMenu) { menuButton.setBounds(top.removeFromLeft(72)); top.removeFromLeft(6); }
    synthBox.setBounds(top.removeFromLeft(168));
    top.removeFromLeft(6);
    paramBox.setBounds(top.removeFromLeft(140));
    top.removeFromLeft(6);
    editButton.setBounds(top.removeFromLeft(72));
    top.removeFromLeft(6);
    itemButton.setBounds(top.removeFromLeft(84));
    exportButton.setBounds(top.removeFromRight(100));
    top.removeFromRight(8);
    saveButton.setBounds(top.removeFromRight(66));
    top.removeFromRight(12);
    tempoSlider.setBounds(top.removeFromRight(92).reduced(0, 3));
    top.removeFromRight(6);
    metroButton.setBounds(top.removeFromRight(86));
    composer->setBounds(composerArea());
    auto area = r.withTrimmedLeft(16).withTrimmedRight(16).withTrimmedBottom(112);
    if (s.numItems() > 0 && showTimeline) {
        const bool editorOpen = s.item(s.selected) != nullptr;
        const int h = editorOpen ? juce::jlimit(90, juce::jmax(90, area.getHeight() - 200), timelineH) : area.getHeight();
        timeline.setBounds(area.removeFromTop(h));
        if (fitTimelinePending && timeline.getWidth() > 0) { fitTimelinePending = false; timeline.zoomFit(); }
        area.removeFromTop(4);
    }
    if (!tabIds.empty()) tabBar.setBounds(area.removeFromTop(30));
    pitch.setBounds(area);
    if (pitch.isVisible() && pitch.getWidth() != lastPitchW) { lastPitchW = pitch.getWidth(); pitch.fitView(); }
}

void MainComponent::mouseUp(const juce::MouseEvent& e) {
    if (s.numItems() > 0) return;
    const auto cards = suggestionCards();
    const auto p = e.getEventRelativeTo(this).getPosition();
    if (cards[0].contains(p)) addAudio();
    else if (cards[1].contains(p)) openProject();
    else if (cards[2].contains(p)) addAudio();
}

bool MainComponent::keyPressed(const juce::KeyPress& k) {
    const auto mods = k.getModifiers();
    if (runShortcut(k)) return true;
    if (!mods.isAnyModifierKeyDown() && k.getKeyCode() == juce::KeyPress::leftKey) { seekBy(-seekMs / 1000.0); return true; }
    if (!mods.isAnyModifierKeyDown() && k.getKeyCode() == juce::KeyPress::rightKey) { seekBy(seekMs / 1000.0); return true; }
    if (k.getKeyCode() == juce::KeyPress::endKey) { s.seek(s.totalSamples()); return true; }
    if (k.getKeyCode() == juce::KeyPress::spaceKey) { s.togglePlay(); return true; }
    if (k.getKeyCode() == juce::KeyPress::homeKey) { s.seek(0); return true; }
    if (mods.isCommandDown()) {
        const int c = k.getKeyCode();
        if (c == 'Z' || c == 'z') { mods.isShiftDown() ? s.redo() : s.undo(); pitch.repaint(); return true; }
        if (c == 'S' || c == 's') { save(mods.isShiftDown()); return true; }
        if (c == 'O' || c == 'o') { openProject(); return true; }
        if (c == 'I' || c == 'i') { addAudio(); return true; }
        if ((c == 'E' || c == 'e') && mods.isShiftDown()) { exportMix(); return true; }
        if (c == '[') { runAppCommand(10102); return true; }
        if (c == ']') { runAppCommand(10101); return true; }
        if (c == ',') { showPreferences(); return true; }
        // 편집 화면 복사·붙여넣기 (원본 195/196, Ctrl+C/V). 타임라인에 포커스가 있으면 타임라인이 먼저 아이템 복사로 받는다
        if ((c == 'C' || c == 'c' || c == 'V' || c == 'v') && pitch.isVisible() && s.item(s.selected)) {
            if (!pitch.hasSelection()) { showError(T("먼저 편집 화면에서 구간을 선택하세요 (선택 도구로 끌기)")); return true; }
            runEditCommand(c == 'C' || c == 'c' ? 195 : 196);
            return true;
        }
    }
    if (pitch.isVisible() && !mods.isCommandDown()) {
        const auto ch = k.getTextCharacter();
        if (ch == '+' || ch == '=') { mods.isShiftDown() && ch == '+' ? pitch.zoomPitchBy(1.4) : pitch.zoomTimeBy(1.5); return true; }
        if (ch == '-' || ch == '_') { mods.isShiftDown() ? pitch.zoomPitchBy(1.0 / 1.4) : pitch.zoomTimeBy(1.0 / 1.5); return true; }
    }
    return false;
}

// ---- 파일 ------------------------------------------------------------------
bool MainComponent::isInterestedInFileDrag(const juce::StringArray& files) {
    for (const auto& f : files) {
        const juce::File file(f);
        if (file.hasFileExtension("vshp") || file.hasFileExtension(juce::String(kAudioPatterns).replace("*.", "")))
            return true;
    }
    return false;
}

void MainComponent::filesDropped(const juce::StringArray& files, int x, int y) {
    dragOver = false;
    repaint();
    if (timeline.isVisible() && (x != 0 || y != 0)) {   // 타임라인 위에 놓으면 그 트랙·시각에
        int track = 0;
        double sample = 0.0;
        if (timeline.dropTarget(timeline.getLocalPoint(this, juce::Point<int>(x, y)), track, sample)) {
            if (track >= s.numTracks()) track = s.addTrack();
            s.addTrackTarget = track;
            s.addOffsetTarget = sample;
        }
    }
    for (const auto& f : files) {
        const juce::File file(f);
        if (file.hasFileExtension("vshp")) { s.openProjectAsync(file, [this](juce::String e) { if (e.isNotEmpty()) showError(e); }); return; }
    }
    // 오디오는 하나씩 차례로 (분석 스레드 하나)
    auto queue = std::make_shared<juce::StringArray>(files);
    auto next = std::make_shared<std::function<void()>>();
    *next = [this, queue, next] {
        if (queue->isEmpty()) return;
        const juce::File file((*queue)[0]);
        queue->remove(0);
        s.addAudioAsync(file, [this, next](juce::String e) {
            if (e.isNotEmpty()) showError(e);
            (*next)();
        });
    };
    (*next)();
}

void MainComponent::addAudio() {
    if (s.busy.isNotEmpty()) return;
    chooser = std::make_unique<juce::FileChooser>(T("오디오 추가"), juce::File(), kAudioPatterns);
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles |
                             juce::FileBrowserComponent::canSelectMultipleItems,
                         [this](const juce::FileChooser& fc) {
                             juce::StringArray paths;
                             for (const auto& f : fc.getResults()) paths.add(f.getFullPathName());
                             if (!paths.isEmpty()) filesDropped(paths, 0, 0);
                             else { s.addTrackTarget = -1; s.addOffsetTarget = 0.0; }
                         });
}

void MainComponent::openProject() {
    if (s.busy.isNotEmpty()) return;
    chooser = std::make_unique<juce::FileChooser>(T("프로젝트 열기"), juce::File(), "*.vshp");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                         [this](const juce::FileChooser& fc) {
                             const auto f = fc.getResult();
                             if (f.existsAsFile())
                                 s.openProjectAsync(f, [this](juce::String e) { if (e.isNotEmpty()) showError(e); else pitch.fitView(); });
                         });
}

void MainComponent::save(bool as) {
    if (s.numItems() == 0 || s.busy.isNotEmpty()) return;
    {   // 확장 설정: 오디오 파일 경로를 상대 경로로 저장 (원본 hdr.flags bit0)
        const juce::ScopedLock sl(s.lock);
        auto& fl = s.project().hdr.flags;
        fl = relativePaths ? (fl | 1) : (fl & ~1);
    }
    if (!as && s.projectFile != juce::File()) {
        if (auto e = s.saveProject(s.projectFile); e.isNotEmpty()) showError(e);
        return;
    }
    chooser = std::make_unique<juce::FileChooser>(T("프로젝트 저장"), juce::File(), "*.vshp");
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                         [this](const juce::FileChooser& fc) {
                             auto f = fc.getResult();
                             if (f == juce::File()) return;
                             f = f.withFileExtension("vshp");
                             if (auto e = s.saveProject(f); e.isNotEmpty()) showError(e);
                         });
}

void MainComponent::exportMix() {
    if (s.numItems() == 0 || s.busy.isNotEmpty()) return;
    chooser = std::make_unique<juce::FileChooser>(T("믹스 내보내기"), juce::File(), "*.wav");
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                         [this](const juce::FileChooser& fc) {
                             auto f = fc.getResult();
                             if (f == juce::File()) return;
                             f = f.withFileExtension("wav");
                             if (auto e = s.exportMix(f); e.isNotEmpty()) showError(e);
                             else { toast.clear(); f.revealToUser(); }
                         });
}

void MainComponent::showTrackPanel(int index, juce::Component& anchor) {
    if (!s.item(index) || s.busy.isNotEmpty()) return;
    auto panel = std::make_unique<TrackPanel>(*this, index);
    juce::CallOutBox::launchAsynchronously(std::move(panel), anchor.getScreenBounds(), nullptr);
}

void MainComponent::showVibratoPanel(juce::Component& anchor) {
    if (!s.item(s.selected) || s.busy.isNotEmpty()) return;
    juce::CallOutBox::launchAsynchronously(std::make_unique<VibratoPanel>(*this), anchor.getScreenBounds(), nullptr);
}

void MainComponent::showAudioSettings() {
    auto* sel = new juce::AudioDeviceSelectorComponent(s.devices(), 0, 0, 2, 2, false, false, true, false);
    sel->setSize(520, 380);
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(sel);
    o.dialogTitle = T("오디오 설정");
    o.dialogBackgroundColour = col::raised;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void MainComponent::showError(const juce::String& msg) {
    toast = msg;
    toastUntil = juce::Time::getMillisecondCounter() + 5000;
    repaint();
}

// ---- 원본 편집 메뉴 (EditOps) ---------------------------------------------------------
void MainComponent::showEditMenu() {
    if (!s.item(s.selected) || s.busy.isNotEmpty()) return;
    juce::PopupMenu menu;
    for (const auto& g : editops::groups()) {
        juce::PopupMenu sub;
        for (int id : g.ids) {
            if (id == 0) { sub.addSeparator(); continue; }
            if (auto* c = editops::find(id)) sub.addItem(id, c->name);
        }
        menu.addSubMenu(g.name, sub);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&editButton),
                       [this](int id) { if (id > 0) runEditCommand(id); });
}

namespace {
juce::String fmtDb(double ratio) {
    return ratio > 0.0 ? juce::String(20.0 * std::log10(ratio), 1) : juce::String("-100.0");
}
}

editops::Context MainComponent::makeEditContext() {
    editops::Context c;
    c.proj = &s.project();
    c.item = s.selected;
    int a = 0, b = 0;
    pitch.getSelection(a, b);
    c.s = a;
    c.n = juce::jmax(0, b - a);
    c.hasSel = pitch.hasSelection();
    c.playSample = (double)s.position();
    c.clearPit = clearPit;
    pitch.clearPit = clearPit;
    if (s.item(s.selected)) {
        const auto& pi = s.project().prjItems[s.selected];
        c.key = juce::jlimit(0, 12, (int)pi.key);
        c.tune = juce::jlimit(0, 4, (int)pi.tune);
        c.userTune = pi.userTune;
    }
    using P = PitchEditor::Param;
    switch (pitch.getParam()) {
    case P::Pitch: c.mode = 0; break;
    case P::Formant: c.mode = 1; break;
    case P::Volume: c.mode = 2; break;
    case P::Pan: c.mode = 3; break;
    case P::Dynamics: c.mode = 4; break;
    case P::Breath: c.mode = 7; break;
    case P::Bright: c.mode = 8; break;
    case P::Clear: c.mode = 9; break;
    case P::Voicing: c.mode = 11; break;
    case P::Timing: c.mode = 5; break;
    case P::OrgPitch: c.mode = 6; break;
    case P::Heq: c.mode = 10; break;
    default: c.mode = 0; break;
    }
    return c;
}

void MainComponent::showItemMenu() {
    if (!s.item(s.selected) || s.busy.isNotEmpty()) return;
    juce::PopupMenu menu;
    for (const auto& g : editops::itemGroups()) {
        juce::PopupMenu sub;
        for (int id : g.ids) {
            if (id == 0) { sub.addSeparator(); continue; }
            if (auto* c = editops::find(id)) sub.addItem(id, c->name);
        }
        menu.addSubMenu(g.name, sub);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&itemButton),
                       [this](int id) { if (id > 0) runEditCommand(id); });
}

// 명령이 돌려준 선택·재생 위치·반복 구간을 화면에 반영
void MainComponent::applyCommandResult(int, editops::Context& c) {
    if (c.selA >= 0) {
        if (c.selB > c.selA) pitch.setSelection(c.selA, c.selB);
        else pitch.clearSelection();
    }
    if (c.loopClear) s.clearLoop();
    if (c.loopA >= 0 && c.loopB > c.loopA) s.setLoop((juce::int64)c.loopA, (juce::int64)c.loopB);
    if (c.seekSample >= 0) s.seek((juce::int64)c.seekSample);
    if (c.startPlay) s.play();
}

void MainComponent::showCommandResult(int id, const editops::Context& c) {
    auto* cmd = editops::find(id);
    if (!cmd) return;
    editDialog = std::make_unique<juce::AlertWindow>(cmd->name, c.info, juce::MessageBoxIconType::NoIcon, this);
    for (int i = 0; i < c.actions.size(); ++i) editDialog->addButton(c.actions[i], i + 1);
    editDialog->addButton(T("닫기"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
    editDialog->enterModalState(true, juce::ModalCallbackFunction::create([this, id](int result) {
        editDialog.reset();
        if (result <= 0 || !s.item(s.selected)) return;
        auto c = makeEditContext();
        c.action = result;
        juce::String err;
        {
            const juce::ScopedLock sl(s.lock);
            err = editops::run(id, c, {});
        }
        if (err.isNotEmpty()) showError(err);
        applyCommandResult(id, c);
        s.markEdited();
        pitch.refreshView();
        refresh();
    }), false);
}

void MainComponent::runEditCommand(int id) {
    auto* cmd = editops::find(id);
    if (!cmd || !s.item(s.selected)) return;
    if (cmd->file) { runFileCommand(id); return; }

    auto apply = [this, id](std::vector<double> values) {
        auto* cmd = editops::find(id);
        auto c = makeEditContext();
        juce::String err;
        if (cmd->edits) s.pushUndo(s.selected);
        {
            const juce::ScopedLock sl(s.lock);
            err = editops::run(id, c, values);
        }
        if (err.isNotEmpty()) { showError(err); if (!cmd->edits) return; }
        applyCommandResult(id, c);
        if (cmd->edits) s.markEdited();
        pitch.refreshView();
        refresh();
        if (cmd->result && err.isEmpty()) showCommandResult(id, c);
    };

    auto c0 = makeEditContext();
    editops::prepare(id, c0);
    if (cmd->title.isEmpty() || cmd->params.empty()) { apply({}); return; }

    // 원본 f0074 매개변수 창
    editDialog = std::make_unique<juce::AlertWindow>(cmd->title, juce::String(), juce::MessageBoxIconType::NoIcon, this);
    for (size_t i = 0; i < cmd->params.size(); ++i) {
        const auto& p = cmd->params[i];
        const juce::String name = "p" + juce::String((int)i);
        const juce::String label = p.label + (p.unit.isNotEmpty() ? " (" + p.unit + ")" : juce::String());
        switch (p.type) {
        case editops::Type::Combo:
            editDialog->addComboBox(name, p.choices, label);
            editDialog->getComboBoxComponent(name)->setSelectedItemIndex((int)p.value, juce::dontSendNotification);
            break;
        case editops::Type::Item: {
            juce::StringArray items;
            for (int k = 0; k < s.numItems(); ++k) items.add(k == s.selected ? juce::String("---") : s.itemName(k));
            editDialog->addComboBox(name, items, label);
            int def = (int)p.value;
            if (def < 0 || def >= s.numItems() || def == s.selected) def = s.numItems() > 1 ? (s.selected == 0 ? 1 : 0) : s.selected;
            editDialog->getComboBoxComponent(name)->setSelectedItemIndex(def, juce::dontSendNotification);
            break;
        }
        case editops::Type::Ratio:
            editDialog->addTextEditor(name, fmtDb(p.value), label);
            break;
        case editops::Type::Float:
            editDialog->addTextEditor(name, juce::String(p.value, 2), label);
            break;
        case editops::Type::Pitch:
            editDialog->addTextEditor(name, juce::String((int)p.value), p.label + T(" (cent, 6000 = C4, 6900 = A4)"));
            break;
        case editops::Type::Time:
            editDialog->addTextEditor(name, p.text.isNotEmpty() ? p.text : editops::formatTime(0), p.label + T(" (분:초.밀리초)"));
            break;
        case editops::Type::Text:
            editDialog->addTextEditor(name, p.text, label);
            break;
        case editops::Type::Int:
            editDialog->addTextEditor(name, juce::String((int)p.value), label);
            break;
        }
    }
    editDialog->addButton(T("확인"), 1, juce::KeyPress(juce::KeyPress::returnKey));
    editDialog->addButton(T("취소"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
    editDialog->enterModalState(true, juce::ModalCallbackFunction::create([this, cmd, apply](int result) {
        if (result != 1 || !editDialog) { editDialog.reset(); return; }
        std::vector<double> values;
        for (size_t i = 0; i < cmd->params.size(); ++i) {
            auto& p = cmd->params[i];
            const juce::String name = "p" + juce::String((int)i);
            double v = p.value;
            if (p.type == editops::Type::Combo || p.type == editops::Type::Item) {
                if (auto* cb = editDialog->getComboBoxComponent(name)) v = cb->getSelectedItemIndex();
            } else {
                const auto txt = editDialog->getTextEditorContents(name).trim();
                if (p.type == editops::Type::Ratio) v = std::pow(10.0, txt.getDoubleValue() / 20.0);
                else if (p.type == editops::Type::Float) v = txt.getDoubleValue();
                else if (p.type == editops::Type::Time) { p.text = txt; v = editops::parseTime(txt); }
                else if (p.type == editops::Type::Text) p.text = editDialog->getTextEditorContents(name);
                else v = (double)txt.getIntValue();
            }
            values.push_back(v);
        }
        editDialog.reset();
        apply(std::move(values));
    }), false);
}

// ---- 파일을 고르는 명령 (원본 f0154/f0156, f0160/f0161, f0164/f0166, f0016) ---------------------
void MainComponent::runFileCommand(int id) {
    const bool save = id != 178 && id != 182;
    juce::String pattern = "*.mid;*.midi";
    juce::String title = T("노트 MIDI 파일");
    if (id == 182 || id == 183) { pattern = "*.txt"; title = T("라벨 텍스트 파일"); }
    if (id == 184 || id == 186) { pattern = "*.wav"; title = T("WAV 파일"); }
    if (id == 176) { pattern = "*.csv"; title = T("피치 CSV 파일"); }
    juce::File start = s.projectFile.existsAsFile() ? s.projectFile.getParentDirectory()
                                                    : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    if (save) {
        const juce::String ext = pattern.fromFirstOccurrenceOf("*", false, false).upToFirstOccurrenceOf(";", false, false);
        start = start.getChildFile(s.itemName(s.selected).upToLastOccurrenceOf(".", false, false) + ext);
    }

    auto afterLabelChoice = [this, id](const juce::File& f, int afterTiming, int tpq, int pbs) {
        juce::String err;
        auto c = makeEditContext();
        switch (id) {
        case 178: {
            juce::MemoryBlock mb;
            if (!f.loadFileAsData(mb)) { err = T("파일을 읽을 수 없습니다."); break; }
            s.pushUndo(s.selected);
            const juce::ScopedLock sl(s.lock);
            err = editops::importNotesMidi(c, mb);
            break;
        }
        case 179: {
            juce::MemoryBlock mb;
            {
                const juce::ScopedLock sl(s.lock);
                mb = editops::exportNotesMidi(c, tpq, pbs);
            }
            if (!f.replaceWithData(mb.getData(), mb.getSize())) err = T("파일을 쓸 수 없습니다.");
            break;
        }
        case 182: {
            s.pushUndo(s.selected);
            const juce::ScopedLock sl(s.lock);
            err = editops::importLabels(c, f.loadFileAsString());
            break;
        }
        case 183: {
            juce::String txt;
            {
                const juce::ScopedLock sl(s.lock);
                txt = editops::exportLabels(c, afterTiming != 0);
            }
            if (!f.replaceWithText(txt)) err = T("파일을 쓸 수 없습니다.");
            break;
        }
        case 176: {
            juce::String txt;
            {
                const juce::ScopedLock sl(s.lock);
                txt = editops::exportPitchCsv(s.project());
            }
            if (!f.replaceWithText(txt)) err = T("파일을 쓸 수 없습니다.");
            break;
        }
        case 184:
            err = s.exportItem(s.selected, f);
            break;
        case 186: {
            auto* it = s.item(s.selected);
            const int ps = it->hdr.ctrlPntPs > 0 ? it->hdr.ctrlPntPs : vslib::kFramesPerSecond;
            const int fs = it->hdr.sampFreq;
            int a = 0, b = 0;
            pitch.getSelection(a, b);
            const int sa = (int)((double)a / ps * fs), sb = (int)((double)b / ps * fs);
            if (!pitch.hasSelection() || sa >= sb) { err = T("먼저 구간을 선택하세요."); break; }
            err = s.exportItem(s.selected, f, sa, sb);
            break;
        }
        default: break;
        }
        if (err.isNotEmpty()) showError(err);
        else if (id == 178 || id == 182) showError(id == 178 ? T("노트를 가져왔습니다.") : T("라벨을 가져왔습니다."));
        else showError(T("저장했습니다: ") + f.getFileName());
        if (id == 178 || id == 182) s.markEdited();
        pitch.refreshView();
        refresh();
    };

    chooser = std::make_unique<juce::FileChooser>(title, start, pattern);
    const int flags = save ? (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting)
                           : juce::FileBrowserComponent::openMode;
    chooser->launchAsync(flags | juce::FileBrowserComponent::canSelectFiles, [this, id, save, pattern, afterLabelChoice](const juce::FileChooser& fc) {
        juce::File f = fc.getResult();
        if (f == juce::File()) return;
        if (save) {
            const juce::String ext = pattern.fromFirstOccurrenceOf("*", false, false).upToFirstOccurrenceOf(";", false, false);
            if (!f.hasFileExtension(ext)) f = f.withFileExtension(ext);
        }
        if (id == 179 || id == 183) {
            // 원본 내보내기 창: MIDI 는 분해능·벤드 범위, 라벨은 시각 기준
            editDialog = std::make_unique<juce::AlertWindow>(id == 179 ? T("노트 내보내기") : T("라벨 내보내기"), f.getFileName(),
                                                             juce::MessageBoxIconType::NoIcon, this);
            if (id == 179) {
                editDialog->addTextEditor("tpq", "480", "Ticks Per Quarter Note (48~65535)");
                editDialog->addTextEditor("pbs", "12", "Pitch bend sensitivity (1~24)");
            } else {
                editDialog->addComboBox("when", {T("타이밍 편집 전"), T("타이밍 편집 후")}, T("라벨 시각"));
                editDialog->getComboBoxComponent("when")->setSelectedItemIndex(0, juce::dontSendNotification);
            }
            editDialog->addButton(T("확인"), 1, juce::KeyPress(juce::KeyPress::returnKey));
            editDialog->addButton(T("취소"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
            editDialog->enterModalState(true, juce::ModalCallbackFunction::create([this, id, f, afterLabelChoice](int r) {
                if (r != 1 || !editDialog) { editDialog.reset(); return; }
                int tpq = 480, pbs = 12, when = 0;
                if (id == 179) {
                    tpq = juce::jlimit(48, 65535, editDialog->getTextEditorContents("tpq").getIntValue());
                    pbs = juce::jlimit(1, 24, editDialog->getTextEditorContents("pbs").getIntValue());
                } else if (auto* cb = editDialog->getComboBoxComponent("when")) {
                    when = cb->getSelectedItemIndex();
                }
                editDialog.reset();
                afterLabelChoice(f, when, tpq, pbs);
            }), false);
            return;
        }
        afterLabelChoice(f, 0, 480, 12);
    });
}
