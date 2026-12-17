// 원본 주 창 메뉴 (start.txt 의 AppendMenuA 목록): 파일·편집·보기·재생·프로젝트·트랙·아이템·옵션·도움말.
// 맥에서는 화면 위 메뉴 막대, 다른 곳에서는 "메뉴" 버튼 하나에 모은다.
#include "MainComponent.h"
#include <algorithm>
#include <cstring>
#include <functional>
#include <set>

using namespace ui;

namespace {
// 메뉴 번호: 원본 편집 명령(EditOps, 1690 까지)과 겹치지 않게 10000 부터
enum Cmd {
    kNew = 10001, kOpen, kAddAudio, kSave, kSaveAs, kExportMix, kExportOpen, kQuit, kClearRecent,
    kUndo = 10010, kRedo, kToolDraw, kToolSelect, kToolLine, kToolNote, kSemitone,
    kStab0 = 10020,   // ..10025
    kScreenshot = 10030,
    kZoomIn = 10040, kZoomOut, kPitchIn, kPitchOut, kOneSample, kFit, kAutoScroll, kMeasureGrid, kSecondGrid,
    kTrackTime, kItemTime, kShowLabels, kShowFreq, kShowScale, kLogVolDyn, kLogWave, kLayers, kLayerNotes,
    kLayerOriginal, kShowSpectrum, kSpcDarker, kSpcLighter, kSidebar,
    kPlay = 10070, kRewind, kSolo, kLimitItem, kMetronome,
    kProjectSettings = 10080, kPeak,
    kTrackSettings = 10090, kExportTrack, kExportByTrack, kDeleteTrack,
    kNextItem = 10101, kPrevItem, kDuplicate, kDeleteItem, kReloadDiscard, kReloadKeep, kReanalyze, kAnalyzeSpc,
    kDeleteSpc,
    kPreferences = 10110, kAudioSettings, kShortcuts, kAdvanced, kColours, kShortcutEdit, kScrollSettings, kVolumeControl,
    kAbout = 10120,
    kRecentBase = 10900,
};

juce::PopupMenu::Item item(int id, const juce::String& text, bool enabled = true, bool ticked = false,
                           const juce::String& shortcut = {}) {
    juce::PopupMenu::Item i(text);
    i.itemID = id;
    i.isEnabled = enabled;
    i.isTicked = ticked;
    i.shortcutKeyDescription = shortcut;
    return i;
}

#if JUCE_MAC
const char* kCmd = "⌘";
#else
const char* kCmd = "Ctrl+";
#endif
juce::String cmdKey(const char* k) { return juce::String::fromUTF8(kCmd) + k; }

juce::String midiName(int n) {
    static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return juce::String(names[((n % 12) + 12) % 12]) + juce::String(n / 12 - 1);
}

double toDb(double v) { return v > 0 ? 20.0 * std::log10(v) : -100.0; }
double fromDb(double d) { return d <= -99.0 ? 0.0 : std::pow(10.0, d / 20.0); }
} // namespace

// ---- 설정 저장 (환경 설정·최근 파일·보기) ----------------------------------------------
void MainComponent::loadSettings() {
    juce::PropertiesFile::Options o;
    o.applicationName = "VocalShifterMac";
    o.folderName = "VocalShifterMac";
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    settings = std::make_unique<juce::PropertiesFile>(o);
    recent.setMaxNumberOfItems(10);
    recent.restoreFromString(settings->getValue("recent"));
    s.undoLimit = (size_t)juce::jlimit(10, 1000, settings->getIntValue("undoLimit", 100));
    s.metronomeType = juce::jlimit(0, 2, settings->getIntValue("metronomeType", 0));
    s.metronomeVolume = juce::jlimit(0.0, 1.0, settings->getDoubleValue("metronomeVolume", 0.3));
    auto& v = pitch.view;
    auto b = [this](const char* k, bool def) { return settings->getBoolValue(k, def); };
    v.measureGrid = b("measureGrid", v.measureGrid);
    v.secondGrid = b("secondGrid", v.secondGrid);
    v.itemTime = b("itemTime", v.itemTime);
    v.autoScroll = b("autoScroll", v.autoScroll);
    v.showLabels = b("showLabels", v.showLabels);
    v.showFreq = b("showFreq", v.showFreq);
    v.logVolDyn = b("logVolDyn", v.logVolDyn);
    v.logWave = b("logWave", v.logWave);
    v.layers = b("layers", v.layers);
    v.layerNotes = b("layerNotes", v.layerNotes);
    v.layerOriginal = b("layerOriginal", v.layerOriginal);
    v.showScale = b("showScale", v.showScale);
    v.showSpectrum = b("showSpectrum", v.showSpectrum);
    v.semitoneDraw = b("semitoneDraw", v.semitoneDraw);
    v.stabilize = juce::jlimit(0, 5, settings->getIntValue("stabilize", 0));
    loadMoreSettings();
}

