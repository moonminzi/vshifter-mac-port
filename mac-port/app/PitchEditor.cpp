#include "PitchEditor.h"
#include "Theme.h"

#include <cmath>

using namespace ui;

namespace {
bool isBlackKey(int midi) { const int k = ((midi % 12) + 12) % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }
juce::String noteName(int midi) {
    static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return juce::String(names[((midi % 12) + 12) % 12]) + juce::String(midi / 12 - 1);
}
int16_t clampCent(double c) { return (int16_t)juce::jlimit(0, 12700, (int)std::lround(c)); }
} // namespace

PitchEditor::PitchEditor(Session& session) : s(session) {
    setWantsKeyboardFocus(true);
    updateCursor();
    startTimerHz(30);
}

PitchEditor::~PitchEditor() { stopTimer(); }

void PitchEditor::setItem(int index) {
    if (index == item) return;
    item = index;
    selStart = selEnd = 0;
    fitView();
}

juce::Rectangle<float> PitchEditor::plot() const {
    auto r = getLocalBounds().toFloat();
    r.removeFromLeft(kKeysW);
    r.removeFromTop(kRulerH);
    return r;
}

float PitchEditor::xOf(double frame) const { return plot().getX() + (float)((frame - frameLeft) * pxPerFrame); }
double PitchEditor::frameAt(float x) const { return frameLeft + (x - plot().getX()) / pxPerFrame; }
float PitchEditor::yOf(double cent) const { return plot().getY() + (float)((centTop - cent) * pxPerCent); }
double PitchEditor::centAt(float y) const { return centTop - (y - plot().getY()) / pxPerCent; }

void PitchEditor::fitView() {
    auto* it = cur();
    const auto p = plot();
    if (!it || p.getWidth() < 10 || p.getHeight() < 10) { repaint(); return; }
    const int n = juce::jmax(1, (int)it->ctrl.size());
    pxPerFrame = juce::jlimit(0.02, 24.0, (double)p.getWidth() / n);
    frameLeft = 0.0;
    int lo = 99999, hi = -1;
    for (const auto& c : it->ctrl)
        if (c.fixOrg == 0 && c.pitOrg > 0) { lo = juce::jmin(lo, (int)c.pitOrg); hi = juce::jmax(hi, (int)c.pitOrg); }
    if (hi < 0) { lo = 4800; hi = 7200; }
    lo -= 500; hi += 500;
    pxPerCent = juce::jlimit(0.03, 2.0, (double)(p.getHeight() - kWaveH * 0.6f) / (hi - lo));
    centTop = hi;
    repaint();
}

void PitchEditor::clampView() {
    auto* it = cur();
    const auto p = plot();
    const double n = it ? (double)it->ctrl.size() : 0.0;
    const double visF = p.getWidth() / pxPerFrame;
    frameLeft = juce::jlimit(-visF * 0.25, juce::jmax(0.0, n - visF * 0.75), frameLeft);
    const double visC = p.getHeight() / pxPerCent;
    centTop = juce::jlimit(visC, 12700.0, centTop);
}

void PitchEditor::zoomTime(double factor, float aroundX) {
    const double f = frameAt(aroundX);
    pxPerFrame = juce::jlimit(0.02, 24.0, pxPerFrame * factor);
    frameLeft = f - (aroundX - plot().getX()) / pxPerFrame;
    clampView();
    repaint();
}

double PitchEditor::playFrame() const {
    auto* it = cur();
    if (!it || it->hdr.sampFreq <= 0) return -1.0;
    const double t = (double)s.position() - s.project().prjItems[item].offset;
    if (t < 0) return -1.0;
    return it->editToOrg(t) * it->hdr.ctrlPntPs / it->hdr.sampFreq;
}

