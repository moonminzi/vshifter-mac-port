#pragma once
// 메인 화면 (Open WebUI 풍): 왼쪽 사이드바(프로젝트·트랙), 위 막대(합성 방식·저장·내보내기),
// 가운데 피치 편집 화면 또는 첫 화면, 아래 떠 있는 둥근 조작 막대(도구·재생).
#include <juce_gui_extra/juce_gui_extra.h>
#include "EditOps.h"
#include "PitchEditor.h"
#include "Session.h"
#include "Theme.h"
#include "TimelineView.h"
#include <map>

class MainComponent : public juce::Component,
                      public juce::FileDragAndDropTarget,
                      public juce::MenuBarModel,
                      private juce::ChangeListener,
                      private juce::Timer {
public:
    // withAudio=false: 화면 캡처용 (오디오 장치를 열지 않는다)
    explicit MainComponent(bool withAudio = true);
    ~MainComponent() override;

    Session& session() { return s; }
    PitchEditor& editor() { return pitch; }
    void refresh();

    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void mouseUp(const juce::MouseEvent&) override;

    bool isInterestedInFileDrag(const juce::StringArray&) override;
    void fileDragEnter(const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit(const juce::StringArray&) override { dragOver = false; repaint(); }
    void filesDropped(const juce::StringArray&, int, int) override;

    // 원본 주 창 메뉴 (파일·편집·보기·재생·프로젝트·트랙·아이템·옵션·도움말). AppMenu.cpp
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex(int index, const juce::String& name) override;
    void menuItemSelected(int id, int) override;

private:
    class TrackRow;
    class Sidebar;
    class Composer;
    class TrackPanel;
    class VibratoPanel;

    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void addAudio();
    void openProject();
    void save(bool as);
    void exportMix();
    void showAudioSettings();
    void showError(const juce::String& msg);
    void updateToolButtons();
    void showTrackPanel(int index, juce::Component& anchor);
    void showVibratoPanel(juce::Component& anchor);
    void showEditMenu();
    void runEditCommand(int id);
    void showItemMenu();
    void runFileCommand(int id);
    void applyCommandResult(int id, editops::Context& c);
    void showCommandResult(int id, const editops::Context& c);
    editops::Context makeEditContext();
    // AppMenu.cpp
    void runAppCommand(int id);
    void loadSettings();
    void saveSettings();
    void confirmDiscard(std::function<void()> then);
    void openProjectFile(const juce::File& f);
    void exportMixAndOpen();
    void saveScreenshot();
    void showProjectSettings();
    void showTrackSettings();
    void exportSelectedTrack();
    void exportByTrack();
    void checkPeakLevel();
    void showReanalyzeDialog();
    void showPreferences();
    void showShortcuts();
    void showAbout();
    void showMenuPopup();
    void showAdvancedSettings();     // 원본 28
    void showColourSettings();       // 원본 30
    void showShortcutEditor();       // 원본 31
    void showScrollSettings();       // 원본 32
    void openVolumeControl();        // 원본 33
    void applyViewSettings();
    void loadMoreSettings();
    void saveMoreSettings();
    // 타임라인·편집 탭 (MainTimeline.cpp)
    void setupTimeline();
    void openTab(int itemIndex);
    void closeTabs(int command, int tab);   // 117 이 탭 118 다른 탭 119 왼쪽 120 오른쪽 121 모두
    void selectTab(int tab);
    void syncTabs();
    int itemOfId(int id) const;
    int currentTab() const;
    void showTimelineMenu(juce::Point<int> screen, int item, int track);
    void runTimelineCommand(int id);
    void seekBy(double seconds);
    bool runShortcut(const juce::KeyPress& k);
    bool shortcutActive(int id);              // 원본처럼 주 창(타임라인)·편집 창·편집 대상에 따라 단축키를 가른다
    bool shortcutContextIsEditor();
    void setDefaultShortcuts(int fromVer = 0);               // 원본 f0028 기본 단축키
    void decorateShortcuts(juce::PopupMenu&); // 메뉴 옆에 지금 단축키 표시
    void addTimelineItems(juce::PopupMenu& m, int part);   // 0 트랙 1 아이템 2 보기 3 재생 4 편집 창 보기
    juce::Rectangle<int> contentArea() const;
    juce::Rectangle<int> composerArea() const;
    std::vector<juce::Rectangle<int>> suggestionCards() const;

    ui::LookAndFeel laf;
    Session s;
    PitchEditor pitch{s};
    TimelineView timeline{s};
    EditTabBar tabBar;
    std::vector<int> tabIds;          // 열린 편집 탭 (PrjItem.id)
    int timelineH = 220, timelineHDown = 220;
    bool showTimeline = true, syncScroll = true;
    int lastNumItems = 0;
    int seekMs = 3000;                // 원본 설정: 시크 시간
    int lastPitchW = 0;
    bool fitTimelinePending = false;
    std::map<int, juce::KeyPress> shortcuts;   // 원본 31: 명령 번호 → 단축키 (사용자 설정)
    juce::String backgroundFile;
    bool clearPit = true;
    bool relativePaths = false;       // 확장 설정: 오디오 경로를 상대 경로로             // 원본 설정 [편집]: *PIT 를 고치면 PIT 도 초기화
    std::unique_ptr<Sidebar> sidebar;
    std::unique_ptr<Composer> composer;

    ui::IconButton sidebarToggle{ui::T("사이드바"), ui::icon::sidebar()};
    juce::ComboBox synthBox, paramBox;
    juce::TextButton saveButton, exportButton, metroButton, editButton, itemButton;
    juce::Slider tempoSlider;

    bool sidebarOpen = true;
    bool dragOver = false;
    juce::String toast;
    juce::uint32 toastUntil = 0;
    float spin = 0.0f;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<juce::AlertWindow> editDialog;
    std::unique_ptr<juce::PropertiesFile> settings;
    juce::RecentlyOpenedFilesList recent;
    juce::File lastProjectFile;
    juce::TextButton menuButton;   // 맥이 아닌 곳: 메뉴를 한 버튼에
    bool macMenu = false;

    static constexpr int kSidebarW = 260, kTopH = 56;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};