void MainComponent::saveSettings() {
    if (!settings) return;
    settings->setValue("recent", recent.toString());
    settings->setValue("undoLimit", (int)s.undoLimit);
    settings->setValue("metronomeType", s.metronomeType);
    settings->setValue("metronomeVolume", s.metronomeVolume);
    const auto& v = pitch.view;
    settings->setValue("measureGrid", v.measureGrid);
    settings->setValue("secondGrid", v.secondGrid);
    settings->setValue("itemTime", v.itemTime);
    settings->setValue("autoScroll", v.autoScroll);
    settings->setValue("showLabels", v.showLabels);
    settings->setValue("showFreq", v.showFreq);
    settings->setValue("logVolDyn", v.logVolDyn);
    settings->setValue("logWave", v.logWave);
    settings->setValue("layers", v.layers);
    settings->setValue("layerNotes", v.layerNotes);
    settings->setValue("layerOriginal", v.layerOriginal);
    settings->setValue("showScale", v.showScale);
    settings->setValue("showSpectrum", v.showSpectrum);
    settings->setValue("semitoneDraw", v.semitoneDraw);
    settings->setValue("stabilize", v.stabilize);
    saveMoreSettings();
    settings->saveIfNeeded();
}

// ---- 메뉴 ----------------------------------------------------------------------
juce::StringArray MainComponent::getMenuBarNames() {
    return {T("파일"), T("편집"), T("보기"), T("재생"), T("프로젝트"), T("트랙"), T("아이템"), T("옵션"), T("도움말")};
}

