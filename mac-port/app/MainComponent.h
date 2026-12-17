#pragma once
// 메인 화면 (Open WebUI 풍): 왼쪽 사이드바(프로젝트·트랙), 위 막대(합성 방식·저장·내보내기),
// 가운데 피치 편집 화면 또는 첫 화면, 아래 떠 있는 둥근 조작 막대(도구·재생).
#include <juce_gui_extra/juce_gui_extra.h>
#include "EditOps.h"
#include "PitchEditor.h"
#include "Session.h"
#include "Theme.h"

class MainComponent : public juce::Component,
                      public juce::FileDragAndDropTarget,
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
    juce::Rectangle<int> contentArea() const;
    juce::Rectangle<int> composerArea() const;
    std::vector<juce::Rectangle<int>> suggestionCards() const;

    ui::LookAndFeel laf;
    Session s;
    PitchEditor pitch{s};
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

    static constexpr int kSidebarW = 260, kTopH = 56;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};
