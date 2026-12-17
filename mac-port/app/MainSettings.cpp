// 원본 옵션 메뉴의 설정 창들 (start.txt 27 환경 설정, 28 확장 설정, 30 색 설정, 31 단축키 설정, 32 스크롤 설정, 33 볼륨 조절).
// 29 엔진 설정은 윈도 전용 외부 DLL 을 부르는 기능이라 옮기지 않았다.
#include "MainComponent.h"
#include <cstring>
#include <set>

using namespace ui;

namespace {
const char* kColourNames[14] = {"편집 전 PIT", "편집 후 PIT", "FRM (포먼트)", "VOL (볼륨)", "PAN (팬)", "편집 전 DYN", "편집 후 DYN",
                                "TIME (타이밍)", "PIT 분석값", "BRE (숨소리)", "EQ1 (밝기)", "EQ2 (명료도)", "HEQ", "재생 위치"};

void launch(juce::Component* content, const juce::String& title, juce::Component* parent) {
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(content);
    o.dialogTitle = title;
    o.dialogBackgroundColour = col::raised;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.componentToCentreAround = parent;
    o.launchAsync();
}

void closeDialog(juce::Component* c) {
    if (auto* dw = c->findParentComponentOfClass<juce::DialogWindow>()) dw->exitModalState(0);
}

// 확인·취소 (·초기화) 단추가 아래에 있는 창 바탕
class DialogBase : public juce::Component {
public:
    std::function<void()> onOk, onReset;
    explicit DialogBase(bool withReset) {
        ok.setButtonText(T("확인"));
        cancel.setButtonText(T("취소"));
        reset.setButtonText(T("초기화"));
        ok.onClick = [this] { if (onOk) onOk(); closeDialog(this); };
        cancel.onClick = [this] { closeDialog(this); };
        reset.onClick = [this] { if (onReset) onReset(); };
        addAndMakeVisible(ok);
        addAndMakeVisible(cancel);
        if (withReset) addAndMakeVisible(reset);
    }
    juce::Rectangle<int> layoutButtons() {
        auto r = getLocalBounds().reduced(14);
        auto b = r.removeFromBottom(30);
        cancel.setBounds(b.removeFromRight(84));
        b.removeFromRight(8);
        ok.setBounds(b.removeFromRight(84));
        if (reset.isVisible()) reset.setBounds(b.removeFromLeft(84));
        r.removeFromBottom(10);
        return r;
    }
    juce::TextButton ok, cancel, reset;
};

// ---- 색 설정 (원본 30) ----
class ColourDialog : public DialogBase, private juce::ChangeListener {
public:
    juce::Colour colours[14];
    explicit ColourDialog(const juce::Colour* init) : DialogBase(true) {
        for (int i = 0; i < 14; ++i) {
            colours[i] = init[i];
            auto* b = swatches.add(new juce::TextButton());
            b->onClick = [this, i] { pick(i); };
            addAndMakeVisible(b);
            auto* l = labels.add(new juce::Label({}, T(kColourNames[i])));
            l->setColour(juce::Label::textColourId, col::text);
            addAndMakeVisible(l);
        }
        onReset = [this] { for (int i = 0; i < 14; ++i) colours[i] = PitchEditor::View::defaultColour(i); refreshSwatches(); };
        refreshSwatches();
        setSize(420, 14 * 30 + 80);
    }
    void resized() override {
        auto r = layoutButtons();
        for (int i = 0; i < 14; ++i) {
            auto row = r.removeFromTop(30);
            swatches[i]->setBounds(row.removeFromRight(110).reduced(0, 3));
            labels[i]->setBounds(row);
        }
    }

private:
    void refreshSwatches() {
        for (int i = 0; i < 14; ++i) {
            swatches[i]->setColour(juce::TextButton::buttonColourId, colours[i]);
            swatches[i]->setButtonText(colours[i].toDisplayString(true));
            swatches[i]->setColour(juce::TextButton::textColourOffId, colours[i].getPerceivedBrightness() > 0.55f ? juce::Colours::black : juce::Colours::white);
        }
    }
    void pick(int i) {
        editing = i;
        auto sel = std::make_unique<juce::ColourSelector>(juce::ColourSelector::showColourAtTop | juce::ColourSelector::showSliders |
                                                          juce::ColourSelector::showColourspace | juce::ColourSelector::showAlphaChannel);
        sel->setCurrentColour(colours[i]);
        sel->setSize(300, 360);
        sel->addChangeListener(this);
        juce::CallOutBox::launchAsynchronously(std::move(sel), swatches[i]->getScreenBounds(), nullptr);
    }
    void changeListenerCallback(juce::ChangeBroadcaster* src) override {
        if (auto* sel = dynamic_cast<juce::ColourSelector*>(src); sel && editing >= 0) {
            colours[editing] = sel->getCurrentColour();
            refreshSwatches();
        }
    }
    juce::OwnedArray<juce::TextButton> swatches;
    juce::OwnedArray<juce::Label> labels;
    int editing = -1;
};

// ---- 스크롤 설정 (원본 32): 휠·틸트 휠마다 동작 4개의 보조키 ----
class ScrollDialog : public DialogBase {
public:
    int mods[2][4];
    explicit ScrollDialog(const int (&init)[2][4]) : DialogBase(true) {
        std::memcpy(mods, init, sizeof(mods));
        static const char* acts[4] = {"가로 스크롤", "가로 확대", "세로 스크롤", "세로 확대"};
#if JUCE_MAC
        static const char* keys[3] = {"Option", "Command", "Shift"};
#else
        static const char* keys[3] = {"Alt", "Ctrl", "Shift"};
#endif
        for (int src = 0; src < 2; ++src)
            for (int a = 0; a < 4; ++a) {
                auto* l = labels.add(new juce::Label({}, T(src == 0 ? "휠 · " : "틸트 휠 · ") + T(acts[a])));
                l->setColour(juce::Label::textColourId, col::text);
                addAndMakeVisible(l);
                for (int k = 0; k < 3; ++k) {
                    auto* t = toggles.add(new juce::ToggleButton(keys[k]));
                    const int bit = k == 0 ? 1 : k == 1 ? 2 : 4;
                    t->setToggleState((mods[src][a] & bit) != 0, juce::dontSendNotification);
                    t->onClick = [this, src, a, bit, t] { mods[src][a] = t->getToggleState() ? (mods[src][a] | bit) : (mods[src][a] & ~bit); };
                    addAndMakeVisible(t);
                }
            }
        note.setText(T("같은 조합이 여럿이면 위의 것이 먼저입니다. 맞는 조합이 없으면 휠은 세로, 틸트는 가로 스크롤."), juce::dontSendNotification);
        note.setColour(juce::Label::textColourId, col::muted);
        note.setFont(font(12.0f));
        addAndMakeVisible(note);
        onReset = [this] {
            const int def[2][4] = {{4, 2, 0, 1}, {0, 6, 7, 7}};
            std::memcpy(mods, def, sizeof(mods));
            for (int src = 0; src < 2; ++src)
                for (int a = 0; a < 4; ++a)
                    for (int k = 0; k < 3; ++k)
                        toggles[(src * 4 + a) * 3 + k]->setToggleState((mods[src][a] & (k == 0 ? 1 : k == 1 ? 2 : 4)) != 0, juce::dontSendNotification);
        };
        setSize(520, 8 * 30 + 120);
    }
    void resized() override {
        auto r = layoutButtons();
        note.setBounds(r.removeFromBottom(36));
        for (int i = 0; i < 8; ++i) {
            auto row = r.removeFromTop(30);
            labels[i]->setBounds(row.removeFromLeft(200));
            for (int k = 0; k < 3; ++k) toggles[i * 3 + k]->setBounds(row.removeFromLeft(100));
        }
    }

private:
    juce::OwnedArray<juce::Label> labels;
    juce::OwnedArray<juce::ToggleButton> toggles;
    juce::Label note;
};

// ---- 단축키 설정 (원본 31): 메뉴 명령마다 키 하나 ----
class ShortcutDialog : public DialogBase {
public:
    struct Row { int id; juce::String name; juce::KeyPress key; };
    std::vector<Row> rows;