juce::PopupMenu MainComponent::getMenuForIndex(int index, const juce::String&) {
    juce::PopupMenu m;
    const bool has = s.item(s.selected) != nullptr;
    const bool idle = s.busy.isEmpty();
    const bool any = s.numItems() > 0;
    const auto& v = pitch.view;
    switch (index) {
    case 0: {   // 파일 (원본 1~8)
        m.addItem(item(kNew, T("새 프로젝트"), idle));
        m.addItem(item(kOpen, T("프로젝트 열기…"), idle, false, cmdKey("O")));
        juce::PopupMenu rec;
        recent.createPopupMenuItems(rec, kRecentBase, false, true);
        if (rec.getNumItems() > 0) { rec.addSeparator(); rec.addItem(kClearRecent, T("목록 지우기")); }
        m.addSubMenu(T("최근 파일"), rec, rec.getNumItems() > 0);
        m.addSeparator();
        m.addItem(item(kAddAudio, T("오디오 추가…"), idle, false, cmdKey("I")));
        m.addSeparator();
        m.addItem(item(kSave, T("저장"), any && idle, false, cmdKey("S")));
        m.addItem(item(kSaveAs, T("다른 이름으로 저장…"), any && idle, false, cmdKey("Shift+S")));
        m.addSeparator();
        m.addItem(item(kExportMix, T("WAV 내보내기…"), any && idle, false, cmdKey("Shift+E")));
        m.addItem(item(kExportOpen, T("WAV 내보내고 열기…"), any && idle));
        if (!macMenu) { m.addSeparator(); m.addItem(kQuit, T("끝내기")); }
        break;
    }
    case 1: {   // 편집 (원본 23/24, 65/66, 편집 창 147~156·180, 편집 명령)
        m.addItem(item(kUndo, T("되돌리기"), s.canUndo() && idle, false, cmdKey("Z")));
        m.addItem(item(kRedo, T("다시 하기"), s.canRedo() && idle, false, cmdKey("Shift+Z")));
        m.addSeparator();
        const auto tool = pitch.getTool();
        m.addItem(item(kToolSelect, T("선택 도구"), has, tool == PitchEditor::Tool::Select, "S"));
        m.addItem(item(kToolDraw, T("펜 도구"), has, tool == PitchEditor::Tool::Draw, "D"));
        m.addItem(item(kToolLine, T("직선 도구"), has, tool == PitchEditor::Tool::Line, "L"));
        m.addItem(item(kToolNote, T("노트 도구"), has, tool == PitchEditor::Tool::Note, "N"));
        m.addItem(item(kSemitone, T("반음 단위로 그리기"), true, v.semitoneDraw));
        juce::PopupMenu stab;
        const char* names[6] = {"끄기", "1 (약하게)", "2", "3", "4", "5 (강하게)"};
        for (int k = 0; k < 6; ++k) stab.addItem(item(kStab0 + k, T(names[k]), true, v.stabilize == k));
        m.addSubMenu(T("펜 안정화"), stab);
        m.addSeparator();
        for (const auto& g : editops::groups()) {
            juce::PopupMenu sub;
            for (int id : g.ids) {
                if (id == 0) { sub.addSeparator(); continue; }
                if (auto* c = editops::find(id)) sub.addItem(item(id, c->name, has && idle, false, id == 195 ? cmdKey("C") : id == 196 ? cmdKey("V") : juce::String()));
            }
            m.addSubMenu(g.name, sub, has);
        }
        m.addSeparator();
        m.addItem(item(kScreenshot, T("편집 화면 스크린샷 저장…"), has));
        break;
    }
    case 2: {   // 보기 (원본 49~57·61/62, 편집 창 129~167)
        addTimelineItems(m, 2);
        m.addSeparator();
        m.addSectionHeader(T("편집 화면"));
        m.addItem(item(kZoomIn, T("가로 확대"), has, false, "+"));
        m.addItem(item(kZoomOut, T("가로 축소"), has, false, "-"));
        m.addItem(item(kPitchIn, T("세로 확대"), has, false, "Shift++"));
        m.addItem(item(kPitchOut, T("세로 축소"), has, false, "Shift+-"));
        m.addItem(item(kOneSample, T("1 샘플 = 1 픽셀"), has));
        m.addItem(item(kFit, T("전체 보기"), has, false, "F"));
        m.addSeparator();
        m.addItem(item(kAutoScroll, T("자동 스크롤"), true, v.autoScroll));
        m.addItem(item(kMeasureGrid, T("소절 격자"), true, v.measureGrid));
        m.addItem(item(kSecondGrid, T("초 격자"), true, v.secondGrid));
        m.addItem(item(kTrackTime, T("트랙 시간"), true, !v.itemTime));
        m.addItem(item(kItemTime, T("아이템 시간"), true, v.itemTime));
        m.addSeparator();
        m.addItem(item(kShowLabels, T("라벨 표시"), true, v.showLabels));
        m.addItem(item(kShowFreq, T("주파수 눈금"), true, v.showFreq));
        m.addItem(item(kShowScale, T("음계 표시 (아이템 키)"), true, v.showScale));
        m.addItem(item(kLogVolDyn, T("VOL·DYN 로그 축"), true, v.logVolDyn));
        m.addItem(item(kLogWave, T("파형 로그 축"), true, v.logWave));
        m.addSeparator();
        juce::PopupMenu lay;
        lay.addItem(item(kLayers, T("다른 아이템 겹쳐 보기"), true, v.layers));
        lay.addItem(item(kLayerNotes, T("겹친 아이템의 노트"), v.layers, v.layerNotes));
        lay.addItem(item(kLayerOriginal, T("겹친 아이템의 원래 피치"), v.layers, v.layerOriginal));
        m.addSubMenu(T("레이어"), lay);
        addTimelineItems(m, 4);
        juce::PopupMenu spc;
        const bool hasSpc = has && s.spectrum(s.selected) != nullptr;
        spc.addItem(item(kShowSpectrum, T("스펙트럼 표시"), true, v.showSpectrum));
        spc.addItem(item(kSpcDarker, T("진하게"), hasSpc));
        spc.addItem(item(kSpcLighter, T("흐리게"), hasSpc));
        m.addSubMenu(T("스펙트럼"), spc);
        m.addSeparator();
        m.addItem(item(kSidebar, T("사이드바"), true, sidebarOpen));
        break;
    }
    case 3: {   // 재생 (원본 42~48·58/59, 편집 창 160/161, 반복 구간)
        m.addItem(item(kPlay, s.isPlaying() ? T("정지") : T("재생"), s.totalSamples() > 0, false, T("Space")));
        m.addItem(item(kRewind, T("처음으로"), s.totalSamples() > 0, false, "Home"));
        addTimelineItems(m, 3);
        m.addSeparator();
        m.addItem(item(kSolo, T("편집 중인 아이템만 재생 (솔로)"), true, s.soloEdit.load()));
        m.addItem(item(kLimitItem, T("아이템 구간 안에서만 재생"), true, s.limitToItem.load()));
        m.addItem(item(kMetronome, T("메트로놈"), true, s.metronome));
        m.addSeparator();
        for (int id : {192, 193, 194})
            if (auto* c = editops::find(id)) m.addItem(id, c->name, has && idle);
        break;
    }
    case 4:   // 프로젝트 (원본 25/26)
        m.addItem(item(kProjectSettings, T("프로젝트 설정…"), idle));
        m.addItem(item(kPeak, T("최대 음량 확인"), any && idle));
        break;
    case 5:   // 트랙 (원본 86~96)
        addTimelineItems(m, 0);
        m.addItem(item(kTrackSettings, T("트랙 설정…"), (has || !timeline.trackSelection().empty()) && idle));
        m.addSeparator();
        m.addItem(item(kExportTrack, T("선택한 트랙 내보내기…"), has && idle));
        m.addItem(item(kExportByTrack, T("트랙별로 내보내기…"), any && idle));
        break;
    case 6: {   // 아이템 (원본 99~116, 편집 창 168~202·175/176)
        addTimelineItems(m, 1);
        m.addSeparator();
        m.addSectionHeader(T("편집 중인 아이템"));
        m.addItem(item(kPrevItem, T("이전 아이템 선택"), s.numItems() > 1, false, cmdKey("[")));
        m.addItem(item(kNextItem, T("다음 아이템 선택"), s.numItems() > 1, false, cmdKey("]")));
        m.addSeparator();
        m.addItem(item(kDuplicate, T("아이템 복제 (새 트랙)"), has && idle));
        m.addItem(item(kDeleteItem, T("아이템 삭제"), has && idle));
        m.addSeparator();
        m.addItem(item(kReloadDiscard, T("다시 읽기 (편집 버림)"), has && idle));
        m.addItem(item(kReloadKeep, T("다시 읽기 (편집 유지)"), has && idle));
        m.addItem(item(kReanalyze, T("피치 다시 분석…"), has && idle));
        m.addSeparator();
        m.addItem(item(kAnalyzeSpc, T("스펙트럼 분석"), has && idle));
        m.addItem(item(kDeleteSpc, T("스펙트럼 데이터 삭제"), has && s.spectrum(s.selected) != nullptr));
        m.addSeparator();
        for (const auto& g : editops::itemGroups()) {
            juce::PopupMenu sub;
            for (int id : g.ids) {
                if (id == 0) { sub.addSeparator(); continue; }
                if (auto* c = editops::find(id)) sub.addItem(item(id, c->name, has && idle, false, id == 195 ? cmdKey("C") : id == 196 ? cmdKey("V") : juce::String()));
            }
            m.addSubMenu(g.name, sub, has);
        }
        break;
    }
    case 7:   // 옵션 (원본 27~33)
        m.addItem(item(kPreferences, T("환경 설정…"), true, false, cmdKey(",")));
        m.addItem(item(kAdvanced, T("확장 설정…")));
        m.addItem(item(kColours, T("색 설정…")));
        m.addItem(item(kShortcutEdit, T("단축키 설정…")));
        m.addItem(item(kScrollSettings, T("스크롤 설정…")));
        m.addSeparator();
        m.addItem(item(kAudioSettings, T("오디오 설정…")));
        m.addItem(item(kVolumeControl, T("시스템 볼륨 조절 열기")));
        break;
    case 8:   // 도움말 (원본 34/36)
        m.addItem(item(kShortcuts, T("단축키 목록")));
        m.addItem(item(kAbout, T("VocalShifter Mac 정보")));
        break;
    default: break;
    }
    decorateShortcuts(m);
    return m;
}