void PitchEditor::timerCallback() {
    const double pf = playFrame();
    if (s.isPlaying()) {
        const auto p = plot();
        const float x = xOf(pf);
        if (pf >= 0 && (x > p.getRight() - 40 || x < p.getX())) {   // 재생 위치를 따라 페이지 넘김
            frameLeft = pf - 40.0 / pxPerFrame;
            clampView();
        }
    }
    if (pf != lastPlayFrame || s.isPlaying()) { lastPlayFrame = pf; repaint(); }
}

// ---- 그리기 ------------------------------------------------------------------
void PitchEditor::paint(juce::Graphics& g) {
    g.fillAll(col::panel);
    auto* it = cur();
    const auto p = plot();
    paintGrid(g, p);
    if (it) {
        {
            juce::Graphics::ScopedSaveState ss(g);
            g.reduceClipRegion(p.toNearestInt());
            paintWave(g, p);
            if (hasSelection()) {
                const float x0 = xOf(selStart), x1 = xOf(selEnd);
                g.setColour(col::accent.withAlpha(0.07f));
                g.fillRect(juce::Rectangle<float>(x0, p.getY(), x1 - x0, p.getHeight()));
                g.setColour(col::accent.withAlpha(0.45f));
                g.drawVerticalLine((int)x0, p.getY(), p.getBottom());
                g.drawVerticalLine((int)x1, p.getY(), p.getBottom());
            }
            paintNotes(g, p);
            paintCurves(g, p);
            // 커서 위치 안내선
            if (hover.x >= p.getX() && hover.y >= p.getY() && drag == Drag::None) {
                g.setColour(juce::Colours::white.withAlpha(0.06f));
                g.drawHorizontalLine((int)hover.y, p.getX(), p.getRight());
            }
            const double pf = playFrame();
            if (pf >= 0) {
                const float x = xOf(pf);
                g.setColour(juce::Colours::white.withAlpha(0.85f));
                g.fillRect(juce::Rectangle<float>(x - 0.75f, p.getY(), 1.5f, p.getHeight()));
            }
        }
        paintRuler(g, {p.getX(), 0, p.getWidth(), kRulerH});
    }
    paintKeys(g, {0, p.getY(), kKeysW, p.getHeight()});
    // 왼쪽 위 모서리
    g.setColour(col::panel);
    g.fillRect(juce::Rectangle<float>(0, 0, kKeysW, kRulerH));
    g.setColour(col::border);
    g.drawHorizontalLine((int)kRulerH, 0, (float)getWidth());
    g.drawVerticalLine((int)kKeysW, kRulerH, (float)getHeight());
}

void PitchEditor::paintGrid(juce::Graphics& g, juce::Rectangle<float> p) {
    const int mTop = (int)std::ceil(centAt(p.getY()) / 100.0) + 1;
    const int mBot = (int)std::floor(centAt(p.getBottom()) / 100.0) - 1;
    for (int m = mBot; m <= mTop; ++m) {
        const float y0 = yOf(m * 100.0 + 50.0), y1 = yOf(m * 100.0 - 50.0);
        if (isBlackKey(m)) {
            g.setColour(juce::Colour(0xff101010));
            g.fillRect(juce::Rectangle<float>(p.getX(), y0, p.getWidth(), y1 - y0));
        }
        if (((m % 12) + 12) % 12 == 0) {
            g.setColour(juce::Colours::white.withAlpha(0.07f));
            g.drawHorizontalLine((int)y1, p.getX(), p.getRight());
        }
    }
    // 1초(또는 확대 정도에 맞춘) 세로선
    auto* it = cur();
    if (!it) return;
    const double fps = it->hdr.ctrlPntPs > 0 ? it->hdr.ctrlPntPs : 200;
    static const double steps[] = {0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60};
    double step = 60;
    for (double st : steps) if (st * fps * pxPerFrame >= 90) { step = st; break; }
    const double t0 = std::floor(frameLeft / fps / step) * step;
    g.setColour(juce::Colours::white.withAlpha(0.035f));
    for (double t = t0; ; t += step) {
        const float x = xOf(t * fps);
        if (x > p.getRight()) break;
        if (x >= p.getX()) g.drawVerticalLine((int)x, p.getY(), p.getBottom());
    }
}