    ShortcutDialog(std::vector<Row> r) : DialogBase(true), rows(std::move(r)) {
        list.setModel(&model);
        list.setRowHeight(26);
        list.setColour(juce::ListBox::backgroundColourId, col::panel);
        addAndMakeVisible(list);
        search.setTextToShowWhenEmpty(T("찾기…"), col::faint);
        search.onTextChange = [this] { filter(); };
        addAndMakeVisible(search);
        hint.setColour(juce::Label::textColourId, col::muted);
        hint.setFont(font(12.0f));
        hint.setText(T("줄을 두 번 누른 뒤 키를 누르세요. Delete: 지우기, Esc: 취소"), juce::dontSendNotification);
        addAndMakeVisible(hint);
        onReset = [this] { for (auto& row : rows) row.key = {}; list.repaint(); };
        setWantsKeyboardFocus(true);
        filter();
        setSize(560, 560);
    }
    void resized() override {
        auto r = layoutButtons();
        search.setBounds(r.removeFromTop(28));
        r.removeFromTop(6);
        hint.setBounds(r.removeFromBottom(22));
        list.setBounds(r);
    }
    bool keyPressed(const juce::KeyPress& k) override {
        if (capturing < 0) return false;
        auto& row = rows[(size_t)capturing];
        if (k.getKeyCode() == juce::KeyPress::escapeKey) { capturing = -1; list.repaint(); return true; }
        if (k.getKeyCode() == juce::KeyPress::deleteKey || k.getKeyCode() == juce::KeyPress::backspaceKey) row.key = {};
        else {
            for (auto& other : rows) if (other.key == k) other.key = {};   // 같은 키는 하나에만
            row.key = k;
        }
        capturing = -1;
        list.repaint();
        return true;
    }

private:
    void filter() {
        shown.clear();
        const auto q = search.getText().trim();
        for (size_t k = 0; k < rows.size(); ++k)
            if (q.isEmpty() || rows[k].name.containsIgnoreCase(q)) shown.push_back((int)k);
        list.updateContent();
        list.repaint();
    }
    struct Model : juce::ListBoxModel {
        ShortcutDialog& d;
        explicit Model(ShortcutDialog& dd) : d(dd) {}
        int getNumRows() override { return (int)d.shown.size(); }
        void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool sel) override {
            if (row < 0 || row >= (int)d.shown.size()) return;
            const int idx = d.shown[(size_t)row];
            const auto& r = d.rows[(size_t)idx];
            if (sel) { g.setColour(col::hover); g.fillRect(0, 0, w, h); }
            g.setColour(col::text);
            g.setFont(font(12.5f));
            g.drawText(r.name, 8, 0, w - 170, h, juce::Justification::centredLeft, true);
            g.setColour(idx == d.capturing ? col::accent : col::muted);
            g.setFont(mono(12.0f));
            g.drawText(idx == d.capturing ? T("키를 누르세요…") : r.key.isValid() ? r.key.getTextDescriptionWithIcons() : juce::String("-"),
                       w - 160, 0, 152, h, juce::Justification::centredRight, false);
        }
        void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override {
            if (row < 0 || row >= (int)d.shown.size()) return;
            d.capturing = d.shown[(size_t)row];
            d.grabKeyboardFocus();
            d.list.repaint();
        }
    };
    Model model{*this};
    juce::ListBox list;
    juce::TextEditor search;
    juce::Label hint;
    std::vector<int> shown;
    int capturing = -1;
};
} // namespace