void MainComponent::menuItemSelected(int id, int) {
    if (id <= 0) return;
    if (id < 10000) { runEditCommand(id); return; }
    if (id >= 10330 && id < 10600) { runTimelineCommand(id); return; }
    runAppCommand(id);
}

void MainComponent::showMenuPopup() {
    juce::PopupMenu all;
    const auto names = getMenuBarNames();
    for (int k = 0; k < names.size(); ++k) all.addSubMenu(names[k], getMenuForIndex(k, names[k]));
    all.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&menuButton),
                      [this](int id) { menuItemSelected(id, 0); });
}

void MainComponent::runAppCommand(int id) {
    auto& v = pitch.view;
    auto toggle = [this](bool& b) { b = !b; pitch.repaint(); saveSettings(); };
    if (id >= kRecentBase && id < kRecentBase + 20) {
        openProjectFile(recent.getFile(id - kRecentBase));
        return;
    }
    if (id >= kStab0 && id <= kStab0 + 5) { v.stabilize = id - kStab0; saveSettings(); return; }
    switch (id) {
    case kNew:
        confirmDiscard([this] { s.newProject(); refresh(); });
        break;
    case kOpen: confirmDiscard([this] { openProject(); }); break;
    case kClearRecent: recent.clear(); saveSettings(); break;
    case kAddAudio: addAudio(); break;
    case kSave: save(false); break;
    case kSaveAs: save(true); break;
    case kExportMix: exportMix(); break;
    case kExportOpen: exportMixAndOpen(); break;
    case kQuit: juce::JUCEApplication::getInstance()->systemRequestedQuit(); break;
    case kUndo: s.undo(); pitch.repaint(); refresh(); break;
    case kRedo: s.redo(); pitch.repaint(); refresh(); break;
    case kToolDraw: pitch.setTool(PitchEditor::Tool::Draw); updateToolButtons(); break;
    case kToolSelect: pitch.setTool(PitchEditor::Tool::Select); updateToolButtons(); break;
    case kToolLine: pitch.setTool(PitchEditor::Tool::Line); updateToolButtons(); break;
    case kToolNote:
        pitch.setParam(PitchEditor::Param::Pitch);
        pitch.setTool(PitchEditor::Tool::Note);
        refresh();
        break;
    case kSemitone: toggle(v.semitoneDraw); break;
    case kScreenshot: saveScreenshot(); break;
    case kZoomIn: pitch.zoomTimeBy(1.5); break;
    case kZoomOut: pitch.zoomTimeBy(1.0 / 1.5); break;
    case kPitchIn: pitch.zoomPitchBy(1.4); break;
    case kPitchOut: pitch.zoomPitchBy(1.0 / 1.4); break;
    case kOneSample: pitch.oneSamplePerPixel(); break;
    case kFit: pitch.fitView(); pitch.repaint(); break;
    case kAutoScroll: toggle(v.autoScroll); break;
    case kMeasureGrid: toggle(v.measureGrid); break;
    case kSecondGrid: toggle(v.secondGrid); break;
    case kTrackTime: v.itemTime = false; pitch.repaint(); saveSettings(); break;
    case kItemTime: v.itemTime = true; pitch.repaint(); saveSettings(); break;
    case kShowLabels: toggle(v.showLabels); break;
    case kShowFreq: toggle(v.showFreq); break;
    case kShowScale: toggle(v.showScale); break;
    case kLogVolDyn: toggle(v.logVolDyn); break;
    case kLogWave: toggle(v.logWave); break;
    case kLayers: toggle(v.layers); break;
    case kLayerNotes: toggle(v.layerNotes); break;
    case kLayerOriginal: toggle(v.layerOriginal); break;
    case kShowSpectrum: toggle(v.showSpectrum); break;
    case kSpcDarker:
    case kSpcLighter:
        if (auto sp = s.spectrum(s.selected)) {
            sp->ratio = juce::jlimit(0.0, 1.0, sp->ratio + (id == kSpcDarker ? 0.1 : -0.1));
            pitch.repaint();
        }
        break;
    case kSidebar: sidebarOpen = !sidebarOpen; resized(); repaint(); break;
    case kPlay: s.togglePlay(); break;
    case kRewind: s.seek(0); break;
    case kSolo: s.soloEdit = !s.soloEdit.load(); s.refreshAhead(); break;
    case kLimitItem: s.limitToItem = !s.limitToItem.load(); s.refreshAhead(); break;
    case kMetronome: s.metronome = !s.metronome; s.refreshAhead(); refresh(); pitch.repaint(); break;
    case kProjectSettings: showProjectSettings(); break;
    case kPeak: checkPeakLevel(); break;
    case kTrackSettings: showTrackSettings(); break;
    case kExportTrack: exportSelectedTrack(); break;
    case kExportByTrack: exportByTrack(); break;
    case kDeleteTrack:
    case kDeleteItem: {
        if (!s.item(s.selected)) break;
        const int idx = s.selected;
        juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::QuestionIcon, id == kDeleteTrack ? T("트랙 삭제") : T("아이템 삭제"),
                                           s.itemName(idx) + T(" 을(를) 지울까요? 되돌릴 수 없습니다."), T("지우기"), T("취소"), this,
                                           juce::ModalCallbackFunction::create([this, idx](int r) {
                                               if (r == 1 && s.item(idx)) { s.removeItem(idx); refresh(); }
                                           }));
        break;
    }
    case kNextItem:
    case kPrevItem: {
        const int n = s.numItems();
        if (n < 2) break;
        s.selected = ((s.selected < 0 ? 0 : s.selected) + (id == kNextItem ? 1 : n - 1)) % n;
        refresh();
        pitch.fitView();
        break;
    }
    case kDuplicate:
        if (auto e = s.duplicateItem(s.selected); e.isNotEmpty()) showError(e);
        refresh();
        break;
    case kReloadDiscard:
    case kReloadKeep: {
        const bool keep = id == kReloadKeep;
        auto go = [this, keep] {
            s.reloadItemAsync(s.selected, keep, [this](juce::String e) {
                if (e.isNotEmpty()) showError(e);
                pitch.refreshView();
                refresh();
            });
        };
        if (keep) { go(); break; }
        juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::QuestionIcon, T("다시 읽기"),
                                           T("원래 파일을 다시 읽고 이 아이템의 편집을 모두 버립니다. 되돌릴 수 없습니다."), T("다시 읽기"),
                                           T("취소"), this, juce::ModalCallbackFunction::create([go](int r) { if (r == 1) go(); }));
        break;
    }
    case kReanalyze: showReanalyzeDialog(); break;
    case kAnalyzeSpc:
        s.analyzeSpectrumAsync(s.selected, [this](juce::String e) {
            if (e.isNotEmpty()) { showError(e); return; }
            pitch.view.showSpectrum = true;
            pitch.repaint();
            refresh();
        });
        break;
    case kDeleteSpc: s.deleteSpectrum(s.selected); pitch.repaint(); refresh(); break;
    case kPreferences: showPreferences(); break;
    case kAudioSettings: showAudioSettings(); break;
    case kShortcuts: showShortcuts(); break;
    case kAdvanced: showAdvancedSettings(); break;
    case kColours: showColourSettings(); break;
    case kShortcutEdit: showShortcutEditor(); break;
    case kScrollSettings: showScrollSettings(); break;
    case kVolumeControl: openVolumeControl(); break;
    case kAbout: showAbout(); break;
    default: break;
    }
}

