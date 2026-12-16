#pragma once
#include <juce_gui_extra/juce_gui_extra.h>

// 임시 메인 화면. 엔진이 연결되면 트랙 뷰·피치 편집 뷰로 교체한다.
class MainComponent : public juce::Component {
public:
    MainComponent();
    void paint(juce::Graphics&) override;
    void resized() override;

private:
    juce::Label status;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainComponent)
};