// ---- 설정 저장 ------------------------------------------------------------------
void MainComponent::loadMoreSettings() {
    auto& v = pitch.view;
    auto i = [this](const char* k, int def, int lo, int hi) { return juce::jlimit(lo, hi, settings->getIntValue(k, def)); };
    auto b = [this](const char* k, bool def) { return settings->getBoolValue(k, def); };
    seekMs = i("seekMs", seekMs, 100, 60000);
    v.scaleFormat = i("scaleFormat", 0, 0, 2);
    v.pitGrid = i("pitGrid", 0, 0, 2);
    v.notesAllTools = b("notesAllTools", true);
    v.lineWidth = (float)juce::jlimit(1.0, 3.0, settings->getDoubleValue("lineWidth", 1.9));
    v.autoScrollMode = i("autoScrollMode", 0, 0, 2);
    v.redrawHz = i("redrawHz", 30, 5, 60);
    v.tiltWheel = b("tiltWheel", true);
    v.layerWave = b("layerWave", false);
    v.layerLabels = b("layerLabels", false);
    v.popup = b("popup", false);
    v.showClipboard = b("showClipboard", false);
    v.showItemInfo = b("showItemInfo", false);
    v.backgroundAlpha = i("bgAlpha", 20, 0, 100);
    v.backgroundPos = i("bgPos", 0, 0, 9);
    backgroundFile = settings->getValue("bgFile");
    clearPit = b("clearPit", true);
    relativePaths = b("relativePaths", false);
    s.initialTracks = i("initialTracks", 1, 1, 64);
    showTimeline = b("showTimeline", true);
    syncScroll = b("syncScroll", true);
    timelineH = timelineHDown = i("timelineH", 220, 90, 2000);
    timeline.snap = b("tlSnap", true);
    timeline.snapUnit = i("tlSnapUnit", 3, 0, 18);
    timeline.measureGrid = b("tlMeasure", true);
    timeline.secondGrid = b("tlSecond", false);
    timeline.autoScroll = b("tlAutoScroll", true);
    const auto wm = juce::StringArray::fromTokens(settings->getValue("wheelMods"), ",", "");
    if (wm.size() == 8)
        for (int k = 0; k < 8; ++k) v.wheelMods[k / 4][k % 4] = juce::jlimit(0, 7, wm[k].getIntValue());
    const auto cs = juce::StringArray::fromTokens(settings->getValue("colours"), ",", "");
    if (cs.size() == 14)
        for (int k = 0; k < 14; ++k) v.colours[k] = juce::Colour((juce::uint32)cs[k].getHexValue64());
    shortcuts.clear();
    for (const auto& tok : juce::StringArray::fromTokens(settings->getValue("shortcuts"), "|", "")) {
        const int id = tok.upToFirstOccurrenceOf("=", false, false).getIntValue();
        const auto kp = juce::KeyPress::createFromDescription(tok.fromFirstOccurrenceOf("=", false, false));
        if (id > 0 && kp.isValid()) shortcuts[id] = kp;
    }
    applyViewSettings();
}