// ---- 파일 ----------------------------------------------------------------------
void MainComponent::confirmDiscard(std::function<void()> then) {
    if (!s.dirty || s.numItems() == 0) { then(); return; }
    juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::QuestionIcon, T("저장하지 않은 변경"),
                                       T("지금 프로젝트의 저장하지 않은 편집을 버릴까요?"), T("버리기"), T("취소"), this,
                                       juce::ModalCallbackFunction::create([then](int r) { if (r == 1) then(); }));
}

void MainComponent::openProjectFile(const juce::File& f) {
    if (!f.existsAsFile()) { showError(T("파일이 없습니다: ") + f.getFullPathName()); return; }
    confirmDiscard([this, f] {
        s.openProjectAsync(f, [this](juce::String e) { if (e.isNotEmpty()) showError(e); else pitch.fitView(); });
    });
}

void MainComponent::exportMixAndOpen() {   // 원본 7: 내보낸 뒤 연결된 프로그램으로 연다
    if (s.numItems() == 0 || s.busy.isNotEmpty()) return;
    chooser = std::make_unique<juce::FileChooser>(T("내보내고 열기"), juce::File(), "*.wav");
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                         [this](const juce::FileChooser& fc) {
                             auto f = fc.getResult();
                             if (f == juce::File()) return;
                             f = f.withFileExtension("wav");
                             if (auto e = s.exportMix(f); e.isNotEmpty()) showError(e);
                             else f.startAsProcess();
                         });
}

