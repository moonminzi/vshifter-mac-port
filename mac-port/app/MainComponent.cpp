#include "MainComponent.h"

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
        a.removeFromRight(30);
        auto* it = owner.s.item(index);
        const bool muted = muteButton.getToggleState();
        g.setColour(muted ? col::faint : (sel ? col::text : col::text.withAlpha(0.85f)));
        g.setFont(font(14.0f));
        g.drawText(owner.s.itemName(index), a.removeFromTop(a.getHeight() * 0.56f), juce::Justification::bottomLeft, true);
        if (it && it->hdr.sampFreq > 0) {
            g.setColour(col::faint);
            g.setFont(font(11.5f));
            const double sec = (double)it->editSample() / it->hdr.sampFreq;
            g.drawText(timeText(sec).dropLastCharacters(3) + T(" · ") + juce::String(it->hdr.sampFreq / 1000.0, 1) + " kHz",
                       a, juce::Justification::topLeft, true);
        }
    }
    void resized() override { muteButton.setBounds(getLocalBounds().removeFromRight(36).reduced(4, 10)); }
    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    void mouseUp(const juce::MouseEvent& e) override {
        if (e.mouseWasDraggedSinceMouseDown()) return;
        owner.s.selected = index;
        owner.refresh();
    }

private:
    MainComponent& owner;
    int index;
    IconButton muteButton{T("음소거"), icon::speaker()};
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
        snapButton.onClick = [this] { owner.pitch.snapToNotes(); };
        resetButton.onClick = [this] { owner.pitch.resetSelection(); };
        undoButton.onClick = [this] { owner.s.undo(); owner.pitch.repaint(); };
        redoButton.onClick = [this] { owner.s.redo(); owner.pitch.repaint(); };
        rewindButton.onClick = [this] { owner.s.seek(0); };
        playButton.primaryCircle = true;
        playButton.onClick = [this] { owner.s.togglePlay(); };
        for (juce::Component* c : std::initializer_list<juce::Component*>{&drawTool, &selectTool, &snapButton, &resetButton,
                                                                          &undoButton, &redoButton, &rewindButton, &playButton})
            addAndMakeVisible(c);
    }
    void sync() {
        const bool has = owner.s.item(owner.s.selected) != nullptr;
        const bool idle = owner.s.busy.isEmpty();
        for (juce::Component* c : std::initializer_list<juce::Component*>{&drawTool, &selectTool, &snapButton, &resetButton})
            c->setEnabled(has && idle);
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
        r.removeFromLeft(10);
        divider2 = r.getX();
        r.removeFromLeft(8);
        undoButton.setBounds(r.removeFromLeft(38));
        redoButton.setBounds(r.removeFromLeft(38));
    }

private:
    MainComponent& owner;
    IconButton drawTool{T("그리기 (D) · Shift: 반음 단위"), icon::pencil()};
    IconButton selectTool{T("선택 (S) · 영역을 끌어 고르고, 안쪽을 위아래로 끌면 옮김"), icon::cursor()};
    juce::TextButton snapButton, resetButton;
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

    pitch.onEdited = [this] { refresh(); };
    s.addChangeListener(this);
    if (withAudio) s.attachAudio();
    setWantsKeyboardFocus(true);
    setSize(1280, 820);
    refresh();
    startTimerHz(30);
}

MainComponent::~MainComponent() {
    stopTimer();
    s.removeChangeListener(this);
    s.pause();
    juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
    setLookAndFeel(nullptr);
}

void MainComponent::refresh() {
    const bool has = s.item(s.selected) != nullptr;
    if (!has && s.numItems() > 0) s.selected = 0;
    pitch.setItem(s.selected);
    pitch.setVisible(s.item(s.selected) != nullptr);
    if (auto* it = s.item(s.selected)) synthBox.setSelectedId(it->hdr.synthMode + 1, juce::dontSendNotification);
    synthBox.setVisible(s.item(s.selected) != nullptr);
    saveButton.setEnabled(s.numItems() > 0 && s.busy.isEmpty());
    exportButton.setEnabled(s.numItems() > 0 && s.busy.isEmpty());
    sidebar->sync();
    composer->sync();
    repaint();
}

void MainComponent::updateToolButtons() { composer->sync(); }

void MainComponent::changeListenerCallback(juce::ChangeBroadcaster*) { refresh(); }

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
    const int titleX = synthBox.isVisible() ? synthBox.getRight() + 14 : sidebarToggle.getRight() + 12;
    g.drawText(title, juce::Rectangle<int>(titleX, top.getY(), 320, kTopH), juce::Justification::centredLeft, true);

    if (s.item(s.selected) == nullptr) {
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
    } else {
        // 편집 화면 둘레
        const auto pr = pitch.getBounds().toFloat().expanded(0.5f);
        g.setColour(col::border);
        g.drawRoundedRectangle(pr, 14.0f, 1.0f);
    }
}

void MainComponent::paintOverChildren(juce::Graphics& g) {
    auto c = contentArea();
    // 편집 화면 모서리를 둥글게 (바탕색으로 덮기)
    if (pitch.isVisible()) {
        const auto pr = pitch.getBounds().toFloat();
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
    synthBox.setBounds(top.removeFromLeft(190));
    exportButton.setBounds(top.removeFromRight(104));
    top.removeFromRight(8);
    saveButton.setBounds(top.removeFromRight(72));
    composer->setBounds(composerArea());
    pitch.setBounds(r.withTrimmedLeft(16).withTrimmedRight(16).withTrimmedBottom(112));
    if (pitch.isVisible()) pitch.fitView();
}

void MainComponent::mouseUp(const juce::MouseEvent& e) {
    if (s.item(s.selected) != nullptr) return;
    const auto cards = suggestionCards();
    const auto p = e.getEventRelativeTo(this).getPosition();
    if (cards[0].contains(p)) addAudio();
    else if (cards[1].contains(p)) openProject();
    else if (cards[2].contains(p)) addAudio();
}

bool MainComponent::keyPressed(const juce::KeyPress& k) {
    const auto mods = k.getModifiers();
    if (k.getKeyCode() == juce::KeyPress::spaceKey) { s.togglePlay(); return true; }
    if (k.getKeyCode() == juce::KeyPress::homeKey) { s.seek(0); return true; }
    if (mods.isCommandDown()) {
        const int c = k.getKeyCode();
        if (c == 'Z' || c == 'z') { mods.isShiftDown() ? s.redo() : s.undo(); pitch.repaint(); return true; }
        if (c == 'S' || c == 's') { save(mods.isShiftDown()); return true; }
        if (c == 'O' || c == 'o') { openProject(); return true; }
        if (c == 'I' || c == 'i') { addAudio(); return true; }
        if (c == 'E' || c == 'e') { exportMix(); return true; }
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

void MainComponent::filesDropped(const juce::StringArray& files, int, int) {
    dragOver = false;
    repaint();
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
