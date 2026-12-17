// 원본 주 창의 트랙 화면(타임라인)과 편집 탭을 메인 화면에 붙인다.
// 메뉴 번호는 10300 + 원본 메뉴 번호 (예: 10392 = 원본 92 "트랙 추가").
#include "MainComponent.h"
#include <algorithm>

using namespace ui;

namespace {
constexpr int O = 10300;   // 원본 번호 → 이 앱 메뉴 번호
enum : int {
    kSwitchWnd = O + 37, kTrackUp = O + 40, kTrackDown = O + 41, kRepeat = O + 58, kMasterTrack = O + 94,
    kTrackMute = O + 97, kTrackSolo = O + 98, kItemHeq = O + 109, kItemProp = O + 110, kItemExportAs = O + 115,
    kSeekBack = O + 42, kStop = O + 43, kPlayStart = O + 44, kPlayPause = O + 45, kSeekFwd = O + 48,
    kPageUp = O + 53, kPageDown = O + 54, kScrollHome = O + 55, kScrollEnd = O + 56,
    kTlZoomIn = O + 49, kTlZoomOut = O + 50, kTlTrackIn = O + 51, kTlTrackOut = O + 52,
    kTlAutoScroll = O + 57, kTlMeasure = O + 61, kTlSecond = O + 62, kTlSnap = O + 63,
    kTlEditTool = O + 65, kTlSelectTool = O + 66, kSnap0 = O + 67,   // ..O+85
    kTrackCut = O + 86, kTrackCopy, kTrackPaste, kTrackDelete, kTrackSelAll, kTrackSelNone, kTrackAdd,
    kItemCut = O + 99, kItemCopy, kItemPaste, kItemDelete, kItemSelAll, kItemSelNone, kItemNext, kItemAdd,
    kItemSettings = O + 107, kItemEq = O + 108, kItemEdit = O + 111,
    kTabClose = O + 117, kTabOthers, kTabLeft, kTabRight, kTabAll,
    kLayerWave = O + 141, kLayerLabels = O + 144, kPopup = O + 145, kShowClip = O + 146, kSyncScroll = O + 162,
    kShowTimeline = O + 200, kTlFit,
};

juce::PopupMenu::Item mi(int id, const juce::String& text, bool enabled = true, bool ticked = false, const juce::String& key = {}) {
    juce::PopupMenu::Item i(text);
    i.itemID = id;
    i.isEnabled = enabled;
    i.isTicked = ticked;
    i.shortcutKeyDescription = key;
    return i;
}
} // namespace

void MainComponent::setupTimeline() {
    addAndMakeVisible(timeline);
    addAndMakeVisible(tabBar);
    timeline.setVisible(false);
    tabBar.setVisible(false);
    timeline.onOpenItem = [this](int i) { s.selected = i; openTab(i); pitch.grabKeyboardFocus(); };
    timeline.onAddAt = [this](int track, double sample) {
        if (track >= s.numTracks()) track = s.addTrack();
        s.addTrackTarget = track;
        s.addOffsetTarget = sample;
        addAudio();
    };
    timeline.onContextMenu = [this](juce::Point<int> p, int item, int track) { showTimelineMenu(localPointToGlobal(timeline.getPosition() + p), item, track); };
    timeline.onSelectionChanged = [this] { timeline.repaint(); };
    timeline.onScrolled = [this](double s0) { if (syncScroll && pitch.isVisible()) pitch.scrollToProjectSample(s0); };
    pitch.onScrolled = [this](double s0) { if (syncScroll && timeline.isVisible()) timeline.setLeftSample(s0); };
    tabBar.onSelect = [this](int k) { selectTab(k); };
    tabBar.onClose = [this](int k) { closeTabs(117, k); };
    tabBar.onMenu = [this](int k, juce::Point<int> p) {
        juce::PopupMenu m;
        m.addItem(kTabClose, T("탭 닫기"));
        m.addItem(kTabOthers, T("다른 탭 닫기"), tabIds.size() > 1);
        m.addItem(kTabLeft, T("왼쪽 탭 닫기"), k > 0);
        m.addItem(kTabRight, T("오른쪽 탭 닫기"), k + 1 < (int)tabIds.size());
        m.addItem(kTabAll, T("모든 탭 닫기"));
        m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({p.x, p.y, 1, 1}),
                        [this, k](int id) { if (id > 0) closeTabs(id - O, k); });
    };
    tabBar.onResize = [this](int dy, bool done) {
        timelineH = juce::jmax(90, timelineHDown + dy);
        if (done) timelineHDown = timelineH;
        resized();
        repaint();
    };
}