void PitchEditor::paintRuler(juce::Graphics& g, juce::Rectangle<float> r) {
    auto* it = cur();
    g.setColour(col::panel);
    g.fillRect(r);
    if (!it) return;
    const double fps = it->hdr.ctrlPntPs > 0 ? it->hdr.ctrlPntPs : 200;
    static const double steps[] = {0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60};
    double step = 60;
    for (double st : steps) if (st * fps * pxPerFrame >= 90) { step = st; break; }
    g.setFont(mono(11.0f));
    const double t0 = std::floor(frameLeft / fps / step) * step;
    for (double t = t0; ; t += step) {
        const float x = xOf(t * fps);
        if (x > r.getRight()) break;
        if (x < r.getX() - 60) continue;
        g.setColour(col::faint);
        g.drawVerticalLine((int)x, r.getBottom() - 5, r.getBottom());
        const int mm = (int)(t / 60), ss = (int)std::fmod(t, 60.0);
        const int cs = (int)std::lround((t - std::floor(t)) * 100) % 100;
        juce::String label = juce::String(mm) + ":" + juce::String(ss).paddedLeft('0', 2);
        if (step < 1) label << "." << juce::String(cs).paddedLeft('0', 2);
        g.setColour(col::muted);
        g.drawText(label, juce::Rectangle<float>(x + 4, r.getY(), 70, r.getHeight() - 2), juce::Justification::centredLeft, false);
    }
    const double pf = playFrame();
    if (pf >= 0) {
        const float x = xOf(pf);
        if (x >= r.getX() && x <= r.getRight()) {
            juce::Path tri;
            tri.addTriangle(x - 5, r.getBottom() - 9, x + 5, r.getBottom() - 9, x, r.getBottom() - 1);
            g.setColour(juce::Colours::white);
            g.fillPath(tri);
        }
    }
}

void PitchEditor::paintKeys(juce::Graphics& g, juce::Rectangle<float> r) {
    g.setColour(col::panel);
    g.fillRect(r);
    juce::Graphics::ScopedSaveState ss(g);
    g.reduceClipRegion(r.toNearestInt());
    const int mTop = (int)std::ceil(centAt(r.getY()) / 100.0) + 1;
    const int mBot = (int)std::floor(centAt(r.getBottom()) / 100.0) - 1;
    g.setFont(font(11.5f));
    const float rowH = (float)(100.0 * pxPerCent);
    for (int m = mBot; m <= mTop; ++m) {
        const float y = yOf(m * 100.0);
        if (((m % 12) + 12) % 12 == 0 || rowH >= 15.0f) {
            const bool c = ((m % 12) + 12) % 12 == 0;
            g.setColour(c ? col::muted : col::faint);
            g.drawText(noteName(m), juce::Rectangle<float>(r.getX() + 6, y - 8, r.getWidth() - 12, 16),
                       juce::Justification::centredRight, false);
        }
    }
    // 커서 높이 표시
    if (hover.y >= r.getY() && hover.x >= kKeysW) {
        const double c = centAt(hover.y);
        const int m = (int)std::lround(c / 100.0);
        const int off = (int)std::lround(c - m * 100.0);
        auto pill = juce::Rectangle<float>(r.getX() + 3, hover.y - 10, r.getWidth() - 6, 20);
        g.setColour(col::active);
        g.fillRoundedRectangle(pill, 6.0f);
        g.setColour(col::text);
        g.setFont(font(11.0f, true));
        g.drawText(noteName(m) + (off == 0 ? juce::String() : (off > 0 ? "+" : "") + juce::String(off)),
                   pill, juce::Justification::centred, false);
    }
}

