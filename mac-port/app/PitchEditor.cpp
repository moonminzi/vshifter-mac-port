#include "PitchEditor.h"

#include <cstring>
#include "Theme.h"

#include <cmath>

using namespace ui;
using Param = PitchEditor::Param;

namespace {
bool isBlackKey(int midi) { const int k = ((midi % 12) + 12) % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }
juce::String noteName(int midi) {
    static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return juce::String(names[((midi % 12) + 12) % 12]) + juce::String(midi / 12 - 1);
}
int16_t clampCent(double c) { return (int16_t)juce::jlimit(0, 12700, (int)std::lround(c)); }
int16_t clampI16(double v, int lo, int hi) { return (int16_t)juce::jlimit(lo, hi, (int)std::lround(v)); }

const PitchEditor::ParamInfo kInfo[] = {
    {"피치", "음높이 (cent). 그리기로 곡선을 그리거나, 선택해서 위아래로 옮깁니다", 0, 12700, 0, 100, 10, "cent"},
    {"유성 / 무성", "위쪽으로 그리면 유성(음높이 있음), 아래쪽은 무성(숨·자음)", 0, 1, 1, 1, 1, ""},
    {"포먼트", "목소리 굵기. +는 가늘게(어리게), -는 굵게. 피치와 따로 움직입니다", -1200, 1200, 0, 100, 10, "cent"},
    {"다이내믹스", "원래 크기 대비 셈여림 (%)", 0, 200, 100, 10, 1, "%"},
    {"볼륨", "구간 음량 (%)", 0, 200, 100, 10, 1, "%"},
    {"팬", "좌우 위치. -100 왼쪽, +100 오른쪽", -100, 100, 0, 10, 1, ""},
    {"숨소리", "숨 섞인 소리 (+ 많게, - 적게)", -100, 100, 0, 10, 1, "%"},
    {"밝기", "고음역 강조 (+ 밝게, - 어둡게)", -100, 100, 0, 10, 1, "%"},
    {"명료도", "또렷함 (+ 또렷하게, - 흐리게)", -100, 100, 0, 10, 1, "%"},
};
} // namespace

const PitchEditor::ParamInfo& PitchEditor::info(Param p) { return kInfo[juce::jlimit(0, (int)Param::Count - 1, (int)p)]; }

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

void PitchEditor::setParam(Param p) {
    if (p == param) return;
    param = p;
    updateCursor();
    repaint();
}

// ---- 좌표 ------------------------------------------------------------------
juce::Rectangle<float> PitchEditor::plot() const {
    auto r = getLocalBounds().toFloat();
    r.removeFromLeft(kKeysW);
    r.removeFromTop(kRulerH);
    return r;
}

juce::Rectangle<float> PitchEditor::lane() const {
    auto r = plot();
    r.removeFromTop(18);
    r.removeFromBottom(kWaveH + 14);
    return r;
}

float PitchEditor::xOf(double frame) const { return plot().getX() + (float)((frame - frameLeft) * pxPerFrame); }
double PitchEditor::frameAt(float x) const { return frameLeft + (x - plot().getX()) / pxPerFrame; }
float PitchEditor::yOf(double cent) const { return plot().getY() + (float)((centTop - cent) * pxPerCent); }
double PitchEditor::centAt(float y) const { return centTop - (y - plot().getY()) / pxPerCent; }

float PitchEditor::yOfValue(double v) const {
    const auto& pi = info(param);
    const auto l = lane();
    return l.getBottom() - (float)((v - pi.min) / (pi.max - pi.min)) * l.getHeight();
}

double PitchEditor::valueAt(float y) const {
    if (isPitch()) return centAt(y);
    const auto& pi = info(param);
    const auto l = lane();
    const double v = pi.min + (l.getBottom() - y) / l.getHeight() * (pi.max - pi.min);
    return juce::jlimit(pi.min, pi.max, v);
}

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

