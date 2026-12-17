#include "Theme.h"

namespace ui {

juce::Font font(float height, bool bold) {
    return juce::Font(juce::FontOptions(height, bold ? juce::Font::bold : juce::Font::plain));
}
juce::Font mono(float height) {
    return juce::Font(juce::FontOptions("Menlo", height, juce::Font::plain));
}

namespace icon {
using juce::Path;
static Path box() { Path p; p.startNewSubPath(0, 0); p.startNewSubPath(24, 24); return p; }  // 크기 기준점

Path play() { Path p; p.addTriangle(8, 5, 8, 19, 19, 12); return p; }
Path pause() { Path p; p.addRoundedRectangle(6.5f, 5, 4, 14, 1); p.addRoundedRectangle(13.5f, 5, 4, 14, 1); return p; }
Path plus() { Path p = box(); p.startNewSubPath(12, 5); p.lineTo(12, 19); p.startNewSubPath(5, 12); p.lineTo(19, 12); return p; }
Path folder() {
    Path p = box();
    p.startNewSubPath(3, 7); p.lineTo(3, 18); p.quadraticTo(3, 19.5f, 4.5f, 19.5f); p.lineTo(19.5f, 19.5f);
    p.quadraticTo(21, 19.5f, 21, 18); p.lineTo(21, 9.5f); p.quadraticTo(21, 8, 19.5f, 8); p.lineTo(12, 8);
    p.lineTo(10, 5.5f); p.lineTo(4.5f, 5.5f); p.quadraticTo(3, 5.5f, 3, 7);
    return p;
}
Path music() {
    Path p = box();
    p.startNewSubPath(9, 17); p.lineTo(9, 6); p.lineTo(19, 4); p.lineTo(19, 15);
    p.addEllipse(4.5f, 15, 4.5f, 4); p.addEllipse(14.5f, 13, 4.5f, 4);
    return p;
}
Path pencil() {
    Path p = box();
    p.startNewSubPath(4, 20); p.lineTo(5, 15.5f); p.lineTo(15.5f, 5); p.lineTo(19, 8.5f); p.lineTo(8.5f, 19);
    p.closeSubPath(); p.startNewSubPath(13, 7.5f); p.lineTo(16.5f, 11);
    return p;
}
Path cursor() {
    Path p = box();
    p.startNewSubPath(6, 4); p.lineTo(6, 19); p.lineTo(10, 15); p.lineTo(13, 21); p.lineTo(15.5f, 20);
    p.lineTo(12.5f, 14); p.lineTo(18, 14); p.closeSubPath();
    return p;
}
Path undo() {
    Path p = box();
    p.startNewSubPath(9, 14); p.lineTo(4, 9); p.lineTo(9, 4);
    p.startNewSubPath(4, 9); p.lineTo(14.5f, 9); p.cubicTo(18, 9, 20.5f, 11.5f, 20.5f, 14.5f);
    p.cubicTo(20.5f, 17.5f, 18, 20, 14.5f, 20); p.lineTo(11, 20);
    return p;
}
Path redo() { Path p = undo(); p.applyTransform(juce::AffineTransform::scale(-1, 1).translated(24, 0)); return p; }
Path save() {
    Path p = box();
    p.startNewSubPath(12, 4); p.lineTo(12, 15); p.startNewSubPath(7.5f, 10.5f); p.lineTo(12, 15); p.lineTo(16.5f, 10.5f);
    p.startNewSubPath(4, 15); p.lineTo(4, 19); p.lineTo(20, 19); p.lineTo(20, 15);
    return p;
}
Path upload() {
    Path p = box();
    p.startNewSubPath(12, 15); p.lineTo(12, 4); p.startNewSubPath(7.5f, 8.5f); p.lineTo(12, 4); p.lineTo(16.5f, 8.5f);
    p.startNewSubPath(4, 15); p.lineTo(4, 19); p.lineTo(20, 19); p.lineTo(20, 15);
    return p;
}
Path sidebar() {
    Path p = box();
    p.addRoundedRectangle(3.5f, 4.5f, 17, 15, 2.5f);
    p.startNewSubPath(9.5f, 4.5f); p.lineTo(9.5f, 19.5f);
    return p;
}
Path settings() {
    Path p = box();
    for (int k = 0; k < 3; ++k) {
        const float y = 6.0f + k * 6.0f, x = k == 1 ? 15.0f : 9.0f;
        p.startNewSubPath(4, y); p.lineTo(20, y);
        p.addEllipse(x - 2, y - 2, 4, 4);
    }
    return p;
}
Path wand() {
    Path p = box();
    p.startNewSubPath(4, 20); p.lineTo(15, 9);
    p.startNewSubPath(17, 3); p.lineTo(17, 7); p.startNewSubPath(15, 5); p.lineTo(19, 5);
    p.startNewSubPath(20, 10); p.lineTo(20, 13); p.startNewSubPath(18.5f, 11.5f); p.lineTo(21.5f, 11.5f);
    p.startNewSubPath(10, 3); p.lineTo(10, 5.5f); p.startNewSubPath(8.75f, 4.25f); p.lineTo(11.25f, 4.25f);
    return p;
}
Path reset() {
    Path p = box();
    p.startNewSubPath(4, 5); p.lineTo(4, 10); p.lineTo(9, 10);
    p.startNewSubPath(4.5f, 10); p.cubicTo(6, 6, 9, 4, 12.5f, 4); p.cubicTo(17, 4, 20.5f, 7.5f, 20.5f, 12);
    p.cubicTo(20.5f, 16.5f, 17, 20, 12.5f, 20); p.cubicTo(9.5f, 20, 7, 18.5f, 5.5f, 16);
    return p;
}
Path rewind() { Path p; p.addRectangle(5, 5, 2.5f, 14); p.addTriangle(19, 5, 19, 19, 9, 12); return p; }
Path speaker() {
    Path p = box();
    p.startNewSubPath(4, 9.5f); p.lineTo(4, 14.5f); p.lineTo(8, 14.5f); p.lineTo(13, 19); p.lineTo(13, 5);
    p.lineTo(8, 9.5f); p.closeSubPath();
    p.startNewSubPath(16.5f, 9); p.quadraticTo(18.5f, 12, 16.5f, 15);
    return p;
}
Path mute() {
    Path p = box();
    p.startNewSubPath(4, 9.5f); p.lineTo(4, 14.5f); p.lineTo(8, 14.5f); p.lineTo(13, 19); p.lineTo(13, 5);
    p.lineTo(8, 9.5f); p.closeSubPath();
    p.startNewSubPath(16, 9.5f); p.lineTo(21, 14.5f); p.startNewSubPath(21, 9.5f); p.lineTo(16, 14.5f);
    return p;
}
Path chevronDown() { Path p = box(); p.startNewSubPath(7, 10); p.lineTo(12, 15); p.lineTo(17, 10); return p; }
} // namespace icon

bool isFilledIcon(const juce::Path& p) {
    // play·pause·rewind는 채운 도형 (상자 기준점 없음)
    return !p.getBounds().isEmpty() && p.getBounds().getX() > 0.1f;
}

void strokeIcon(juce::Graphics& g, const juce::Path& p, juce::Rectangle<float> area, juce::Colour c, float thickness) {
    const float s = juce::jmin(area.getWidth(), area.getHeight()) / 24.0f;
    const auto t = juce::AffineTransform::scale(s).translated(area.getCentreX() - 12 * s, area.getCentreY() - 12 * s);
    g.setColour(c);
    if (isFilledIcon(p)) g.fillPath(p, t);
    else g.strokePath(p, juce::PathStrokeType(thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
}

IconButton::IconButton(const juce::String& tooltip, juce::Path icon)
    : juce::Button(tooltip), path(std::move(icon)) {
    setTooltip(tooltip);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void IconButton::paintButton(juce::Graphics& g, bool highlighted, bool down) {
    auto r = getLocalBounds().toFloat();
    if (primaryCircle) {
        const float d = juce::jmin(r.getWidth(), r.getHeight());
        auto c = r.withSizeKeepingCentre(d, d);
        g.setColour(isEnabled() ? (down ? col::muted : (highlighted ? juce::Colours::white : col::text)) : col::hover);
        g.fillEllipse(c);
        strokeIcon(g, path, c.reduced(d * 0.27f), isEnabled() ? col::bg : col::faint, 2.0f);
        return;
    }
    const bool on = getToggleState();
    if (on || highlighted || down) {
        g.setColour(on ? col::active : (down ? col::active : col::hover));
        g.fillRoundedRectangle(r.reduced(1), 9.0f);
    }
    const auto ic = (isEnabled() ? (on || highlighted ? col::text : col::muted) : col::faint);
    if (label.isEmpty()) {
        strokeIcon(g, path, r.withSizeKeepingCentre(18, 18), ic);
    } else {
        auto a = r.reduced(10, 0);
        strokeIcon(g, path, a.removeFromLeft(18).withSizeKeepingCentre(17, 17), ic);
        a.removeFromLeft(7);
        g.setColour(isEnabled() ? (on || highlighted ? col::text : col::muted) : col::faint);
        g.setFont(font(14.5f));
        g.drawText(label, a, juce::Justification::centredLeft, true);
    }
}

LookAndFeel::LookAndFeel() : juce::LookAndFeel_V4(juce::LookAndFeel_V4::getDarkColourScheme()) {
    setDefaultSansSerifTypefaceName("Apple SD Gothic Neo");
    setColour(juce::ResizableWindow::backgroundColourId, col::bg);
    setColour(juce::DocumentWindow::backgroundColourId, col::bg);
    setColour(juce::TextButton::buttonColourId, col::raised);
    setColour(juce::TextButton::textColourOffId, col::text);
    setColour(juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour(juce::ComboBox::textColourId, col::text);
    setColour(juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    setColour(juce::ComboBox::arrowColourId, col::muted);
    setColour(juce::PopupMenu::backgroundColourId, col::raised);
    setColour(juce::PopupMenu::textColourId, col::text);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, col::hover);
    setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour(juce::Label::textColourId, col::text);
    setColour(juce::TooltipWindow::backgroundColourId, col::active);
    setColour(juce::TooltipWindow::textColourId, col::text);
    setColour(juce::TooltipWindow::outlineColourId, col::border);
    setColour(juce::ScrollBar::thumbColourId, col::hover);
    setColour(juce::ListBox::backgroundColourId, col::raised);
    setColour(juce::Slider::thumbColourId, col::text);
    setColour(juce::Slider::trackColourId, col::accent);
    setColour(juce::Slider::backgroundColourId, col::hover);
    setColour(juce::Slider::textBoxTextColourId, col::text);
    setColour(juce::Slider::textBoxBackgroundColourId, col::raised);
    setColour(juce::Slider::textBoxOutlineColourId, col::border);
    setColour(juce::ToggleButton::textColourId, col::text);
    setColour(juce::ToggleButton::tickColourId, col::accent);
    setColour(juce::ToggleButton::tickDisabledColourId, col::muted);
    setColour(juce::CaretComponent::caretColourId, col::accent);
    setColour(juce::TextEditor::backgroundColourId, col::raised);
    setColour(juce::TextEditor::textColourId, col::text);
    setColour(juce::TextEditor::outlineColourId, col::border);
}

void LookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&, bool hi, bool down) {
    const auto v = b.getProperties()["variant"].toString();
    auto r = b.getLocalBounds().toFloat().reduced(0.5f);
    const float rad = v == "chip" || v == "primary" ? r.getHeight() * 0.5f : 10.0f;
    if (v == "primary") {
        g.setColour(down ? col::muted : (hi ? juce::Colours::white : col::text));
        g.fillRoundedRectangle(r, rad);
        return;
    }
    if (v == "chip") {
        if (hi || down || b.getToggleState()) { g.setColour(b.getToggleState() ? col::active : col::hover); g.fillRoundedRectangle(r, rad); }
        g.setColour(col::border);
        g.drawRoundedRectangle(r, rad, 1.0f);
        return;
    }
    if (hi || down || b.getToggleState()) {
        g.setColour(down || b.getToggleState() ? col::active : col::hover);
        g.fillRoundedRectangle(r, rad);
    }
}

void LookAndFeel::drawButtonText(juce::Graphics& g, juce::TextButton& b, bool, bool) {
    const auto v = b.getProperties()["variant"].toString();
    g.setFont(getTextButtonFont(b, b.getHeight()));
    g.setColour(v == "primary" ? col::bg : (b.isEnabled() ? col::text : col::faint));
    const auto just = v == "ghost" ? juce::Justification::centredLeft : juce::Justification::centred;
    g.drawText(b.getButtonText(), b.getLocalBounds().reduced(v == "ghost" ? 12 : 14, 0), just, true);
}

juce::Font LookAndFeel::getTextButtonFont(juce::TextButton& b, int) {
    return font(14.0f, b.getProperties()["variant"].toString() == "primary");
}

void LookAndFeel::drawComboBox(juce::Graphics& g, int w, int h, bool down, int, int, int, int, juce::ComboBox& box) {
    auto r = juce::Rectangle<float>(0, 0, (float)w, (float)h).reduced(0.5f);
    if (down || box.isMouseOver(true)) { g.setColour(col::hover); g.fillRoundedRectangle(r, 10.0f); }
    strokeIcon(g, icon::chevronDown(), r.removeFromRight(28).withSizeKeepingCentre(14, 14), col::muted, 2.0f);
}

void LookAndFeel::positionComboBoxText(juce::ComboBox& box, juce::Label& label) {
    label.setBounds(4, 0, box.getWidth() - 30, box.getHeight());
    label.setFont(getComboBoxFont(box));
}

juce::Font LookAndFeel::getComboBoxFont(juce::ComboBox&) { return font(16.0f, true); }
juce::Font LookAndFeel::getPopupMenuFont() { return font(14.5f); }

void LookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int w, int h) {
    g.fillAll(col::raised);
    g.setColour(col::border);
    g.drawRect(0, 0, w, h);
}

void LookAndFeel::drawTooltip(juce::Graphics& g, const juce::String& text, int w, int h) {
    auto r = juce::Rectangle<float>(0, 0, (float)w, (float)h);
    g.setColour(col::active);
    g.fillRoundedRectangle(r, 7.0f);
    g.setColour(col::text);
    g.setFont(font(13.0f));
    g.drawText(text, r, juce::Justification::centred, false);
}

juce::Rectangle<int> LookAndFeel::getTooltipBounds(const juce::String& text, juce::Point<int> pos, juce::Rectangle<int> parent) {
    const int w = (int)juce::GlyphArrangement::getStringWidth(font(13.0f), text) + 18, h = 26;
    return juce::Rectangle<int>(pos.x - w / 2, pos.y + 14, w, h).constrainedWithin(parent);
}

} // namespace ui