void PitchEditor::paintWave(juce::Graphics& g, juce::Rectangle<float> p) {
    auto* it = cur();
    const int n = (int)it->ctrl.size();
    const auto lane = p.withTop(p.getBottom() - kWaveH);
    const float mid = lane.getCentreY(), half = lane.getHeight() * 0.48f;
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    for (float x = p.getX(); x < p.getRight(); x += 1.0f) {
        const int f0 = (int)std::floor(frameAt(x)), f1 = juce::jmax(f0 + 1, (int)std::floor(frameAt(x + 1.0f)));
        if (f1 <= 0 || f0 >= n) continue;
        int hi = 0, lo = 0;
        for (int f = juce::jmax(0, f0); f < juce::jmin(n, f1); ++f) {
            const auto& c = it->ctrl[(size_t)f];
            hi = juce::jmax(hi, juce::jmax((int)c.wave[0], (int)c.wave[2]));
            lo = juce::jmin(lo, juce::jmin((int)c.wave[1], (int)c.wave[3]));
        }
        const float y0 = mid - half * juce::jmin(1.0f, hi / 16384.0f), y1 = mid - half * juce::jmax(-1.0f, lo / 16384.0f);
        g.fillRect(juce::Rectangle<float>(x, y0, 1.0f, juce::jmax(1.0f, y1 - y0)));
    }
}

void PitchEditor::paintNotes(juce::Graphics& g, juce::Rectangle<float> p) {
    auto* it = cur();
    const int n = (int)it->ctrl.size();
    const float h = juce::jmax(6.0f, (float)(100.0 * pxPerCent * 0.78));
    for (int i = 0; i < it->hdr.nNote; ++i) {
        vslib::NoteData nd{};
        if (vslib::GetNoteData(*it, i, &nd) != vslib::kOk) continue;
        const int a = juce::jmax(0, nd.start), b = juce::jmin(n, nd.start + nd.length);
        if (b <= a) continue;
        const float x0 = xOf(a), x1 = xOf(b);
        if (x1 < p.getX() || x0 > p.getRight()) continue;
        double sum = 0;
        int cnt = 0;
        for (int f = a; f < b; ++f) {
            const auto& c = it->ctrl[(size_t)f];
            if (c.fixEdit == 0) { sum += c.pitEdit; ++cnt; }
        }
        if (cnt == 0) continue;
        const double avg = sum / cnt;
        const auto box = juce::Rectangle<float>(x0 + 1, yOf(avg) - h * 0.5f, juce::jmax(2.0f, x1 - x0 - 2), h);
        g.setColour(col::accent2.withAlpha(0.12f));
        g.fillRoundedRectangle(box, juce::jmin(6.0f, h * 0.5f));
        g.setColour(col::accent2.withAlpha(0.30f));
        g.drawRoundedRectangle(box, juce::jmin(6.0f, h * 0.5f), 1.0f);
        if (box.getWidth() > 34 && h >= 12) {
            g.setColour(col::accent2.withAlpha(0.85f));
            g.setFont(font(11.0f, true));
            g.drawText(noteName((int)std::lround(avg / 100.0)), box.reduced(6, 0), juce::Justification::centredLeft, false);
        }
    }
}