void MainComponent::saveMoreSettings() {
    const auto& v = pitch.view;
    settings->setValue("seekMs", seekMs);
    settings->setValue("scaleFormat", v.scaleFormat);
    settings->setValue("pitGrid", v.pitGrid);
    settings->setValue("notesAllTools", v.notesAllTools);
    settings->setValue("lineWidth", (double)v.lineWidth);
    settings->setValue("autoScrollMode", v.autoScrollMode);
    settings->setValue("redrawHz", v.redrawHz);
    settings->setValue("tiltWheel", v.tiltWheel);
    settings->setValue("layerWave", v.layerWave);
    settings->setValue("layerLabels", v.layerLabels);
    settings->setValue("popup", v.popup);
    settings->setValue("showClipboard", v.showClipboard);
    settings->setValue("showItemInfo", v.showItemInfo);
    settings->setValue("bgAlpha", v.backgroundAlpha);
    settings->setValue("bgPos", v.backgroundPos);
    settings->setValue("bgFile", backgroundFile);
    settings->setValue("clearPit", clearPit);
    settings->setValue("relativePaths", relativePaths);
    settings->setValue("initialTracks", s.initialTracks);
    settings->setValue("showTimeline", showTimeline);
    settings->setValue("syncScroll", syncScroll);
    settings->setValue("timelineH", timelineH);
    settings->setValue("tlSnap", timeline.snap);
    settings->setValue("tlSnapUnit", timeline.snapUnit);
    settings->setValue("tlMeasure", timeline.measureGrid);
    settings->setValue("tlSecond", timeline.secondGrid);
    settings->setValue("tlAutoScroll", timeline.autoScroll);
    juce::StringArray wm, cs, sc;
    for (int k = 0; k < 8; ++k) wm.add(juce::String(v.wheelMods[k / 4][k % 4]));
    for (int k = 0; k < 14; ++k) cs.add(v.colours[k].toString());
    for (const auto& [id, kp] : shortcuts) sc.add(juce::String(id) + "=" + kp.getTextDescription());
    settings->setValue("wheelMods", wm.joinIntoString(","));
    settings->setValue("colours", cs.joinIntoString(","));
    settings->setValue("shortcuts", sc.joinIntoString("|"));
}