int MainComponent::itemOfId(int id) const {
    auto& prj = const_cast<Session&>(s).project();
    for (int i = 0; i < s.numItems(); ++i) if (prj.prjItems[i].id == id) return i;
    return -1;
}

int MainComponent::currentTab() const {
    if (!s.item(s.selected)) return -1;
    const int id = const_cast<Session&>(s).project().prjItems[s.selected].id;
    for (size_t k = 0; k < tabIds.size(); ++k) if (tabIds[k] == id) return (int)k;
    return -1;
}

// 탭 목록을 프로젝트에 맞춘다: 없어진 아이템은 닫고, 고른 아이템은 탭으로 연다
void MainComponent::syncTabs() {
    if (s.numItems() == 0) tabIds.clear();
    for (auto it = timeline.selectedItems.begin(); it != timeline.selectedItems.end();)
        it = *it >= s.numItems() ? timeline.selectedItems.erase(it) : std::next(it);
    for (auto it = timeline.selectedTracks.begin(); it != timeline.selectedTracks.end();)
        it = *it >= s.numTracks() ? timeline.selectedTracks.erase(it) : std::next(it);
    tabIds.erase(std::remove_if(tabIds.begin(), tabIds.end(), [this](int id) { return itemOfId(id) < 0; }), tabIds.end());
    if (lastNumItems == 0 && s.numItems() > 0) {   // 처음 연 프로젝트·오디오: 첫 아이템을 열고 타임라인 전체 보기
        if (!s.item(s.selected)) s.selected = 0;
        fitTimelinePending = true;
    }
    lastNumItems = s.numItems();
    if (s.item(s.selected) && currentTab() < 0) tabIds.push_back(s.project().prjItems[s.selected].id);
    tabBar.names.clear();
    for (int id : tabIds) tabBar.names.add(s.itemName(itemOfId(id)));
    tabBar.current = currentTab();
}

void MainComponent::openTab(int itemIndex) {
    if (!s.item(itemIndex)) return;
    s.selected = itemIndex;
    refresh();
    resized();
}

void MainComponent::selectTab(int k) {
    if (k < 0 || k >= (int)tabIds.size()) return;
    s.selected = itemOfId(tabIds[(size_t)k]);
    refresh();
    pitch.grabKeyboardFocus();
}

void MainComponent::closeTabs(int cmd, int k) {
    if (tabIds.empty()) return;
    if (k < 0) k = juce::jmax(0, currentTab());
    k = juce::jlimit(0, (int)tabIds.size() - 1, k);
    const int keepId = tabIds[(size_t)k];
    switch (cmd) {
    case 117: tabIds.erase(tabIds.begin() + k); break;
    case 118: tabIds = {keepId}; break;
    case 119: tabIds.erase(tabIds.begin(), tabIds.begin() + k); break;
    case 120: tabIds.erase(tabIds.begin() + k + 1, tabIds.end()); break;
    case 121: tabIds.clear(); break;
    default: return;
    }
    if (currentTab() < 0) {   // 보던 탭을 닫았으면 이웃 탭으로, 없으면 편집 화면을 닫는다
        s.selected = tabIds.empty() ? -1 : itemOfId(tabIds[(size_t)juce::jlimit(0, (int)tabIds.size() - 1, cmd == 117 ? k : 0)]);
    }
    refresh();
    resized();
    repaint();
}

void MainComponent::seekBy(double sec) {
    const double fs = juce::jmax(1, s.sampleRate());
    s.seek(juce::jlimit<juce::int64>(0, juce::jmax(0, s.totalSamples()), s.position() + (juce::int64)(sec * fs)));
}