void MainComponent::saveScreenshot() {   // 원본 180
    if (!pitch.isVisible()) return;
    const auto img = pitch.createComponentSnapshot(pitch.getLocalBounds(), true, 2.0f);
    chooser = std::make_unique<juce::FileChooser>(T("스크린샷 저장"), juce::File::getSpecialLocation(juce::File::userDesktopDirectory)
                                                                       .getChildFile(s.itemName(s.selected).upToLastOccurrenceOf(".", false, false) + ".png"),
                                                  "*.png");
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                         [this, img](const juce::FileChooser& fc) {
                             auto f = fc.getResult();
                             if (f == juce::File()) return;
                             f = f.withFileExtension("png");
                             f.deleteFile();
                             juce::FileOutputStream os(f);
                             if (!os.openedOk() || !juce::PNGImageFormat().writeImageToStream(img, os)) showError(T("파일을 쓸 수 없습니다."));
                             else showError(T("저장했습니다: ") + f.getFileName());
                         });
}

// ---- 프로젝트·트랙 ---------------------------------------------------------------------
void MainComponent::showProjectSettings() {   // 원본 25: 템포·박자·마스터 볼륨
    auto& h = s.project().hdr;
    editDialog = std::make_unique<juce::AlertWindow>(T("프로젝트 설정"), T("샘플링 주파수: ") + juce::String(h.sampFreq) + " Hz",
                                                     juce::MessageBoxIconType::NoIcon, this);
    editDialog->addTextEditor("tempo", juce::String(h.tempo > 0 ? h.tempo : 120.0, 2), T("템포 (BPM)"));
    editDialog->addTextEditor("num", juce::String(h.beatNum > 0 ? h.beatNum : 4), T("박자 (분자)"));
    editDialog->addComboBox("den", {"2", "4", "8", "16"}, T("박자 (분모)"));
    const int den = h.beatDen > 0 ? h.beatDen : 4;
    editDialog->getComboBoxComponent("den")->setSelectedItemIndex(den == 2 ? 0 : den == 8 ? 2 : den == 16 ? 3 : 1, juce::dontSendNotification);
    editDialog->addTextEditor("master", juce::String(toDb(h.masterVolume > 0 ? h.masterVolume : 1.0), 1), T("마스터 볼륨 (dB)"));
    editDialog->addButton(T("확인"), 1, juce::KeyPress(juce::KeyPress::returnKey));
    editDialog->addButton(T("취소"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
    editDialog->enterModalState(true, juce::ModalCallbackFunction::create([this](int r) {
        if (r != 1 || !editDialog) { editDialog.reset(); return; }
        const double tempo = editDialog->getTextEditorContents("tempo").getDoubleValue();
        const int num = juce::jlimit(1, 32, editDialog->getTextEditorContents("num").getIntValue());
        static const int dens[4] = {2, 4, 8, 16};
        const int den = dens[juce::jlimit(0, 3, editDialog->getComboBoxComponent("den")->getSelectedItemIndex())];
        const double master = juce::jlimit(0.0, 4.0, fromDb(editDialog->getTextEditorContents("master").getDoubleValue()));
        editDialog.reset();
        {
            const juce::ScopedLock sl(s.lock);
            auto& h = s.project().hdr;
            h.beatNum = num;
            h.beatDen = den;
            h.masterVolume = master;
        }
        if (tempo > 0) s.setTempo(tempo);
        s.markEdited();
        pitch.repaint();
    }), false);
}

void MainComponent::checkPeakLevel() {   // 원본 26 최대 음량 확인
    s.peakLevelAsync([this](double peak, int at) {
        const int fs = juce::jmax(1, s.sampleRate());
        const double sec = (double)at / fs;
        juce::String msg;
        msg << T("최대 음량: ") << juce::String(toDb(peak), 2) << " dB (" << juce::String(peak * 100.0, 1) << " %)\n"
            << T("위치: ") << juce::String((int)(sec / 60)) << ":" << juce::String(std::fmod(sec, 60.0), 3).paddedLeft('0', 6);
        if (peak > 1.0) msg << T("\n\n0 dB 를 넘어 내보낼 때 잘립니다. 마스터 볼륨을 ") << juce::String(toDb(1.0 / peak), 2) << T(" dB 만큼 줄이세요.");
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, T("최대 음량 확인"), msg, T("닫기"), this);
        if (at >= 0) s.seek(at);
    });
}

void MainComponent::showTrackSettings() {   // 원본 93
    const auto tsel = timeline.trackSelection();
    vslib::Track* tr = !tsel.empty() && tsel.front() < s.numTracks() ? &s.project().tracks[tsel.front()] : s.trackOf(s.selected);
    if (!tr) return;
    editDialog = std::make_unique<juce::AlertWindow>(T("트랙 설정"), juce::String::fromUTF8(tr->name, (int)strnlen(tr->name, sizeof(tr->name))),
                                                     juce::MessageBoxIconType::NoIcon, this);
    editDialog->addTextEditor("name", juce::String::fromUTF8(tr->name, (int)strnlen(tr->name, sizeof(tr->name))), T("이름"));
    editDialog->addTextEditor("vol", juce::String(toDb(tr->volume), 1), T("볼륨 (dB)"));
    editDialog->addTextEditor("pan", juce::String(juce::roundToInt(tr->pan * 100.0)), T("팬 (-100 왼쪽 .. 100 오른쪽)"));
    const juce::StringArray offOn{T("끔"), T("켬")};
    editDialog->addComboBox("mute", offOn, T("음소거"));
    editDialog->addComboBox("solo", offOn, T("솔로"));
    editDialog->addComboBox("inv", offOn, T("위상 반전"));
    editDialog->getComboBoxComponent("mute")->setSelectedItemIndex(tr->mute ? 1 : 0, juce::dontSendNotification);
    editDialog->getComboBoxComponent("solo")->setSelectedItemIndex(tr->solo ? 1 : 0, juce::dontSendNotification);
    editDialog->getComboBoxComponent("inv")->setSelectedItemIndex(tr->invPhase ? 1 : 0, juce::dontSendNotification);
    editDialog->addButton(T("확인"), 1, juce::KeyPress(juce::KeyPress::returnKey));
    editDialog->addButton(T("취소"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
    const int tIdx = (int)(tr - &s.project().tracks[0]);
    editDialog->enterModalState(true, juce::ModalCallbackFunction::create([this, tIdx](int r) {
        if (r != 1 || !editDialog || tIdx >= s.numTracks()) { editDialog.reset(); return; }
        const auto name = editDialog->getTextEditorContents("name").toStdString();
        const double vol = juce::jlimit(0.0, 4.0, fromDb(editDialog->getTextEditorContents("vol").getDoubleValue()));
        const double pan = juce::jlimit(-1.0, 1.0, editDialog->getTextEditorContents("pan").getDoubleValue() / 100.0);
        const int mute = editDialog->getComboBoxComponent("mute")->getSelectedItemIndex();
        const int solo = editDialog->getComboBoxComponent("solo")->getSelectedItemIndex();
        const int inv = editDialog->getComboBoxComponent("inv")->getSelectedItemIndex();
        editDialog.reset();
        {
            const juce::ScopedLock sl(s.lock);
            auto* tr = &s.project().tracks[tIdx];
            std::memset(tr->name, 0, sizeof(tr->name));
            std::memcpy(tr->name, name.data(), juce::jmin(name.size(), sizeof(tr->name) - 1));
            tr->volume = vol;
            tr->pan = pan;
            tr->mute = mute;
            tr->solo = solo;
            tr->invPhase = inv;
        }
        s.markEdited();
    }), false);
}

void MainComponent::exportSelectedTrack() {   // 원본 95
    if (!s.item(s.selected)) return;
    const int track = s.project().prjItems[s.selected].track;
    chooser = std::make_unique<juce::FileChooser>(T("트랙 내보내기"), juce::File(), "*.wav");
    chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                         [this, track](const juce::FileChooser& fc) {
                             auto f = fc.getResult();
                             if (f == juce::File()) return;
                             f = f.withFileExtension("wav");
                             if (auto e = s.exportTrack(track, f); e.isNotEmpty()) showError(e);
                             else showError(T("저장했습니다: ") + f.getFileName());
                         });
}

void MainComponent::exportByTrack() {   // 원본 96: 트랙마다 WAV 하나
    if (s.numItems() == 0) return;
    chooser = std::make_unique<juce::FileChooser>(T("트랙별로 내보낼 폴더"), juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                         [this](const juce::FileChooser& fc) {
                             const auto dir = fc.getResult();
                             if (!dir.isDirectory()) return;
                             const auto base = s.projectFile.existsAsFile() ? s.projectFile.getFileNameWithoutExtension() : juce::String("mix");
                             int done = 0;
                             juce::String err;
                             std::vector<int> tracks;
                             for (int i = 0; i < s.numItems(); ++i) {
                                 const int t = s.project().prjItems[i].track;
                                 if (std::find(tracks.begin(), tracks.end(), t) == tracks.end()) tracks.push_back(t);
                             }
                             for (int t : tracks) {
                                 const auto& tr = s.project().tracks[t];
                                 auto name = juce::File::createLegalFileName(juce::String::fromUTF8(tr.name, (int)strnlen(tr.name, sizeof(tr.name))));
                                 if (name.isEmpty()) name = "Track" + juce::String(t + 1).paddedLeft('0', 3);
                                 const auto f = dir.getChildFile(base + "_" + name + ".wav");
                                 if (auto e = s.exportTrack(t, f); e.isNotEmpty()) err = e;
                                 else ++done;
                             }
                             if (err.isNotEmpty()) showError(err);
                             else { showError(juce::String(done) + T("개 트랙을 내보냈습니다.")); dir.revealToUser(); }
                         });
}

// ---- 아이템 ----------------------------------------------------------------------
void MainComponent::showReanalyzeDialog() {   // 원본 114: 피치 탐색 범위를 바꿔 다시 분석
    auto* it = s.item(s.selected);
    if (!it) return;
    juce::StringArray notes;
    for (int n = 12; n <= 120; ++n) notes.add(midiName(n));
    editDialog = std::make_unique<juce::AlertWindow>(T("피치 다시 분석"),
                                                     T("피치를 찾을 음역을 고릅니다. 피치 편집은 지워지고 다른 편집 값은 남습니다."),
                                                     juce::MessageBoxIconType::NoIcon, this);
    const int lo = it->hdr.pitchLow > 0 ? it->hdr.pitchLow : 24;
    const int hi = lo + (it->hdr.pitchWidth > 0 ? it->hdr.pitchWidth : 84);
    editDialog->addComboBox("lo", notes, T("가장 낮은 음"));
    editDialog->addComboBox("hi", notes, T("가장 높은 음"));
    editDialog->getComboBoxComponent("lo")->setSelectedItemIndex(juce::jlimit(0, notes.size() - 1, lo - 12), juce::dontSendNotification);
    editDialog->getComboBoxComponent("hi")->setSelectedItemIndex(juce::jlimit(0, notes.size() - 1, hi - 12), juce::dontSendNotification);
    editDialog->addButton(T("분석"), 1, juce::KeyPress(juce::KeyPress::returnKey));
    editDialog->addButton(T("취소"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
    const int idx = s.selected;
    editDialog->enterModalState(true, juce::ModalCallbackFunction::create([this, idx](int r) {
        if (r != 1 || !editDialog) { editDialog.reset(); return; }
        int a = 12 + editDialog->getComboBoxComponent("lo")->getSelectedItemIndex();
        int b = 12 + editDialog->getComboBoxComponent("hi")->getSelectedItemIndex();
        editDialog.reset();
        if (a > b) std::swap(a, b);
        if (b - a < 12) { showError(T("음역은 한 옥타브 이상이어야 합니다.")); return; }
        s.reanalyzePitchAsync(idx, a, b, [this](juce::String e) {
            if (e.isNotEmpty()) showError(e);
            pitch.refreshView();
            refresh();
        });
    }), false);
}

// ---- 옵션·도움말 ---------------------------------------------------------------------
void MainComponent::showShortcuts() {
    // 메뉴를 돌며 지금 걸린 단축키를 모은다 (단축키 설정에서 바꾼 것 포함)
    juce::String t;
    std::set<int> seen;
    const auto names = getMenuBarNames();
    std::function<void(const juce::PopupMenu&, const juce::String&)> walk = [&](const juce::PopupMenu& m, const juce::String& path) {
        for (juce::PopupMenu::MenuItemIterator it(m); it.next();) {
            const auto& i = it.getItem();
            if (i.subMenu) { walk(*i.subMenu, path + " > " + i.text); continue; }
            if (i.itemID <= 0 || seen.count(i.itemID)) continue;
            seen.insert(i.itemID);
            if (auto f = shortcuts.find(i.itemID); f != shortcuts.end())
                t << f->second.getTextDescriptionWithIcons() << "   " << path << " > " << i.text << "\n";
        }
    };
    for (int k = 0; k < names.size(); ++k) walk(getMenuForIndex(k, names[k]), names[k]);
    t << T("\n같은 키라도 타임라인과 편집 화면, 편집 대상(피치·볼륨…)에 따라 다른 명령이 됩니다 (원본과 같음).\n")
      << T("Space  재생 / 정지,  ← →  재생 위치 이동\n")
      << T("편집 화면: S / D / L / N 도구,  1~9 편집 대상,  F 전체 보기,  + / - 확대,  ↑↓ 선택 구간 옮기기,  Esc 선택 해제\n")
      << T("타임라인: E / R 도구,  Enter 아이템 편집\n")
      << cmdKey("Shift+E") << T("  WAV 내보내기,  ") << cmdKey("I") << T("  오디오 추가,  ") << cmdKey("[ / ]") << T("  이전 / 다음 아이템,  ") << cmdKey(",") << T("  환경 설정");
    auto* ed = new juce::TextEditor();
    ed->setMultiLine(true);
    ed->setReadOnly(true);
    ed->setScrollbarsShown(true);
    ed->setFont(font(14.0f));
    ed->setText(t, false);
    ed->setSize(720, 520);
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned(ed);
    o.dialogTitle = T("단축키 목록");
    o.componentToCentreAround = this;
    o.dialogBackgroundColour = col::bg;
    o.resizable = true;
    o.useNativeTitleBar = true;
    o.launchAsync();
}

void MainComponent::showAbout() {
    juce::String t;
    t << "VocalShifter Mac " << juce::JUCEApplication::getInstance()->getApplicationVersion() << "\n\n"
      << T("VocalShifter LE 3.47 (ackiesound) 의 기능을 macOS (Apple Silicon) 에서 쓰려고 개인용으로 옮긴 프로그램입니다.\n")
      << T("배포하지 않습니다. 원본 프로그램과 vslib 의 저작권은 원작자에게 있습니다.");
    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, T("정보"), t, T("닫기"), this);
}