void PitchEditor::seekToFrame(double f) {
    auto* it = cur();
    if (!it || it->hdr.ctrlPntPs <= 0) return;
    s.seek((juce::int64)(s.project().prjItems[item].offset +
                         it->orgToEdit(juce::jmax(0.0, f) * it->hdr.sampFreq / it->hdr.ctrlPntPs)));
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

// ---- 값 읽기·쓰기 -------------------------------------------------------------
double PitchEditor::valueAtFrame(int f) const {
    const auto& c = cur()->ctrl[(size_t)f];
    switch (param) {
    case Param::Pitch:    return c.pitEdit;
    case Param::Voicing:  return c.fixEdit == 0 ? 1.0 : 0.0;
    case Param::Formant:  return c.frm;
    case Param::Dynamics: return c.dynOrg != 0.0 ? c.dynEdit / c.dynOrg * 100.0 : 100.0;
    case Param::Volume:   return c.vol * 100.0;
    case Param::Pan:      return c.pan * 100.0;
    case Param::Breath:   return c.breathiness / 100.0;
    case Param::Bright:   return c.brightness / 100.0;
    case Param::Clear:    return c.clearness / 100.0;
    case Param::Count:    break;
    }
    return 0.0;
}

double PitchEditor::originalAtFrame(int f) const {
    const auto& c = cur()->ctrl[(size_t)f];
    if (param == Param::Pitch) return c.pitOrg;
    if (param == Param::Voicing) return c.fixOrg == 0 ? 1.0 : 0.0;
    return info(param).def;
}

void PitchEditor::setValueAtFrame(int f, double v) {
    auto* it = cur();
    auto& c = it->ctrl[(size_t)f];
    switch (param) {
    case Param::Pitch:
        if (c.fixEdit == 0) c.pitEdit = clampCent(v);
        break;
    case Param::Voicing:
        if (v >= 0.5) {
            if (c.fixEdit != 0 && c.pitEdit <= 0) {   // 음높이가 없던 곳: 가까운 유성 피치를 빌려 온다
                const int n = (int)it->ctrl.size();
                int16_t p = c.pitOrg;
                for (int d = 1; d < n && p <= 0; ++d) {
                    if (f - d >= 0 && it->ctrl[(size_t)(f - d)].pitEdit > 0) p = it->ctrl[(size_t)(f - d)].pitEdit;
                    else if (f + d < n && it->ctrl[(size_t)(f + d)].pitEdit > 0) p = it->ctrl[(size_t)(f + d)].pitEdit;
                }
                c.pitEdit = p > 0 ? p : 6000;
            }
            c.fixEdit = 0;
        } else {
            c.fixEdit = 1;
        }
        break;
    case Param::Formant:  c.frm = clampI16(v, -2400, 2400); break;
    case Param::Dynamics: if (c.dynOrg != 0.0) c.dynEdit = c.dynOrg * juce::jmax(0.0, v) / 100.0; break;
    case Param::Volume:   c.vol = juce::jmax(0.0, v) / 100.0; break;
    case Param::Pan:      c.pan = juce::jlimit(-1.0, 1.0, v / 100.0); break;
    case Param::Breath:   c.breathiness = clampI16(v * 100.0, -10000, 10000); break;
    case Param::Bright:   c.brightness = clampI16(v * 100.0, -10000, 10000); break;
    case Param::Clear:    c.clearness = clampI16(v * 100.0, -10000, 10000); break;
    case Param::Count:    break;
    }
}

// ---- 그리기 ------------------------------------------------------------------
void PitchEditor::paint(juce::Graphics& g) {
    g.fillAll(col::panel);
    auto* it = cur();
    const auto p = plot();
    if (isPitch()) paintGrid(g, p);
    else paintValueGrid(g, p);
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
            if (isPitch()) {
                paintNotes(g, p);
                paintCurves(g, p, 1.0f);
            } else {
                paintValueCurve(g, p);
            }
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
    g.setColour(col::panel);
    g.fillRect(juce::Rectangle<float>(0, 0, kKeysW, kRulerH));
    g.setColour(col::border);
    g.drawHorizontalLine((int)kRulerH, 0, (float)getWidth());
    g.drawVerticalLine((int)kKeysW, kRulerH, (float)getHeight());
    // 왼쪽 위: 지금 편집 대상
    g.setColour(col::muted);
    g.setFont(font(11.0f, true));
    g.drawText(T(info(param).name), juce::Rectangle<float>(4, 0, kKeysW - 6, kRulerH), juce::Justification::centred, true);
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
    auto* it = cur();
    if (!it) return;
    // 메트로놈을 켜면 박자선 (편집 후 시간 기준 박자를 원음 프레임으로 옮겨 그린다)
    if (s.metronome && s.tempo() > 0 && it->hdr.sampFreq > 0) {
        const double beat = s.sampleRate() * 60.0 / s.tempo();
        const double off = s.project().prjItems[item].offset;
        const double e0 = juce::jmax(0.0, it->orgToEdit(juce::jmax(0.0, frameLeft) * it->hdr.sampFreq / it->hdr.ctrlPntPs));
        const int beatNum = juce::jmax(1, (int)s.project().hdr.beatNum);
        for (int k = juce::jmax(0, (int)((off + e0) / beat)); ; ++k) {
            const double e = k * beat - off;
            if (e < 0) continue;
            if (e > it->editSample()) break;
            const float x = xOf(it->editToOrg(e) * it->hdr.ctrlPntPs / it->hdr.sampFreq);
            if (x > p.getRight()) break;
            g.setColour(juce::Colours::white.withAlpha(k % beatNum == 0 ? 0.10f : 0.045f));
            g.drawVerticalLine((int)x, p.getY(), p.getBottom());
        }
        return;
    }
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

void PitchEditor::paintValueGrid(juce::Graphics& g, juce::Rectangle<float> p) {
    const auto& pi = info(param);
    const auto l = lane();
    g.setColour(juce::Colour(0xff111111));
    g.fillRect(juce::Rectangle<float>(p.getX(), l.getY(), p.getWidth(), l.getHeight()));
    if (param == Param::Voicing) {
        g.setColour(juce::Colours::white.withAlpha(0.08f));
        g.drawHorizontalLine((int)l.getCentreY(), p.getX(), p.getRight());
        return;
    }
    for (int k = 0; k <= 4; ++k) {
        const double v = pi.min + (pi.max - pi.min) * k / 4.0;
        g.setColour(juce::Colours::white.withAlpha(std::abs(v - pi.def) < 1e-9 ? 0.16f : 0.05f));
        g.drawHorizontalLine((int)yOfValue(v), p.getX(), p.getRight());
    }
    if (std::abs(pi.def - pi.min) > 1e-9 && std::abs(pi.def - pi.max) > 1e-9 &&
        std::fmod(pi.def - pi.min, (pi.max - pi.min) / 4.0) != 0.0) {
        g.setColour(juce::Colours::white.withAlpha(0.16f));
        g.drawHorizontalLine((int)yOfValue(pi.def), p.getX(), p.getRight());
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
    // 반복 구간 (원본 192~194)
    if (s.hasLoop() && it->hdr.sampFreq > 0) {
        const double off = s.project().prjItems[item].offset;
        auto fr = [&](double x) { return it->editToOrg(x - off) * it->hdr.ctrlPntPs / it->hdr.sampFreq; };
        const float xa = juce::jmax(r.getX(), xOf(fr((double)s.loopStart()))), xb = juce::jmin(r.getRight(), xOf(fr((double)s.loopEnd())));
        if (xb > xa) {
            g.setColour(col::accent.withAlpha(0.25f));
            g.fillRect(juce::Rectangle<float>(xa, r.getBottom() - 6, xb - xa, 6));
        }
    }
    // 라벨 (원본 181/290). 선택 표시된 라벨은 밝게
    for (int i = 0; i < it->hdr.nLabel; ++i) {
        vslib::LabelData d{};
        vslib::GetLabel(*it, i, &d);
        const float xa = xOf(d.pos), xb = xOf(juce::jmax(d.pos, d.length));
        if (xb < r.getX() || xa > r.getRight()) continue;
        char buf[0x41] = {};
        std::memcpy(buf, d.text, 0x40);
        const auto c = d.flag ? col::accent2 : col::accent2.withAlpha(0.55f);
        g.setColour(c.withAlpha(d.flag ? 0.35f : 0.18f));
        g.fillRect(juce::Rectangle<float>(xa, r.getY(), juce::jmax(2.0f, xb - xa), r.getHeight() - 7));
        g.setColour(c);
        g.drawVerticalLine((int)xa, r.getY(), r.getBottom());
        g.drawText(juce::String::fromUTF8(buf), juce::Rectangle<float>(xa + 3, r.getY(), juce::jmax(60.0f, xb - xa), r.getHeight() - 8),
                   juce::Justification::topLeft, true);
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
    const bool inPlot = hover.y >= r.getY() && hover.x >= kKeysW;
    if (!isPitch()) {
        const auto& pi = info(param);
        g.setFont(font(11.0f));
        g.setColour(col::faint);
        if (param == Param::Voicing) {
            const auto l = lane();
            g.drawText(T("유성"), juce::Rectangle<float>(r.getX() + 4, l.getY() + l.getHeight() * 0.25f - 8, r.getWidth() - 10, 16),
                       juce::Justification::centredRight, false);
            g.drawText(T("무성"), juce::Rectangle<float>(r.getX() + 4, l.getY() + l.getHeight() * 0.75f - 8, r.getWidth() - 10, 16),
                       juce::Justification::centredRight, false);
            return;
        }
        for (int k = 0; k <= 4; ++k) {
            const double v = pi.min + (pi.max - pi.min) * k / 4.0;
            g.drawText(juce::String((int)std::lround(v)), juce::Rectangle<float>(r.getX() + 4, yOfValue(v) - 8, r.getWidth() - 10, 16),
                       juce::Justification::centredRight, false);
        }
        if (inPlot) {
            const double v = valueAt(hover.y);
            auto pill = juce::Rectangle<float>(r.getX() + 3, hover.y - 10, r.getWidth() - 6, 20);
            g.setColour(col::active);
            g.fillRoundedRectangle(pill, 6.0f);
            g.setColour(col::text);
            g.setFont(font(11.0f, true));
            g.drawText(juce::String((int)std::lround(v)), pill, juce::Justification::centred, false);
        }
        return;
    }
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
    if (inPlot) {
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
    const auto wl = p.withTop(p.getBottom() - kWaveH);
    const float mid = wl.getCentreY(), half = wl.getHeight() * 0.48f;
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
        const float y0 = mid - half * juce::jmin(1.0f, (float)hi / 16384.0f);
        const float y1 = mid - half * juce::jmax(-1.0f, (float)lo / 16384.0f);
        g.fillRect(juce::Rectangle<float>(x, y0, 1.0f, juce::jmax(1.0f, y1 - y0)));
    }
}

std::vector<PitchEditor::NoteBox> PitchEditor::noteBoxes() const {
    std::vector<NoteBox> out;
    auto* it = cur();
    if (!it) return out;
    const int n = (int)it->ctrl.size();
    const float h = juce::jmax(6.0f, (float)(100.0 * pxPerCent * 0.78));
    for (int i = 0; i < it->hdr.nNote; ++i) {
        vslib::NoteData nd{};
        if (vslib::GetNoteData(*it, i, &nd) != vslib::kOk) continue;
        const int a = juce::jmax(0, nd.start), b = juce::jmin(n, nd.start + nd.length);
        if (b <= a) continue;
        double sum = 0;
        int cnt = 0;
        for (int f = a; f < b; ++f) {
            const auto& c = it->ctrl[(size_t)f];
            if (c.fixEdit == 0) { sum += c.pitEdit; ++cnt; }
        }
        if (cnt == 0) continue;
        NoteBox nb;
        nb.start = a;
        nb.end = b;
        nb.avg = sum / cnt;
        const float x0 = xOf(a), x1 = xOf(b);
        nb.box = {x0 + 1, yOf(nb.avg) - h * 0.5f, juce::jmax(2.0f, x1 - x0 - 2), h};
        out.push_back(nb);
    }
    return out;
}

int PitchEditor::noteAt(juce::Point<float> pt) const {
    const auto boxes = noteBoxes();
    for (size_t i = 0; i < boxes.size(); ++i)
        if (boxes[i].box.expanded(0, 3).contains(pt)) return (int)i;
    return -1;
}

void PitchEditor::paintNotes(juce::Graphics& g, juce::Rectangle<float> p) {
    const int hot = drag == Drag::None ? noteAt(hover) : -1;
    const auto boxes = noteBoxes();
    for (size_t i = 0; i < boxes.size(); ++i) {
        const auto& nb = boxes[i];
        if (nb.box.getRight() < p.getX() || nb.box.getX() > p.getRight()) continue;
        const float rad = juce::jmin(6.0f, nb.box.getHeight() * 0.5f);
        const bool isHot = (int)i == hot && tool == Tool::Select;
        g.setColour(col::accent2.withAlpha(isHot ? 0.22f : 0.12f));
        g.fillRoundedRectangle(nb.box, rad);
        g.setColour(col::accent2.withAlpha(isHot ? 0.6f : 0.30f));
        g.drawRoundedRectangle(nb.box, rad, 1.0f);
        if (nb.box.getWidth() > 34 && nb.box.getHeight() >= 12) {
            const int m = (int)std::lround(nb.avg / 100.0);
            const int off = (int)std::lround(nb.avg - m * 100.0);
            g.setColour(col::accent2.withAlpha(0.85f));
            g.setFont(font(11.0f, true));
            juce::String t = noteName(m);
            if (nb.box.getWidth() > 70 && off != 0) t << "  " << (off > 0 ? "+" : "") << off;
            g.drawText(t, nb.box.reduced(6, 0), juce::Justification::centredLeft, false);
        }
    }
}

void PitchEditor::paintCurves(juce::Graphics& g, juce::Rectangle<float> p, float alpha) {
    auto* it = cur();
    const int n = (int)it->ctrl.size();
    const int fa = juce::jmax(0, (int)std::floor(frameAt(p.getX())) - 1);
    const int fb = juce::jmin(n, (int)std::ceil(frameAt(p.getRight())) + 2);
    const int step = juce::jmax(1, (int)(0.5 / pxPerFrame));
    auto build = [&](bool editedCurve) {
        juce::Path path;
        bool open = false;
        for (int f = fa; f < fb; f += step) {
            const auto& c = it->ctrl[(size_t)f];
            const bool voiced = editedCurve ? c.fixEdit == 0 : c.fixOrg == 0;
            const int cent = editedCurve ? c.pitEdit : c.pitOrg;
            if (!voiced || cent <= 0) { open = false; continue; }
            const float x = xOf(f + 0.5), y = yOf(cent);
            if (!open) { path.startNewSubPath(x, y); open = true; }
            else path.lineTo(x, y);
        }
        return path;
    };
    const juce::PathStrokeType thin(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.setColour(juce::Colours::white.withAlpha(0.26f * alpha));
    g.strokePath(build(false), thin);
    const auto e = build(true);
    g.setColour(col::accent.withAlpha(0.18f * alpha));
    g.strokePath(e, juce::PathStrokeType(5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(col::accent.withAlpha(alpha));
    g.strokePath(e, juce::PathStrokeType(1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void PitchEditor::paintValueCurve(juce::Graphics& g, juce::Rectangle<float> p) {
    auto* it = cur();
    const int n = (int)it->ctrl.size();
    const int fa = juce::jmax(0, (int)std::floor(frameAt(p.getX())) - 1);
    const int fb = juce::jmin(n, (int)std::ceil(frameAt(p.getRight())) + 2);
    const auto l = lane();
    if (param == Param::Voicing) {
        // 유성 구간은 위쪽 막대, 무성은 아래쪽 막대. 원래 유성 구간은 맨 위 가는 선
        const float topY = l.getY() + 4, midY = l.getCentreY();
        for (int f = fa; f < fb;) {
            const bool v = it->ctrl[(size_t)f].fixEdit == 0;
            int e = f + 1;
            while (e < fb && (it->ctrl[(size_t)e].fixEdit == 0) == v) ++e;
            const float x0 = xOf(f), x1 = xOf(e);
            if (v) {
                g.setColour(col::accent.withAlpha(0.55f));
                g.fillRoundedRectangle(juce::Rectangle<float>(x0, topY + 6, x1 - x0, midY - topY - 14), 3.0f);
            } else {
                g.setColour(juce::Colours::white.withAlpha(0.12f));
                g.fillRoundedRectangle(juce::Rectangle<float>(x0, midY + 8, x1 - x0, l.getBottom() - midY - 14), 3.0f);
            }
            f = e;
        }
        g.setColour(juce::Colours::white.withAlpha(0.35f));
        for (int f = fa; f < fb; ++f)
            if (it->ctrl[(size_t)f].fixOrg == 0)
                g.fillRect(juce::Rectangle<float>(xOf(f), topY, juce::jmax(1.0f, (float)pxPerFrame), 2.0f));
        return;
    }
    // 피치를 옅게 깔아 어디가 노래인지 보이게
    {
        juce::Graphics::ScopedSaveState ss(g);
        g.setOpacity(0.18f);
        paintCurves(g, p, 1.0f);
    }
    const int step = juce::jmax(1, (int)(0.5 / pxPerFrame));
    juce::Path orig, ed, fill;
    for (int f = fa; f < fb; f += step) {
        const float x = xOf(f + 0.5);
        const float yo = yOfValue(originalAtFrame(f)), ye = yOfValue(valueAtFrame(f));
        if (f == fa) { orig.startNewSubPath(x, yo); ed.startNewSubPath(x, ye); fill.startNewSubPath(x, yOfValue(info(param).def)); }
        else { orig.lineTo(x, yo); ed.lineTo(x, ye); }
        fill.lineTo(x, ye);
    }
    if (fb > fa) {
        fill.lineTo(xOf(fb - 0.5), yOfValue(info(param).def));
        fill.closeSubPath();
        g.setColour(col::accent.withAlpha(0.08f));
        g.fillPath(fill);
    }
    g.setColour(juce::Colours::white.withAlpha(0.22f));
    g.strokePath(orig, juce::PathStrokeType(1.2f));
    g.setColour(col::accent);
    g.strokePath(ed, juce::PathStrokeType(1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    // 설명
    g.setColour(col::faint);
    g.setFont(font(12.0f));
    g.drawText(T(info(param).hint), juce::Rectangle<float>(p.getX() + 12, p.getY(), p.getWidth() - 24, 18),
               juce::Justification::centredLeft, true);
}

// ---- 편집 ------------------------------------------------------------------
void PitchEditor::applyLine(int f0, double v0, int f1, double v1) {
    auto* it = cur();
    if (!it) return;
    if (f1 < f0) { std::swap(f0, f1); std::swap(v0, v1); }
    const int n = (int)it->ctrl.size();
    const juce::ScopedLock sl(s.lock);
    for (int f = juce::jmax(0, f0); f <= juce::jmin(n - 1, f1); ++f) {
        const double t = f1 == f0 ? 0.0 : (double)(f - f0) / (f1 - f0);
        setValueAtFrame(f, v0 + (v1 - v0) * t);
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

void PitchEditor::nudgeSelection(int direction, bool fine) {
    auto* it = cur();
    if (!it || s.busy.isNotEmpty() || param == Param::Voicing) return;
    const double d = direction * (fine ? info(param).fine : info(param).step);
    int a, b;
    selectionRange(a, b);
    s.pushUndo(item);
    {
        const juce::ScopedLock sl(s.lock);
        for (int f = a; f < b; ++f) setValueAtFrame(f, valueAtFrame(f) + d);
    }
    edited();
}

void PitchEditor::transposeSelection(int cents) {
    const Param keep = param;
    param = Param::Pitch;
    auto* it = cur();
    if (it && s.busy.isEmpty()) {
        int a, b;
        selectionRange(a, b);
        s.pushUndo(item);
        {
            const juce::ScopedLock sl(s.lock);
            for (int f = a; f < b; ++f) setValueAtFrame(f, valueAtFrame(f) + cents);
        }
        param = keep;
        edited();
    }
    param = keep;
}

void PitchEditor::resetSelection() {
    auto* it = cur();
    if (!it || s.busy.isNotEmpty()) return;
    int a, b;
    selectionRange(a, b);
    s.pushUndo(item);
    {
        const juce::ScopedLock sl(s.lock);
        for (int f = a; f < b; ++f) {
            auto& c = it->ctrl[(size_t)f];
            switch (param) {
            case Param::Pitch:    c.pitEdit = c.pitOrg; c.fixEdit = c.fixOrg; break;
            case Param::Voicing:  c.fixEdit = c.fixOrg; if (c.fixEdit == 0 && c.pitEdit <= 0) c.pitEdit = c.pitOrg; break;
            default:              setValueAtFrame(f, originalAtFrame(f)); break;
            }
        }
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

void PitchEditor::beginVibrato() {
    auto* it = cur();
    if (!it) return;
    selectionRange(vibA, vibB);
    s.pushUndo(item);
    vibratoBase.clear();
    for (int f = vibA; f < vibB; ++f) vibratoBase.push_back(it->ctrl[(size_t)f].pitEdit);
}

// 유성 구간마다 약 150 ms 이동 평균을 '음의 중심선'으로 보고, 중심선에서 벗어난 만큼(비브라토·떨림)에 depth를 곱한다.
void PitchEditor::setVibrato(double depth) {
    auto* it = cur();
    if (!it || vibratoBase.size() != (size_t)(vibB - vibA)) return;
    constexpr int kHalf = 15;
    const juce::ScopedLock sl(s.lock);
    for (int f = vibA; f < vibB;) {
        auto voiced = [&](int k) { return it->ctrl[(size_t)k].fixEdit == 0 && vibratoBase[(size_t)(k - vibA)] > 0; };
        if (!voiced(f)) { ++f; continue; }
        int e = f;
        while (e < vibB && voiced(e)) ++e;
        for (int k = f; k < e; ++k) {
            const int lo = juce::jmax(f, k - kHalf), hi = juce::jmin(e - 1, k + kHalf);
            double sum = 0;
            for (int j = lo; j <= hi; ++j) sum += vibratoBase[(size_t)(j - vibA)];
            const double trend = sum / (hi - lo + 1);
            const double base = vibratoBase[(size_t)(k - vibA)];
            it->ctrl[(size_t)k].pitEdit = clampCent(trend + (base - trend) * depth);
        }
        f = e;
    }
    repaint();
}

void PitchEditor::endVibrato() {
    vibratoBase.clear();
    edited();
}

// ---- 마우스·키 -----------------------------------------------------------------
void PitchEditor::updateCursor() {
    if (drag == Drag::Pan) { setMouseCursor(juce::MouseCursor::DraggingHandCursor); return; }
    const auto p = plot();
    if (!p.contains(hover)) { setMouseCursor(juce::MouseCursor::NormalCursor); return; }
    if (tool == Tool::Draw) { setMouseCursor(juce::MouseCursor::CrosshairCursor); return; }
    const double f = frameAt(hover.x);
    const bool inSel = hasSelection() && f >= selStart && f < selEnd;
    const bool onNote = isPitch() && noteAt(hover) >= 0;
    setMouseCursor((inSel && param != Param::Voicing) || onNote ? juce::MouseCursor::UpDownResizeCursor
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
        seekToFrame(f);
        return;
    }
    if (!p.contains(e.position) || s.busy.isNotEmpty()) return;
    if (tool == Tool::Draw) {
        drag = Drag::Draw;
        s.pushUndo(item);
        lastFrame = (int)std::floor(f);
        lastValue = valueAt(e.position.y);
        if (isPitch() && e.mods.isShiftDown()) lastValue = std::round(lastValue / 100.0) * 100.0;
        applyLine(lastFrame, lastValue, lastFrame, lastValue);
        repaint();
        return;
    }
    const bool inSel = hasSelection() && f >= selStart && f < selEnd;
    int note = -1;
    if (!inSel && isPitch()) note = noteAt(e.position);
    if (note >= 0) {   // 노트를 잡으면 그 노트를 선택하고 바로 옮기기
        const auto boxes = noteBoxes();
        selStart = boxes[(size_t)note].start;
        selEnd = boxes[(size_t)note].end;
    }
    if ((inSel || note >= 0) && param != Param::Voicing) {
        drag = Drag::Move;
        s.pushUndo(item);
        moveBase.clear();
        for (int k = selStart; k < selEnd; ++k) moveBase.push_back(valueAtFrame(k));
        dragStartValue = valueAt(e.position.y);
        if (!isPitch()) {   // 값 그래프는 화면 밖으로 잘리지 않도록 픽셀 차이로 계산
            dragStartValue = 0.0;
        }
        lastDelta = 0.0;
        repaint();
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
        if (isPitch()) centTop = panCent0 + (e.position.y - dragStartPos.y) / pxPerCent;
        clampView();
        break;
    case Drag::Seek:
        seekToFrame(f);
        break;
    case Drag::Draw: {
        const int fr = (int)std::floor(f);
        double v = valueAt(e.position.y);
        if (isPitch() && e.mods.isShiftDown()) v = std::round(v / 100.0) * 100.0;
        applyLine(lastFrame, lastValue, fr, v);
        lastFrame = fr;
        lastValue = v;
        break;
    }
    case Drag::Select: {
        const int fr = juce::jlimit(0, (int)it->ctrl.size(), (int)std::lround(f));
        selStart = juce::jmin(anchorFrame, fr);
        selEnd = juce::jmax(anchorFrame, fr);
        break;
    }
    case Drag::Move: {
        double d;
        if (isPitch()) {
            d = centAt(e.position.y) - dragStartValue;
            if (e.mods.isShiftDown()) d = std::round(d / 100.0) * 100.0;
            d = (double)std::lround(d);
        } else {
            const auto& pi = info(param);
            d = -(e.position.y - dragStartPos.y) / lane().getHeight() * (pi.max - pi.min);
            if (e.mods.isShiftDown()) d = std::round(d / pi.step) * pi.step;
        }
        if (d != lastDelta) {
            lastDelta = d;
            const juce::ScopedLock sl(s.lock);
            for (int k = selStart; k < selEnd && k < (int)it->ctrl.size(); ++k)
                setValueAtFrame(k, moveBase[(size_t)(k - selStart)] + d);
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
        seekToFrame(frameAt(e.position.x));
    }
    updateCursor();
    repaint();
}

void PitchEditor::mouseDoubleClick(const juce::MouseEvent& e) {
    if (!isPitch() || !cur() || tool != Tool::Select) return;
    const int note = noteAt(e.position);
    if (note < 0) return;
    const auto boxes = noteBoxes();   // 노트를 두 번 누르면 그 노트만 음정 맞추기
    drag = Drag::None;                // 두 번째 누름이 시작한 옮기기는 취소
    selStart = boxes[(size_t)note].start;
    selEnd = boxes[(size_t)note].end;
    snapToNotes();
}

void PitchEditor::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) {
    if (!cur()) return;
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
        zoomTime(1.0 + w.deltaY * 1.5, e.position.x);
        return;
    }
    if (e.mods.isAltDown() && isPitch()) {   // 세로 확대
        const double c = centAt(e.position.y);
        pxPerCent = juce::jlimit(0.03, 2.0, pxPerCent * (1.0 + w.deltaY * 1.5));
        centTop = c + (e.position.y - plot().getY()) / pxPerCent;
    } else {
        const float dx = e.mods.isShiftDown() ? w.deltaY : w.deltaX;
        const float dy = e.mods.isShiftDown() || !isPitch() ? 0.0f : w.deltaY;
        frameLeft -= dx * 400.0 / pxPerFrame;
        if (!isPitch() && !e.mods.isShiftDown()) frameLeft -= w.deltaY * 400.0 / pxPerFrame;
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
        nudgeSelection(code == juce::KeyPress::upKey ? 1 : -1, mods.isAltDown());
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
    if (!mods.isCommandDown() && code >= '1' && code <= '9') {   // 1~9: 편집 대상
        setParam((Param)(code - '1'));
        if (onEdited) onEdited();
        return true;
    }
    if (mods.isCommandDown()) return false;
    if (code == 'D' || code == 'd') { setTool(Tool::Draw); if (onEdited) onEdited(); return true; }
    if (code == 'S' || code == 's') { setTool(Tool::Select); if (onEdited) onEdited(); return true; }
    if (code == 'F' || code == 'f') { fitView(); return true; }
    return false;
}