void MainComponent::addTimelineItems(juce::PopupMenu& m, int part) {
    const bool any = s.numItems() > 0, idle = s.busy.isEmpty();
    const bool selItems = !timeline.selectedItems.empty();
    switch (part) {
    case 0:   // 트랙 (원본 86~92)
        m.addItem(mi(kTrackCut, T("트랙 잘라내기"), idle && !timeline.trackSelection().empty()));
        m.addItem(mi(kTrackCopy, T("트랙 복사"), !timeline.trackSelection().empty()));
        m.addItem(mi(kTrackPaste, T("트랙 붙여넣기"), idle && s.hasTrackClip()));
        m.addItem(mi(kTrackDelete, T("트랙 삭제"), idle && !timeline.trackSelection().empty()));
        m.addSeparator();
        m.addItem(mi(kTrackSelAll, T("모든 트랙 선택")));
        m.addItem(mi(kTrackSelNone, T("트랙 선택 해제"), !timeline.selectedTracks.empty()));
        m.addSeparator();
        m.addItem(mi(kTrackAdd, T("트랙 추가"), s.numTracks() < 64));
        m.addItem(mi(kTrackUp, T("선택한 트랙 위로"), idle && !timeline.trackSelection().empty()));
        m.addItem(mi(kTrackDown, T("선택한 트랙 아래로"), idle && !timeline.trackSelection().empty()));
        m.addItem(mi(kTrackMute, T("선택한 트랙 뮤트"), !timeline.trackSelection().empty()));
        m.addItem(mi(kTrackSolo, T("선택한 트랙 솔로"), !timeline.trackSelection().empty()));
        m.addSeparator();
        m.addItem(mi(kMasterTrack, T("마스터 트랙 설정…"), idle));
        break;
    case 1:   // 아이템 (원본 99~106, 111)
        m.addItem(mi(kItemCut, T("아이템 잘라내기"), idle && selItems, false, T("Ctrl+X")));
        m.addItem(mi(kItemCopy, T("아이템 복사"), selItems, false, T("Ctrl+C")));
        m.addItem(mi(kItemPaste, T("아이템 붙여넣기 (재생 위치)"), idle && s.hasItemClip(), false, T("Ctrl+V")));
        m.addItem(mi(kItemDelete, T("아이템 삭제"), idle && selItems, false, "Delete"));
        m.addSeparator();
        m.addItem(mi(kItemSelAll, T("모든 아이템 선택"), any));
        m.addItem(mi(kItemSelNone, T("아이템 선택 해제"), selItems));
        m.addItem(mi(kItemNext, T("다음 아이템 선택"), any));
        m.addSeparator();
        m.addItem(mi(kItemAdd, T("아이템 추가 (선택 트랙, 재생 위치)…"), idle));
        m.addItem(mi(kItemEdit, T("아이템 편집 (탭 열기)"), selItems, false, "Enter"));
        m.addItem(mi(kItemSettings, T("아이템 설정 (타임라인 선택)…"), idle && (selItems || s.item(s.selected))));
        m.addItem(mi(kItemEq, T("아이템 EQ (타임라인 선택)…"), idle && (selItems || s.item(s.selected))));
        m.addItem(mi(kItemHeq, T("아이템 HEQ (타임라인 선택)…"), idle && (selItems || s.item(s.selected))));
        m.addItem(mi(kItemProp, T("아이템 속성 (타임라인 선택)…"), selItems || s.item(s.selected)));
        m.addItem(mi(kItemExportAs, T("아이템 내보내기 (타임라인 선택)…"), idle && (selItems || s.item(s.selected))));
        break;
    case 2: {   // 보기: 타임라인 (원본 49~52, 57, 61~85)
        m.addItem(mi(kShowTimeline, T("타임라인 보기"), true, showTimeline));
        m.addItem(mi(kTlFit, T("타임라인 전체 보기"), any));
        m.addItem(mi(kTlZoomIn, T("타임라인 가로 확대"), any));
        m.addItem(mi(kTlZoomOut, T("타임라인 가로 축소"), any));
        m.addItem(mi(kTlTrackIn, T("트랙 높이 크게"), any));
        m.addItem(mi(kTlTrackOut, T("트랙 높이 작게"), any));
        m.addSeparator();
        m.addItem(mi(kTlEditTool, T("편집 도구 (아이템 옮기기)"), true, timeline.getTool() == TimelineView::Tool::Edit, "E"));
        m.addItem(mi(kTlSelectTool, T("선택 도구 (구간 고르기)"), true, timeline.getTool() == TimelineView::Tool::Select, "R"));
        m.addItem(mi(kTlSnap, T("맞춤 (스냅)"), true, timeline.snap));
        juce::PopupMenu u;
        for (int k = 0; k < 19; ++k) {
            if (k == 7 || k == 13) u.addSeparator();
            u.addItem(mi(kSnap0 + k, T(TimelineView::snapName(k)), true, timeline.snapUnit == k));
        }
        m.addSubMenu(T("맞춤 단위"), u);
        m.addItem(mi(kTlMeasure, T("타임라인 소절 격자"), true, timeline.measureGrid));
        m.addItem(mi(kTlSecond, T("타임라인 초 격자"), true, timeline.secondGrid));
        m.addItem(mi(kTlAutoScroll, T("타임라인 자동 스크롤"), true, timeline.autoScroll));
        m.addSeparator();
        m.addItem(mi(kPageUp, T("한 화면 앞으로 스크롤"), any));
        m.addItem(mi(kPageDown, T("한 화면 뒤로 스크롤"), any));
        m.addItem(mi(kScrollHome, T("처음으로 스크롤"), any));
        m.addItem(mi(kScrollEnd, T("끝으로 스크롤"), any));
        m.addItem(mi(kSwitchWnd, T("타임라인 ↔ 편집 화면 전환"), any));
        break;
    }
    case 3:   // 재생 (원본 42~48)
        m.addItem(mi(kStop, T("정지"), any));
        m.addItem(mi(kPlayStart, T("처음부터 재생"), any));
        m.addItem(mi(kPlayPause, T("재생 / 일시정지"), any));
        m.addItem(mi(kRepeat, T("리피트 재생 (반복 구간)"), true, s.repeat.load()));
        m.addItem(mi(kSeekBack, T("뒤로 ") + juce::String(seekMs / 1000.0, 1) + T("초"), any, false, juce::String::fromUTF8("←")));
        m.addItem(mi(kSeekFwd, T("앞으로 ") + juce::String(seekMs / 1000.0, 1) + T("초"), any, false, juce::String::fromUTF8("→")));
        break;
    case 4: {   // 편집 창 보기 (원본 141/144~146, 162, 117~121)
        const auto& v = pitch.view;
        m.addItem(mi(kLayerWave, T("겹친 아이템의 파형"), v.layers, v.layerWave));
        m.addItem(mi(kLayerLabels, T("겹친 아이템의 라벨"), v.layers, v.layerLabels));
        m.addItem(mi(kPopup, T("커서 값 팝업"), true, v.popup));
        m.addItem(mi(kShowClip, T("클립보드 데이터 표시"), true, v.showClipboard));
        m.addItem(mi(kSyncScroll, T("타임라인과 스크롤 맞추기"), true, syncScroll));
        juce::PopupMenu tabs;
        tabs.addItem(mi(kTabClose, T("탭 닫기"), !tabIds.empty()));
        tabs.addItem(mi(kTabOthers, T("다른 탭 닫기"), tabIds.size() > 1));
        tabs.addItem(mi(kTabLeft, T("왼쪽 탭 닫기"), currentTab() > 0));
        tabs.addItem(mi(kTabRight, T("오른쪽 탭 닫기"), currentTab() >= 0 && currentTab() + 1 < (int)tabIds.size()));
        tabs.addItem(mi(kTabAll, T("모든 탭 닫기"), !tabIds.empty()));
        m.addSubMenu(T("편집 탭"), tabs);
        break;
    }
    default: break;
    }
}