void PitchEditor::paintCurves(juce::Graphics& g, juce::Rectangle<float> p) {
    auto* it = cur();
    const int n = (int)it->ctrl.size();
    const int fa = juce::jmax(0, (int)std::floor(frameAt(p.getX())) - 1);
    const int fb = juce::jmin(n, (int)std::ceil(frameAt(p.getRight())) + 2);
    const int step = juce::jmax(1, (int)(0.5 / pxPerFrame));
    auto build = [&](bool edited) {
        juce::Path path;
        bool open = false;
        for (int f = fa; f < fb; f += step) {
            const auto& c = it->ctrl[(size_t)f];
            const bool voiced = edited ? c.fixEdit == 0 : c.fixOrg == 0;
            const int cent = edited ? c.pitEdit : c.pitOrg;
            if (!voiced || cent <= 0) { open = false; continue; }
            const float x = xOf(f + 0.5), y = yOf(cent);
            if (!open) { path.startNewSubPath(x, y); open = true; }
            else path.lineTo(x, y);
        }
        return path;
    };
    g.setColour(juce::Colours::white.withAlpha(0.26f));
    g.strokePath(build(false), juce::PathStrokeType(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    const auto e = build(true);
    g.setColour(col::accent.withAlpha(0.18f));   // 은은한 번짐
    g.strokePath(e, juce::PathStrokeType(5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(col::accent);
    g.strokePath(e, juce::PathStrokeType(1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// ---- 편집 ------------------------------------------------------------------
void PitchEditor::applyLine(int f0, double c0, int f1, double c1) {
    auto* it = cur();
    if (!it) return;
    if (f1 < f0) { std::swap(f0, f1); std::swap(c0, c1); }
    const int n = (int)it->ctrl.size();
    const juce::ScopedLock sl(s.lock);
    for (int f = juce::jmax(0, f0); f <= juce::jmin(n - 1, f1); ++f) {
        auto& c = it->ctrl[(size_t)f];
        if (c.fixEdit != 0) continue;
        const double t = f1 == f0 ? 0.0 : (double)(f - f0) / (f1 - f0);
        c.pitEdit = clampCent(c0 + (c1 - c0) * t);
    }
}

void PitchEditor::selectionRange(int& a, int& b) const {
    auto* it = cur();
    const int n = it ? (int)it->ctrl.size() : 0;
    if (hasSelection()) { a = juce::jmax(0, selStart); b = juce::jmin(n, selEnd); }
    else { a = 0; b = n; }
}

void PitchEditor::edited() {
    s.markEdited();
    repaint();
    if (onEdited) onEdited();
}

void PitchEditor::transposeSelection(int cents) {
    auto* it = cur();
    if (!it || s.busy.isNotEmpty()) return;
    int a, b;
    selectionRange(a, b);
    s.pushUndo(item);
    {
        const juce::ScopedLock sl(s.lock);
        for (int f = a; f < b; ++f) {
            auto& c = it->ctrl[(size_t)f];
            if (c.fixEdit == 0) c.pitEdit = clampCent(c.pitEdit + cents);
        }
    }
    edited();
}

void PitchEditor::resetSelection() {
    auto* it = cur();
    if (!it || s.busy.isNotEmpty()) return;
    int a, b;
    selectionRange(a, b);
    s.pushUndo(item);
    {
        const juce::ScopedLock sl(s.lock);
        for (int f = a; f < b; ++f) { auto& c = it->ctrl[(size_t)f]; c.pitEdit = c.pitOrg; c.fixEdit = c.fixOrg; }
    }
    edited();
}

void PitchEditor::snapToNotes() {
    auto* it = cur();
    if (!it || s.busy.isNotEmpty()) return;
    int a, b;
    selectionRange(a, b);
    s.pushUndo(item);
    {
        const juce::ScopedLock sl(s.lock);
        const int n = (int)it->ctrl.size();
        for (int i = 0; i < it->hdr.nNote; ++i) {
            vslib::NoteData nd{};
            if (vslib::GetNoteData(*it, i, &nd) != vslib::kOk) continue;
            const int na = juce::jmax(a, nd.start), nb = juce::jmin(b, n, nd.start + nd.length);
            if (nb <= na) continue;
            double sum = 0;
            int cnt = 0;
            for (int f = juce::jmax(0, nd.start); f < juce::jmin(n, nd.start + nd.length); ++f)
                if (it->ctrl[(size_t)f].fixEdit == 0) { sum += it->ctrl[(size_t)f].pitEdit; ++cnt; }
            if (cnt == 0) continue;
            const double avg = sum / cnt;
            const int delta = (int)std::lround(std::round(avg / 100.0) * 100.0 - avg);
            for (int f = na; f < nb; ++f) {
                auto& c = it->ctrl[(size_t)f];
                if (c.fixEdit == 0) c.pitEdit = clampCent(c.pitEdit + delta);
            }
        }
    }
    edited();
}

void PitchEditor::updateCursor() {
    if (drag == Drag::Pan) { setMouseCursor(juce::MouseCursor::DraggingHandCursor); return; }
    const auto p = plot();
    const bool inPlot = p.contains(hover);
    if (!inPlot) { setMouseCursor(juce::MouseCursor::NormalCursor); return; }
    if (tool == Tool::Draw) { setMouseCursor(juce::MouseCursor::CrosshairCursor); return; }
    const double f = frameAt(hover.x);
    setMouseCursor(hasSelection() && f >= selStart && f < selEnd ? juce::MouseCursor::UpDownResizeCursor
                                                                  : juce::MouseCursor::NormalCursor);
}

void PitchEditor::mouseMove(const juce::MouseEvent& e) {
    hover = e.position;
    updateCursor();
    repaint();
}

void PitchEditor::mouseExit(const juce::MouseEvent&) {
    hover = {-1, -1};
    repaint();
}

void PitchEditor::mouseDown(const juce::MouseEvent& e) {
    grabKeyboardFocus();
    auto* it = cur();
    if (!it) return;
    dragStartPos = e.position;
    if (e.mods.isMiddleButtonDown() || e.mods.isRightButtonDown() || e.mods.isAltDown()) {
        drag = Drag::Pan;
        panFrame0 = frameLeft;
        panCent0 = centTop;
        updateCursor();
        return;
    }
    const auto p = plot();
    const double f = frameAt(e.position.x);
    if (e.position.y < kRulerH && e.position.x >= p.getX()) {   // 눈금자: 재생 위치 이동
        drag = Drag::Seek;
        s.seek((juce::int64)(s.project().prjItems[item].offset +
                             it->orgToEdit(juce::jmax(0.0, f) * it->hdr.sampFreq / it->hdr.ctrlPntPs)));
        return;
    }
    if (!p.contains(e.position) || s.busy.isNotEmpty()) return;
    if (tool == Tool::Draw) {
        drag = Drag::Draw;
        s.pushUndo(item);
        lastFrame = (int)std::floor(f);
        lastCent = centAt(e.position.y);
        if (e.mods.isShiftDown()) lastCent = std::round(lastCent / 100.0) * 100.0;
        applyLine(lastFrame, lastCent, lastFrame, lastCent);
        repaint();
        return;
    }
    if (hasSelection() && f >= selStart && f < selEnd) {
        drag = Drag::Move;
        s.pushUndo(item);
        moveBase.clear();
        for (int k = selStart; k < selEnd; ++k) moveBase.push_back(it->ctrl[(size_t)k].pitEdit);
        dragStartCent = centAt(e.position.y);
        lastDelta = 0;
        return;
    }
    drag = Drag::Select;
    anchorFrame = juce::jlimit(0, (int)it->ctrl.size(), (int)std::lround(f));
    selStart = selEnd = anchorFrame;
    repaint();
}

void PitchEditor::mouseDrag(const juce::MouseEvent& e) {
    auto* it = cur();
    if (!it) return;
    hover = e.position;
    const double f = frameAt(e.position.x);
    switch (drag) {
    case Drag::Pan:
        frameLeft = panFrame0 - (e.position.x - dragStartPos.x) / pxPerFrame;
        centTop = panCent0 + (e.position.y - dragStartPos.y) / pxPerCent;
        clampView();
        break;
    case Drag::Seek:
        s.seek((juce::int64)(s.project().prjItems[item].offset +
                             it->orgToEdit(juce::jmax(0.0, f) * it->hdr.sampFreq / it->hdr.ctrlPntPs)));
        break;
    case Drag::Draw: {
        const int fr = (int)std::floor(f);
        double c = centAt(e.position.y);
        if (e.mods.isShiftDown()) c = std::round(c / 100.0) * 100.0;
        applyLine(lastFrame, lastCent, fr, c);
        lastFrame = fr;
        lastCent = c;
        break;
    }
    case Drag::Select: {
        const int fr = juce::jlimit(0, (int)it->ctrl.size(), (int)std::lround(f));
        selStart = juce::jmin(anchorFrame, fr);
        selEnd = juce::jmax(anchorFrame, fr);
        break;
    }
    case Drag::Move: {
        double d = centAt(e.position.y) - dragStartCent;
        if (e.mods.isShiftDown()) d = std::round(d / 100.0) * 100.0;
        const int delta = (int)std::lround(d);
        if (delta != lastDelta) {
            lastDelta = delta;
            const juce::ScopedLock sl(s.lock);
            for (int k = selStart; k < selEnd && k < (int)it->ctrl.size(); ++k) {
                auto& c = it->ctrl[(size_t)k];
                if (c.fixEdit == 0) c.pitEdit = clampCent(moveBase[(size_t)(k - selStart)] + delta);
            }
        }
        break;
    }
    case Drag::None: break;
    }
    repaint();
}

void PitchEditor::mouseUp(const juce::MouseEvent& e) {
    auto* it = cur();
    const Drag d = drag;
    drag = Drag::None;
    if (d == Drag::Draw || d == Drag::Move) edited();
    if (d == Drag::Select && it && e.getDistanceFromDragStart() < 3) {   // 클릭: 선택 해제하고 그 위치로 이동
        selStart = selEnd = 0;
        const double f = frameAt(e.position.x);
        s.seek((juce::int64)(s.project().prjItems[item].offset +
                             it->orgToEdit(juce::jmax(0.0, f) * it->hdr.sampFreq / it->hdr.ctrlPntPs)));
    }
    updateCursor();
    repaint();
}

void PitchEditor::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) {
    if (!cur()) return;
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
        zoomTime(1.0 + w.deltaY * 1.5, e.position.x);
        return;
    }
    if (e.mods.isAltDown()) {   // 세로 확대
        const double c = centAt(e.position.y);
        pxPerCent = juce::jlimit(0.03, 2.0, pxPerCent * (1.0 + w.deltaY * 1.5));
        centTop = c + (e.position.y - plot().getY()) / pxPerCent;
    } else {
        const float dx = e.mods.isShiftDown() ? w.deltaY : w.deltaX;
        const float dy = e.mods.isShiftDown() ? 0.0f : w.deltaY;
        frameLeft -= dx * 400.0 / pxPerFrame;
        centTop += dy * 400.0 / pxPerCent;
    }
    clampView();
    repaint();
}

void PitchEditor::mouseMagnify(const juce::MouseEvent& e, float scale) { zoomTime(scale, e.position.x); }

bool PitchEditor::keyPressed(const juce::KeyPress& k) {
    const int code = k.getKeyCode();
    const auto mods = k.getModifiers();
    if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey) {
        if (!hasSelection()) return false;
        const int amount = mods.isAltDown() ? 10 : 100;
        transposeSelection(code == juce::KeyPress::upKey ? amount : -amount);
        return true;
    }
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) { resetSelection(); return true; }
    if (code == juce::KeyPress::escapeKey) { clearSelection(); return true; }
    if (mods.isCommandDown() && (code == 'A' || code == 'a') && cur()) {
        selStart = 0;
        selEnd = (int)cur()->ctrl.size();
        repaint();
        return true;
    }
    if (code == 'D' || code == 'd') { setTool(Tool::Draw); if (onEdited) onEdited(); return true; }
    if (code == 'S' || code == 's') { if (mods.isCommandDown()) return false; setTool(Tool::Select); if (onEdited) onEdited(); return true; }
    if (code == 'F' || code == 'f') { fitView(); return true; }
    return false;
}