void MainComponent::applyViewSettings() {
    auto& v = pitch.view;
    pitch.setRedrawRate(v.redrawHz);
    timeline.autoScrollMode = v.autoScrollMode;
    timeline.playColour = v.colours[13];
    v.background = backgroundFile.isNotEmpty() ? juce::ImageFileFormat::loadFrom(juce::File(backgroundFile)) : juce::Image();
    pitch.repaint();
    timeline.repaint();
}

// ---- 환경 설정 (원본 27) ----------------------------------------------------------
void MainComponent::showPreferences() {
    auto& v = pitch.view;
    editDialog = std::make_unique<juce::AlertWindow>(T("환경 설정"), juce::String(), juce::MessageBoxIconType::NoIcon, this);
    auto* d = editDialog.get();
    auto combo = [d](const char* key, juce::StringArray items, const char* label, int sel) {
        d->addComboBox(key, items, T(label));
        d->getComboBoxComponent(key)->setSelectedItemIndex(sel, juce::dontSendNotification);
    };
    const juce::StringArray offOn{T("끔"), T("켬")};
    // [재생]
    d->addTextEditor("seek", juce::String(seekMs), T("[재생] 시크 시간 (ms, ←/→ 로 이동)"));
    combo("mtype", {T("사인파"), T("톱니파 (삐)"), T("임펄스 (딸깍)")}, "[재생] 메트로놈 소리", s.metronomeType);
    d->addTextEditor("mvol", juce::String(juce::Decibels::gainToDecibels(s.metronomeVolume, -60.0), 1), T("[재생] 메트로놈 음량 (dB)"));
    // [표시]
    combo("scale", {T("A4 (C4 = 가운데 도)"), T("라4 (계이름)"), T("hiA (노래방 표기)")}, "[표시] 음계 표시 형식", v.scaleFormat);
    const int rates[4] = {60, 30, 20, 10};
    int rsel = 1;
    for (int k = 0; k < 4; ++k) if (v.redrawHz == rates[k]) rsel = k;
    combo("rate", {T("최고 (60 fps)"), T("높음 (30 fps)"), T("보통 (20 fps)"), T("낮음 (10 fps)")}, "[표시] 화면 갱신 빈도", rsel);
    combo("pitgrid", {T("0 cent (반음 가운데)"), T("노트 도구일 때만 50 cent"), T("50 cent (반음 경계)")}, "[표시] PIT 격자", v.pitGrid);
    combo("notes", offOn, "[표시] 모든 도구에서 노트 표시", v.notesAllTools ? 1 : 0);
    const float widths[5] = {1.0f, 1.5f, 1.9f, 2.5f, 3.0f};
    int wsel = 2;
    for (int k = 0; k < 5; ++k) if (std::abs(v.lineWidth - widths[k]) < 0.05f) wsel = k;
    combo("width", {"1.0", "1.5", "1.9", "2.5", "3.0"}, "[표시] 그래프 선 굵기", wsel);
    combo("scroll", offOn, "[표시] 재생 중 자동 스크롤", v.autoScroll ? 1 : 0);
    combo("scrollmode", {T("한 페이지씩"), T("한 소절씩"), T("항상 가운데")}, "[표시] 자동 스크롤 방식", v.autoScrollMode);
    // [편집]
    combo("clearpit", offOn, "[편집] *PIT 를 고치면 PIT 도 초기화", clearPit ? 1 : 0);
    combo("tilt", offOn, "[편집] 틸트 휠 (가로 휠) 사용", v.tiltWheel ? 1 : 0);
    d->addTextEditor("undo", juce::String((int)s.undoLimit), T("[편집] 되돌리기 단계 수 (10~1000)"));
    d->addButton(T("확인"), 1, juce::KeyPress(juce::KeyPress::returnKey));
    d->addButton(T("취소"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
    d->enterModalState(true, juce::ModalCallbackFunction::create([this](int r) {
        if (r != 1 || !editDialog) { editDialog.reset(); return; }
        auto* dd = editDialog.get();
        auto sel = [dd](const char* k) { return dd->getComboBoxComponent(k)->getSelectedItemIndex(); };
        auto& vv = pitch.view;
        seekMs = juce::jlimit(100, 60000, dd->getTextEditorContents("seek").getIntValue());
        s.metronomeType = juce::jlimit(0, 2, sel("mtype"));
        s.metronomeVolume = juce::jlimit(0.0, 1.0, (double)juce::Decibels::decibelsToGain(dd->getTextEditorContents("mvol").getFloatValue(), -60.0f));
        vv.scaleFormat = sel("scale");
        const int rr[4] = {60, 30, 20, 10};
        vv.redrawHz = rr[juce::jlimit(0, 3, sel("rate"))];
        vv.pitGrid = sel("pitgrid");
        vv.notesAllTools = sel("notes") == 1;
        const float ww[5] = {1.0f, 1.5f, 1.9f, 2.5f, 3.0f};
        vv.lineWidth = ww[juce::jlimit(0, 4, sel("width"))];
        vv.autoScroll = sel("scroll") == 1;
        vv.autoScrollMode = sel("scrollmode");
        clearPit = sel("clearpit") == 1;
        vv.tiltWheel = sel("tilt") == 1;
        s.undoLimit = (size_t)juce::jlimit(10, 1000, dd->getTextEditorContents("undo").getIntValue());
        editDialog.reset();
        applyViewSettings();
        saveSettings();
    }), false);
}

// ---- 확장 설정 (원본 28) ----------------------------------------------------------
void MainComponent::showAdvancedSettings() {
    auto& v = pitch.view;
    editDialog = std::make_unique<juce::AlertWindow>(T("확장 설정"), T("원본 \"확장 설정\" 창 가운데 맥에서 뜻이 있는 항목"),
                                                     juce::MessageBoxIconType::NoIcon, this);
    auto* d = editDialog.get();
    const juce::StringArray offOn{T("끔"), T("켬")};
    d->addTextEditor("tracks", juce::String(s.initialTracks), T("[일반] 새 프로젝트의 트랙 수 (1~64)"));
    d->addComboBox("path", {T("절대 경로"), T("상대 경로 (프로젝트 파일 기준)")}, T("[일반] 저장할 때 오디오 파일 경로"));
    d->getComboBoxComponent("path")->setSelectedItemIndex(relativePaths ? 1 : 0, juce::dontSendNotification);
    d->addComboBox("info", offOn, T("[표시] 편집 화면에 아이템 정보"));
    d->getComboBoxComponent("info")->setSelectedItemIndex(v.showItemInfo ? 1 : 0, juce::dontSendNotification);
    d->addTextEditor("bg", backgroundFile, T("[표시] 배경 그림 파일 (비우면 없음)"));
    d->addTextEditor("bgalpha", juce::String(v.backgroundAlpha), T("[표시] 배경 그림 진하기 (0~100 %)"));
    d->addComboBox("bgpos", {T("화면에 맞춤"), T("왼쪽 위"), T("위"), T("오른쪽 위"), T("오른쪽"), T("오른쪽 아래"), T("아래"), T("왼쪽 아래"), T("왼쪽"), T("가운데")},
                   T("[표시] 배경 그림 자리"));
    d->getComboBoxComponent("bgpos")->setSelectedItemIndex(v.backgroundPos, juce::dontSendNotification);
    d->addButton(T("그림 고르기…"), 2);
    d->addButton(T("확인"), 1, juce::KeyPress(juce::KeyPress::returnKey));
    d->addButton(T("취소"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
    d->enterModalState(true, juce::ModalCallbackFunction::create([this](int r) {
        if (r == 0 || !editDialog) { editDialog.reset(); return; }
        auto* dd = editDialog.get();
        auto& vv = pitch.view;
        s.initialTracks = juce::jlimit(1, 64, dd->getTextEditorContents("tracks").getIntValue());
        relativePaths = dd->getComboBoxComponent("path")->getSelectedItemIndex() == 1;
        vv.showItemInfo = dd->getComboBoxComponent("info")->getSelectedItemIndex() == 1;
        backgroundFile = dd->getTextEditorContents("bg").trim().unquoted();
        vv.backgroundAlpha = juce::jlimit(0, 100, dd->getTextEditorContents("bgalpha").getIntValue());
        vv.backgroundPos = juce::jmax(0, dd->getComboBoxComponent("bgpos")->getSelectedItemIndex());
        editDialog.reset();
        applyViewSettings();
        saveSettings();
        if (r == 2) {   // 그림을 고른 뒤 창을 다시 연다
            chooser = std::make_unique<juce::FileChooser>(T("배경 그림"), juce::File(backgroundFile), "*.png;*.jpg;*.jpeg;*.gif;*.bmp");
            chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                 [this](const juce::FileChooser& fc) {
                                     if (fc.getResult() != juce::File()) backgroundFile = fc.getResult().getFullPathName();
                                     applyViewSettings();
                                     saveSettings();
                                     showAdvancedSettings();
                                 });
        }
    }), false);
}

// ---- 색 설정 (원본 30) ------------------------------------------------------------
void MainComponent::showColourSettings() {
    auto* dlg = new ColourDialog(pitch.view.colours);
    dlg->onOk = [this, dlg] {
        for (int i = 0; i < 14; ++i) pitch.view.colours[i] = dlg->colours[i];
        applyViewSettings();
        saveSettings();
    };
    launch(dlg, T("색 설정"), this);
}

// ---- 스크롤 설정 (원본 32) --------------------------------------------------------
void MainComponent::showScrollSettings() {
    auto* dlg = new ScrollDialog(pitch.view.wheelMods);
    dlg->onOk = [this, dlg] {
        std::memcpy(pitch.view.wheelMods, dlg->mods, sizeof(dlg->mods));
        saveSettings();
    };
    launch(dlg, T("스크롤 설정"), this);
}

// ---- 단축키 설정 (원본 31) --------------------------------------------------------
void MainComponent::showShortcutEditor() {
    std::vector<ShortcutDialog::Row> rows;
    std::set<int> seen;
    const auto names = getMenuBarNames();
    std::function<void(const juce::PopupMenu&, const juce::String&)> walk = [&](const juce::PopupMenu& m, const juce::String& path) {
        for (juce::PopupMenu::MenuItemIterator it(m); it.next();) {
            const auto& i = it.getItem();
            if (i.subMenu) { walk(*i.subMenu, path + " > " + i.text); continue; }
            if (i.itemID <= 0 || i.itemID >= 10900 || seen.count(i.itemID)) continue;
            seen.insert(i.itemID);
            ShortcutDialog::Row r{i.itemID, path + " > " + i.text, {}};
            if (auto f = shortcuts.find(i.itemID); f != shortcuts.end()) r.key = f->second;
            rows.push_back(r);
        }
    };
    for (int k = 0; k < names.size(); ++k) walk(getMenuForIndex(k, names[k]), names[k]);
    auto* dlg = new ShortcutDialog(std::move(rows));
    dlg->onOk = [this, dlg] {
        shortcuts.clear();
        for (const auto& r : dlg->rows) if (r.key.isValid()) shortcuts[r.id] = r.key;
        saveSettings();
    };
    launch(dlg, T("단축키 설정"), this);
}

bool MainComponent::runShortcut(const juce::KeyPress& k) {
    for (const auto& [id, kp] : shortcuts)
        if (kp == k) { menuItemSelected(id, 0); return true; }
    return false;
}

// ---- 볼륨 조절 열기 (원본 33: sndvol) ---------------------------------------------
void MainComponent::openVolumeControl() {
#if JUCE_MAC
    if (!juce::URL("x-apple.systempreferences:com.apple.Sound-Settings.extension").launchInDefaultBrowser())
        juce::File("/System/Library/PreferencePanes/Sound.prefPane").startAsProcess();
#elif JUCE_WINDOWS
    juce::URL("ms-settings:apps-volume").launchInDefaultBrowser();
#else
    showError(T("이 시스템에서는 볼륨 조절 창을 열 수 없습니다"));
#endif
}