void MainComponent::showTimelineMenu(juce::Point<int> screen, int item, int track) {
    juce::PopupMenu m;
    if (item >= 0) {
        m.addItem(mi(kItemEdit, T("편집 탭 열기")));
        m.addSeparator();
        addTimelineItems(m, 1);
        m.addSeparator();
        m.addItem(mi(10090, T("트랙 설정…")));
    } else {
        if (track >= 0 && track < s.numTracks() && !timeline.selectedTracks.count(track)) timeline.selectedTracks = {track};
        addTimelineItems(m, 0);
        m.addSeparator();
        m.addItem(mi(kItemAdd, T("여기에 오디오 추가…"), s.busy.isEmpty()));
        m.addItem(mi(kItemPaste, T("여기에 붙여넣기"), s.busy.isEmpty() && s.hasItemClip()));
        m.addItem(mi(10090, T("트랙 설정…"), track >= 0 && track < s.numTracks()));
    }
    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screen.x, screen.y, 1, 1}),
                    [this](int id) { if (id > 0) menuItemSelected(id, 0); });
}

void MainComponent::runTimelineCommand(int id) {
    auto& v = pitch.view;
    if (id >= kSnap0 && id <= kSnap0 + 18) { timeline.snapUnit = id - kSnap0; timeline.snap = true; timeline.repaint(); saveSettings(); return; }
    if (id >= kTabClose && id <= kTabAll) { closeTabs(id - O, -1); return; }
    auto afterIndexChange = [this] { timeline.forgetItems(); refresh(); };
    switch (id) {
    case kSeekBack: seekBy(-seekMs / 1000.0); break;
    case kStop: s.pause(); break;
    case kPlayStart: s.seek(0); s.play(); break;
    case kPlayPause: s.togglePlay(); break;
    case kPageUp: case kPageDown: case kScrollHome: case kScrollEnd: {
        const bool ide = shortcutContextIsEditor();
        if (id == kPageUp || id == kPageDown) {
            const int dir = id == kPageUp ? -1 : 1;
            ide ? pitch.scrollPage(dir) : timeline.scrollPage(dir);
        } else {
            ide ? pitch.scrollToEdge(id == kScrollEnd) : timeline.scrollToEdge(id == kScrollEnd);
        }
        break;
    }
    case kSwitchWnd:
        if (timeline.hasKeyboardFocus(true) && pitch.isVisible()) pitch.grabKeyboardFocus();
        else if (timeline.isVisible()) timeline.grabKeyboardFocus();
        break;
    case kItemSettings: case kItemEq: case kItemHeq: case kItemProp: case kItemExportAs: {
        const int it = timeline.selectedItems.empty() ? s.selected : *timeline.selectedItems.begin();
        if (!s.item(it)) break;
        if (it != s.selected) openTab(it);
        runEditCommand(id == kItemSettings ? 168 : id == kItemEq ? 169 : id == kItemHeq ? 170 : id == kItemProp ? 171 : 184);
        break;
    }
    case kTrackUp: case kTrackDown: {
        const auto moved = s.moveTracks(timeline.trackSelection(), id == kTrackUp ? -1 : 1);
        timeline.selectedTracks = std::set<int>(moved.begin(), moved.end());
        refresh();
        break;
    }
    case kTrackMute: case kTrackSolo: {
        const auto tr = timeline.trackSelection();
        if (tr.empty()) break;
        auto& p = s.project();
        const bool on = id == kTrackMute ? p.tracks[(size_t)tr[0]].mute == 0 : p.tracks[(size_t)tr[0]].solo == 0;
        {
            const juce::ScopedLock sl(s.lock);
            for (int t : tr) (id == kTrackMute ? p.tracks[(size_t)t].mute : p.tracks[(size_t)t].solo) = on ? 1 : 0;
        }
        s.refreshAhead();
        refresh();
        break;
    }
    case kRepeat: s.repeat = !s.repeat.load(); s.refreshAhead(); saveSettings(); break;
    case kMasterTrack: showProjectSettings(); break;
    case kSeekFwd: seekBy(seekMs / 1000.0); break;
    case kTlZoomIn: timeline.zoomBy(1.5); break;
    case kTlZoomOut: timeline.zoomBy(1.0 / 1.5); break;
    case kTlTrackIn: timeline.zoomTracks(1.25); break;
    case kTlTrackOut: timeline.zoomTracks(0.8); break;
    case kTlFit: timeline.zoomFit(); break;
    case kTlAutoScroll: timeline.autoScroll = !timeline.autoScroll; saveSettings(); break;
    case kTlMeasure: timeline.measureGrid = !timeline.measureGrid; timeline.repaint(); saveSettings(); break;
    case kTlSecond: timeline.secondGrid = !timeline.secondGrid; timeline.repaint(); saveSettings(); break;
    case kTlSnap: timeline.snap = !timeline.snap; timeline.repaint(); saveSettings(); break;
    case kTlEditTool: timeline.setTool(TimelineView::Tool::Edit); break;
    case kTlSelectTool: timeline.setTool(TimelineView::Tool::Select); break;
    case kShowTimeline: showTimeline = !showTimeline; refresh(); resized(); repaint(); saveSettings(); break;
    case kTrackCopy: s.copyTracks(timeline.trackSelection()); break;
    case kTrackCut:
    case kTrackDelete: {
        const auto tr = timeline.trackSelection();
        if (tr.empty()) break;
        if (id == kTrackCut) s.copyTracks(tr);
        auto go = [this, tr] { s.removeTracks(tr); timeline.selectedTracks.clear(); timeline.forgetItems(); refresh(); };
        if (id == kTrackCut) { go(); break; }
        juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::QuestionIcon, T("트랙 삭제"),
                                           juce::String((int)tr.size()) + T("개 트랙과 그 위의 아이템을 지울까요? 되돌릴 수 없습니다."), T("지우기"),
                                           T("취소"), this, juce::ModalCallbackFunction::create([go](int r) { if (r == 1) go(); }));
        break;
    }
    case kTrackPaste:
        if (auto e = s.pasteTracks(); e.isNotEmpty()) showError(e);
        refresh();
        break;
    case kTrackSelAll: timeline.selectAllTracks(); break;
    case kTrackSelNone: timeline.selectedTracks.clear(); timeline.repaint(); break;
    case kTrackAdd: {
        const int t = s.addTrack();
        if (t < 0) showError(T("트랙을 더 만들 수 없습니다 (최대 64)"));
        else timeline.selectedTracks = {t};
        refresh();
        break;
    }
    case kItemCopy: s.copyItems(timeline.itemSelection()); break;
    case kItemCut:
        s.copyItems(timeline.itemSelection());
        s.removeItems(timeline.itemSelection());
        afterIndexChange();
        break;
    case kItemDelete: {
        const auto items = timeline.itemSelection();
        if (items.empty()) break;
        juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::QuestionIcon, T("아이템 삭제"),
                                           juce::String((int)items.size()) + T("개 아이템을 지울까요? 되돌릴 수 없습니다."), T("지우기"), T("취소"), this,
                                           juce::ModalCallbackFunction::create([this, items, afterIndexChange](int r) {
                                               if (r == 1) { s.removeItems(items); afterIndexChange(); }
                                           }));
        break;
    }
    case kItemPaste:
        if (auto e = s.pasteItems(timeline.focusTrack(), (double)s.position()); e.isNotEmpty()) showError(e);
        refresh();
        break;
    case kItemSelAll: timeline.selectAllItems(); break;
    case kItemSelNone: timeline.selectNone(); break;
    case kItemNext: {
        const int n = s.numItems();
        if (n == 0) break;
        const int cur = timeline.selectedItems.empty() ? -1 : *timeline.selectedItems.rbegin();
        timeline.selectedItems = {(cur + 1) % n};
        timeline.repaint();
        break;
    }
    case kItemAdd:
        s.addTrackTarget = timeline.focusTrack();
        s.addOffsetTarget = (double)s.position();
        addAudio();
        break;
    case kItemEdit:
        if (!timeline.selectedItems.empty()) openTab(*timeline.selectedItems.begin());
        break;
    case kLayerWave: v.layerWave = !v.layerWave; pitch.repaint(); saveSettings(); break;
    case kLayerLabels: v.layerLabels = !v.layerLabels; pitch.repaint(); saveSettings(); break;
    case kPopup: v.popup = !v.popup; pitch.repaint(); saveSettings(); break;
    case kShowClip: v.showClipboard = !v.showClipboard; pitch.repaint(); saveSettings(); break;
    case kSyncScroll: syncScroll = !syncScroll; saveSettings(); break;
    default: break;
    }
}
