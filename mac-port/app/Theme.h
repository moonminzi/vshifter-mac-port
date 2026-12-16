#pragma once
// 디자인 체계: 무채색 어두운 바탕, 얇은 테두리, 둥근 모서리, 강조색 하나.
#include <juce_gui_extra/juce_gui_extra.h>

namespace ui {

inline juce::String T(const char* utf8) { return juce::String::fromUTF8(utf8); }

namespace col {
inline const juce::Colour bg      {0xff0d0d0d};  // 본문
inline const juce::Colour sidebar {0xff171717};
inline const juce::Colour panel   {0xff141414};  // 편집 화면
inline const juce::Colour raised  {0xff1f1f1f};  // 카드·입력 막대
inline const juce::Colour hover   {0xff2a2a2a};
inline const juce::Colour active  {0xff303030};
inline const juce::Colour border  {0x1affffff};  // 흰색 10%
inline const juce::Colour text    {0xffececec};
inline const juce::Colour muted   {0xff9b9b9b};
inline const juce::Colour faint   {0xff5f5f5f};
inline const juce::Colour accent  {0xff7cc4ff};  // 편집한 피치
inline const juce::Colour accent2 {0xffb99cff};  // 노트
inline const juce::Colour danger  {0xffff7b72};
}

juce::Font font(float height, bool bold = false);
juce::Font mono(float height);

// 선 아이콘 (24×24 좌표, 획으로 그린다)
namespace icon {
juce::Path play();
juce::Path pause();
juce::Path plus();
juce::Path folder();
juce::Path music();
juce::Path pencil();
juce::Path cursor();
juce::Path undo();
juce::Path redo();
juce::Path save();
juce::Path upload();
juce::Path sidebar();
juce::Path settings();
juce::Path wand();
juce::Path reset();
juce::Path rewind();
juce::Path mute();
juce::Path speaker();
juce::Path chevronDown();
}
void strokeIcon(juce::Graphics& g, const juce::Path& p, juce::Rectangle<float> area, juce::Colour c,
                float thickness = 1.6f);
bool isFilledIcon(const juce::Path& p);

// 아이콘 버튼: 둥근 hover 배경, 선택 상태 표시
class IconButton : public juce::Button {
public:
    IconButton(const juce::String& tooltip, juce::Path icon);
    void setIcon(juce::Path p) { path = std::move(p); repaint(); }
    void paintButton(juce::Graphics&, bool highlighted, bool down) override;
    // 흰 원 버튼 (Open WebUI 보내기 버튼처럼)
    bool primaryCircle = false;
    juce::String label;   // 비어 있지 않으면 아이콘 옆에 글자
private:
    juce::Path path;
};

class LookAndFeel : public juce::LookAndFeel_V4 {
public:
    LookAndFeel();
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool, bool) override;
    juce::Font getTextButtonFont(juce::TextButton&, int) override;
    void drawComboBox(juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground(juce::Graphics&, int, int) override;
    void drawTooltip(juce::Graphics&, const juce::String&, int, int) override;
    juce::Rectangle<int> getTooltipBounds(const juce::String&, juce::Point<int>, juce::Rectangle<int>) override;
};

// 버튼 종류: "primary"(흰 바탕), "ghost"(투명, 왼쪽 정렬), "chip"(테두리 알약)
inline void setVariant(juce::Button& b, const char* v) { b.getProperties().set("variant", v); }

} // namespace ui
