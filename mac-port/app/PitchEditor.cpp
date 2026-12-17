#include "PitchEditor.h"

#include <cstring>
#include "Theme.h"
#include "EditOps.h"

#include <cmath>

using namespace ui;
using Param = PitchEditor::Param;

namespace {
bool isBlackKey(int midi) { const int k = ((midi % 12) + 12) % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }
juce::String noteName(int midi) {
    static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return juce::String(names[((midi % 12) + 12) % 12]) + juce::String(midi / 12 - 1);
}
constexpr double kMaxPx = 260.0;   // 가로 최대 확대: 1 샘플/픽셀 (48 kHz 까지)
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
    {"타이밍", "세로선(제어점)을 좌우로 끌어 발음 시점을 옮깁니다. Shift: 뒤쪽 제어점도 함께, Ctrl/⌘: 늘이지 않고 통째로 밀기", 0, 12700, 0, 100, 10, "cent"},
    {"*PIT", "분석된 원래 피치(오검출)를 고칩니다. 흐린 선은 분석 후보", 0, 12700, 0, 100, 10, "cent"},
    {"HEQ", "배음 EQ 적용량 (+ 강하게, - 반대로)", -100, 100, 0, 10, 1, "%"},
};
} // namespace

juce::Colour PitchEditor::View::defaultColour(int i) {
    static const juce::uint32 c[14] = {
        0x42ffffff,  // 편집 전 PIT
        0xff7aa2ff,  // 편집 후 PIT (accent)
        0xffc792ea,  // FRM
        0xff7fd88f,  // VOL
        0xffffcb6b,  // PAN
        0x42ffffff,  // 편집 전 DYN
        0xffff8a65,  // 편집 후 DYN
        0xff89ddff,  // TIME
        0x66ffffff,  // PIT 해석값
        0xff80cbc4,  // BRE
        0xfff78c6c,  // EQ1
        0xffb2ccd6,  // EQ2
        0xffd4bfff,  // HEQ
        0xd9ffffff,  // 재생 위치
    };
    return juce::Colour(c[juce::jlimit(0, 13, i)]);
}

PitchEditor::View::View() {
    for (int i = 0; i < 14; ++i) colours[i] = defaultColour(i);
}

juce::String PitchEditor::noteLabel(int midi, int format) {
    static const char* en[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static const char* ko[12] = {"도", "도#", "레", "레#", "미", "파", "파#", "솔", "솔#", "라", "라#", "시"};
    const int pc = ((midi % 12) + 12) % 12;
    const int oct = (midi >= 0 ? midi / 12 : (midi - 11) / 12) - 1;
    if (format == 1) return juce::String::fromUTF8(ko[pc]) + juce::String(oct);
    if (format == 2) {   // 일본 노래방 표기: hiA = A4, mid2 = C4~G#4, mid1 = C3~B3, low = C2~B2
        juce::String pre;
        if (midi >= 69) { for (int k = (midi - 69) / 12 + 1; k > 0; --k) pre << "hi"; }
        else if (midi >= 60) pre = "mid2";
        else if (midi >= 48) pre = "mid1";
        else if (midi >= 36) pre = "low";
        else { for (int k = (35 - midi) / 12 + 2; k > 0; --k) pre << "low"; }
        return pre + en[pc];
    }
    return juce::String(en[pc]) + juce::String(oct);
}

int PitchEditor::editMode() const {
    switch (param) {
    case Param::Pitch: return 0;
    case Param::Formant: return 1;
    case Param::Volume: return 2;
    case Param::Pan: return 3;
    case Param::Dynamics: return 4;
    case Param::Breath: return 7;
    case Param::Bright: return 8;
    case Param::Clear: return 9;
    case Param::Voicing: return 11;
    case Param::Timing: return 5;
    case Param::OrgPitch: return 6;
    case Param::Heq: return 10;
    default: return 0;
    }
}

juce::Colour PitchEditor::editColour() const {
    switch (param) {
    case Param::Formant: return view.colours[2];
    case Param::Volume: return view.colours[3];
    case Param::Pan: return view.colours[4];
    case Param::Dynamics: return view.colours[6];
    case Param::Breath: return view.colours[9];
    case Param::Bright: return view.colours[10];
    case Param::Clear: return view.colours[11];
    case Param::Timing: return view.colours[7];
    case Param::Heq: return view.colours[12];
    default: return view.colours[1];
    }
}

juce::Colour PitchEditor::origColour() const {
    return param == Param::Dynamics ? view.colours[5] : view.colours[0];
}

void PitchEditor::scrollPage(int dir) {
    if (!cur()) return;
    frameLeft += dir * plot().getWidth() / pxPerFrame;
    clampView();
    repaint();
}

void PitchEditor::scrollToEdge(bool end) {
    if (!cur()) return;
    frameLeft = end ? 1.0e15 : -1.0e15;
    clampView();
    repaint();
}

void PitchEditor::scrollToProjectSample(double sample) {
    if (!cur()) return;
    const double f = projectToFrame(item, sample);
    if (f < 0) return;
    frameLeft = o2e(f);
    clampView();
    lastScrollReport = frameLeft;   // 되돌려 알리지 않는다
    repaint();
}

const PitchEditor::ParamInfo& PitchEditor::info(Param p) { return kInfo[juce::jlimit(0, (int)Param::Count - 1, (int)p)]; }

PitchEditor::PitchEditor(Session& session) : s(session) {
    setWantsKeyboardFocus(true);
    updateCursor();
    startTimerHz(view.redrawHz);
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

// 원본 편집 창은 가로축이 편집 후 시각 (cf0066: 원음 위치 → 편집 위치). 타이밍을 고치면 그래프가 따라 늘고 준다
double PitchEditor::o2e(double f) const {
    auto* it = cur();
    if (!it || it->time.size() < 2 || it->hdr.sampFreq <= 0 || it->hdr.ctrlPntPs <= 0) return f;
    const double k = (double)it->hdr.sampFreq / it->hdr.ctrlPntPs;
    const double lastO = it->time.back().org / k;
    if (f <= 0.0) return f;
    if (f >= lastO) return it->time.back().edt / k + (f - lastO);
    return it->orgToEdit(f * k, &segO2E) / k;
}

double PitchEditor::e2o(double f) const {
    auto* it = cur();
    if (!it || it->time.size() < 2 || it->hdr.sampFreq <= 0 || it->hdr.ctrlPntPs <= 0) return f;
    const double k = (double)it->hdr.sampFreq / it->hdr.ctrlPntPs;
    const double lastE = it->time.back().edt / k;
    if (f <= 0.0) return f;
    if (f >= lastE) return it->time.back().org / k + (f - lastE);
    return it->editToOrg(f * k, &segE2O) / k;
}

double PitchEditor::editFrames() const {
    auto* it = cur();
    if (!it) return 0.0;
    return juce::jmax((double)it->ctrl.size(), o2e((double)it->ctrl.size()));
}

float PitchEditor::xOfEditSample(double edt) const {
    auto* it = cur();
    const double k = it && it->hdr.ctrlPntPs > 0 ? (double)it->hdr.sampFreq / it->hdr.ctrlPntPs : 1.0;
    return plot().getX() + (float)((edt / k - frameLeft) * pxPerFrame);
}

float PitchEditor::xOf(double frame) const { return plot().getX() + (float)((o2e(frame) - frameLeft) * pxPerFrame); }
double PitchEditor::frameAt(float x) const { return e2o(frameLeft + (x - plot().getX()) / pxPerFrame); }
float PitchEditor::yOf(double cent) const { return plot().getY() + (float)((centTop - cent) * pxPerCent); }
double PitchEditor::centAt(float y) const { return centTop - (y - plot().getY()) / pxPerCent; }

// 원본 165: VOL·DYN 을 로그 축(dB)으로. -60 dB (아래) .. +6 dB (200 %, 위)
static constexpr double kLogLo = -60.0, kLogHi = 6.0206;

double PitchEditor::toNorm(double v) const {
    const auto& pi = info(param);
    if (view.logVolDyn && (param == Param::Volume || param == Param::Dynamics)) {
        const double d = v <= 0.0 ? kLogLo : juce::jmax(kLogLo, 20.0 * std::log10(v / 100.0));
        return (d - kLogLo) / (kLogHi - kLogLo);
    }
    return (v - pi.min) / (pi.max - pi.min);
}

double PitchEditor::fromNorm(double n) const {
    const auto& pi = info(param);
    n = juce::jlimit(0.0, 1.0, n);
    if (view.logVolDyn && (param == Param::Volume || param == Param::Dynamics)) {
        const double d = kLogLo + n * (kLogHi - kLogLo);
        return d <= kLogLo + 1e-6 ? 0.0 : juce::jmin(pi.max, 100.0 * std::pow(10.0, d / 20.0));
    }
    return pi.min + n * (pi.max - pi.min);
}

float PitchEditor::yOfValue(double v) const {
    const auto l = lane();
    return l.getBottom() - (float)toNorm(v) * l.getHeight();
}

double PitchEditor::valueAt(float y) const {
    if (isPitch()) return centAt(y);
    const auto& pi = info(param);
    const auto l = lane();
    return juce::jlimit(pi.min, pi.max, fromNorm((l.getBottom() - y) / l.getHeight()));
}

double PitchEditor::frameToProject(int idx, double frame) const {
    auto* it = s.item(idx);
    if (!it || it->hdr.sampFreq <= 0 || it->hdr.ctrlPntPs <= 0) return 0.0;
    return s.project().prjItems[idx].offset + it->orgToEdit(juce::jmax(0.0, frame) * it->hdr.sampFreq / it->hdr.ctrlPntPs);
}

double PitchEditor::projectToFrame(int idx, double sample) const {
    auto* it = s.item(idx);
    if (!it || it->hdr.sampFreq <= 0) return -1.0;
    const double t = sample - s.project().prjItems[idx].offset;
    if (t < 0) return -1.0;
    return it->editToOrg(t) * it->hdr.ctrlPntPs / it->hdr.sampFreq;
}

void PitchEditor::zoomTimeBy(double factor) {
    const double pf = playFrame();
    const float x = pf >= 0 && xOf(pf) >= plot().getX() && xOf(pf) <= plot().getRight() ? xOf(pf) : plot().getCentreX();
    zoomTime(factor, x);
}

void PitchEditor::zoomPitchBy(double factor) {
    if (!isPitch()) return;
    const float y = plot().getCentreY();
    const double c = centAt(y);
    pxPerCent = juce::jlimit(0.03, 2.0, pxPerCent * factor);
    centTop = c + (y - plot().getY()) / pxPerCent;
    clampView();
    repaint();
}

void PitchEditor::oneSamplePerPixel() {
    auto* it = cur();
    if (!it || it->hdr.ctrlPntPs <= 0) return;
    zoomTimeBy((double)it->hdr.sampFreq / it->hdr.ctrlPntPs / pxPerFrame);
}

void PitchEditor::fitView() {
    auto* it = cur();
    const auto p = plot();
    if (!it || p.getWidth() < 10 || p.getHeight() < 10) { repaint(); return; }
    const double n = juce::jmax(1.0, editFrames());
    pxPerFrame = juce::jlimit(0.02, kMaxPx, (double)p.getWidth() / n);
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
    const double n = it ? editFrames() : 0.0;
    const double visF = p.getWidth() / pxPerFrame;
    frameLeft = juce::jlimit(-visF * 0.25, juce::jmax(0.0, n - visF * 0.75), frameLeft);
    const double visC = p.getHeight() / pxPerCent;
    centTop = juce::jlimit(visC, 12700.0, centTop);
}

void PitchEditor::zoomTime(double factor, float aroundX) {
    const double f = frameLeft + (aroundX - plot().getX()) / pxPerFrame;   // 편집 후 프레임
    pxPerFrame = juce::jlimit(0.02, kMaxPx, pxPerFrame * factor);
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
    if (s.isPlaying() && view.autoScroll && pf >= 0) {
        const auto p = plot();
        const float x = xOf(pf);
        if (view.autoScrollMode == 2) {   // 항상 가운데
            frameLeft = o2e(pf) - p.getWidth() * 0.5 / pxPerFrame;
            clampView();
        } else if (x > p.getRight() - 40 || x < p.getX()) {
            double to = o2e(pf) - 40.0 / pxPerFrame;   // 한 페이지씩
            if (view.autoScrollMode == 1 && s.tempo() > 0 && cur()) {   // 한 소절씩: 소절 머리를 왼쪽 끝에
                const double bar = s.sampleRate() * 60.0 / s.tempo() * juce::jmax(1, (int)s.project().hdr.beatNum);
                const double ps = frameToProject(item, pf);
                const double head = std::floor(ps / bar) * bar;
                const double hf = projectToFrame(item, head);
                if (hf >= 0) to = o2e(hf);
            }
            frameLeft = to;
            clampView();
        }
    }
    if (onScrolled && cur() && std::abs(frameLeft - lastScrollReport) > 1e-6) {
        lastScrollReport = frameLeft;
        auto* it = cur();
        const double k = it->hdr.ctrlPntPs > 0 ? (double)it->hdr.sampFreq / it->hdr.ctrlPntPs : 1.0;
        onScrolled(s.project().prjItems[item].offset + juce::jmax(0.0, frameLeft) * k);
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
    case Param::Timing:   return c.pitEdit;
    case Param::OrgPitch: return c.pitOrg;
    case Param::Heq:      return c.heq / 100.0;
    case Param::Count:    break;
    }
    return 0.0;
}

double PitchEditor::originalAtFrame(int f) const {
    const auto& c = cur()->ctrl[(size_t)f];
    if (param == Param::Pitch || param == Param::Timing) return c.pitOrg;
    if (param == Param::OrgPitch) return c.pitAnalyze[0] > 0 ? c.pitAnalyze[0] : c.pitOrg;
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
    case Param::OrgPitch:   // 원본 270~274 (setPitOrg): 설정 clearPit 이면 편집 피치도 같이
        c.pitOrg = clampCent(v);
        if (clearPit) c.pitEdit = c.pitOrg;
        break;
    case Param::Heq:      c.heq = clampI16(v * 100.0, -10000, 10000); break;
    case Param::Timing:   break;   // 타이밍은 제어점으로 (mouseDown)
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
            if (view.background.isValid()) paintBackground(g, p);
            if (isPitch() && view.showSpectrum) paintSpectrum(g, p);
            paintWave(g, p);
            if (isPitch() && view.layers) paintLayers(g, p);
            if (hasSelection()) {
                const float x0 = xOf(selStart), x1 = xOf(selEnd);
                g.setColour(col::accent.withAlpha(0.07f));
                g.fillRect(juce::Rectangle<float>(x0, p.getY(), x1 - x0, p.getHeight()));
                g.setColour(col::accent.withAlpha(0.45f));
                g.drawVerticalLine((int)x0, p.getY(), p.getBottom());
                g.drawVerticalLine((int)x1, p.getY(), p.getBottom());
            }
            if (isPitch()) {
                if (param == Param::Pitch && (view.notesAllTools || tool == Tool::Note)) paintNotes(g, p);
                paintCurves(g, p, 1.0f);
                if (param == Param::Timing) paintTiming(g, p);
            } else {
                paintValueCurve(g, p);
            }
            if (view.showClipboard && hasSelection()) paintClipboard(g, p);
            if (hover.x >= p.getX() && hover.y >= p.getY() && drag == Drag::None) {
                g.setColour(juce::Colours::white.withAlpha(0.06f));
                g.drawHorizontalLine((int)hover.y, p.getX(), p.getRight());
            }
            const double pf = playFrame();
            if (pf >= 0) {
                const float x = xOf(pf);
                g.setColour(view.colours[13]);
                g.fillRect(juce::Rectangle<float>(x - 0.75f, p.getY(), 1.5f, p.getHeight()));
            }
            if (view.popup && drag != Drag::Pan && p.contains(hover)) paintPopup(g, p);
            if (view.showItemInfo) {
                const auto& pi = s.project().prjItems[item];
                const double fs = juce::jmax(1, it->hdr.sampFreq);
                juce::String info;
                info << s.itemName(item) << "   " << it->hdr.sampFreq << " Hz   "
                     << juce::String(it->editSample() / fs, 2) << " s   A4 " << juce::String(pi.freqA4 > 0 ? pi.freqA4 : 440.0, 1) << " Hz   "
                     << T("노트 ") << it->hdr.nNote << T("  라벨 ") << it->hdr.nLabel;
                g.setFont(mono(11.0f));
                g.setColour(juce::Colours::black.withAlpha(0.45f));
                const auto box = juce::Rectangle<float>(p.getX() + 8, p.getY() + 6, (float)g.getCurrentFont().getStringWidth(info) + 16.0f, 20.0f);
                g.fillRoundedRectangle(box, 5.0f);
                g.setColour(col::muted);
                g.drawText(info, box, juce::Justification::centred, false);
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
            g.setColour(juce::Colour(0xff101010).withAlpha(view.showSpectrum && s.spectrum(item) ? 0.5f : 1.0f));
            g.fillRect(juce::Rectangle<float>(p.getX(), y0, p.getWidth(), y1 - y0));
        }
        if (view.showScale && item >= 0 && s.item(item)) {   // 원본 167: 아이템 키 안의 음만 밝게
            const int key = s.project().prjItems[item].key;
            const int k = ((m - (key - 1)) % 12 + 12) % 12;
            static const bool major[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
            if (key != 0 && major[k]) {
                g.setColour(col::accent2.withAlpha(k == 0 ? 0.09f : 0.04f));
                g.fillRect(juce::Rectangle<float>(p.getX(), y0, p.getWidth(), y1 - y0));
            }
        }
        if (((m % 12) + 12) % 12 == 0) {
            g.setColour(juce::Colours::white.withAlpha(0.07f));
            g.drawHorizontalLine((int)y1, p.getX(), p.getRight());
        }
        // 원본 설정 "PIT 격자": 반음 가운데(0 cent) 또는 경계(±50 cent)에 선
        if (pxPerCent * 100.0 >= 8.0) {
            const bool half = view.pitGrid == 2 || (view.pitGrid == 1 && tool == Tool::Note);
            g.setColour(juce::Colours::white.withAlpha(0.035f));
            g.drawHorizontalLine((int)(half ? y1 : yOf(m * 100.0)), p.getX(), p.getRight());
        }
    }
    auto* it = cur();
    if (!it) return;
    // 소절 격자: 박자선 (편집 후 시간 기준 박자를 원음 프레임으로 옮겨 그린다)
    if ((view.measureGrid || s.metronome) && s.tempo() > 0 && it->hdr.sampFreq > 0) {
        const double beat = s.sampleRate() * 60.0 / s.tempo();
        const double off = s.project().prjItems[item].offset;
        const double e0 = juce::jmax(0.0, frameLeft * it->hdr.sampFreq / it->hdr.ctrlPntPs);
        const int beatNum = juce::jmax(1, (int)s.project().hdr.beatNum);
        for (int k = juce::jmax(0, (int)((off + e0) / beat)); ; ++k) {
            const double e = k * beat - off;
            if (e < 0) continue;
            if (e > it->editSample()) break;
            const float x = xOfEditSample(e);
            if (x > p.getRight()) break;
            g.setColour(juce::Colours::white.withAlpha(k % beatNum == 0 ? 0.10f : 0.045f));
            g.drawVerticalLine((int)x, p.getY(), p.getBottom());
        }
    }
    if (!view.secondGrid) return;
    const double fps = it->hdr.ctrlPntPs > 0 ? it->hdr.ctrlPntPs : 200;
    static const double steps[] = {0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60};
    double step = 60;
    for (double st : steps) if (st * fps * pxPerFrame >= 90) { step = st; break; }
    const double t0 = std::floor(frameLeft / fps / step) * step;
    g.setColour(juce::Colours::white.withAlpha(0.035f));
    for (double t = t0; ; t += step) {
        const float x = p.getX() + (float)((t * fps - frameLeft) * pxPerFrame);   // 편집 후 시각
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
    static const double steps[] = {0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60};
    double step = 60;
    for (double st : steps) if (st * fps * pxPerFrame >= 90) { step = st; break; }
    g.setFont(mono(11.0f));
    // 원본 158/159: 트랙 시간(프로젝트 기준, 시간 편집 반영) 또는 아이템 시간(원음 기준)
    const double fsP = juce::jmax(1, s.sampleRate());
    auto timeOfFrame = [&](double f) { return view.itemTime ? f / fps : frameToProject(item, f) / fsP; };
    auto frameOfTime = [&](double t) { return view.itemTime ? t * fps : projectToFrame(item, t * fsP); };
    const double t0 = std::floor(timeOfFrame(juce::jmax(0.0, frameAt(r.getX()))) / step) * step;
    const double tEnd = timeOfFrame(juce::jmax(0.0, frameAt(r.getRight()))) + step;
    for (double t = t0; t <= tEnd; t += step) {
        const double fr = frameOfTime(t);
        if (fr < 0) continue;
        const float x = xOf(fr);
        if (x > r.getRight()) break;
        if (x < r.getX() - 60) continue;
        g.setColour(col::faint);
        g.drawVerticalLine((int)x, r.getBottom() - 5, r.getBottom());
        const double tr = std::round(t / step) * step;
        const int mm = (int)(tr / 60), ss = (int)std::fmod(tr, 60.0);
        juce::String label = juce::String(mm) + ":" + juce::String(ss).paddedLeft('0', 2);
        if (step < 0.01) label << "." << juce::String((int)std::lround((tr - std::floor(tr)) * 1000) % 1000).paddedLeft('0', 3);
        else if (step < 1) label << "." << juce::String((int)std::lround((tr - std::floor(tr)) * 100) % 100).paddedLeft('0', 2);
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
    for (int i = 0; view.showLabels && i < it->hdr.nLabel; ++i) {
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
    // 원본 164: 주파수 눈금 (아이템 A4 기준)
    auto hzText = [this](double cent) {
        const double a4 = item >= 0 && s.item(item) && s.project().prjItems[item].freqA4 > 0 ? s.project().prjItems[item].freqA4 : 440.0;
        const double hz = a4 * std::pow(2.0, (cent - 6900.0) / 1200.0);
        return hz >= 1000.0 ? juce::String(hz / 1000.0, 2) + "k" : juce::String(hz, hz < 100 ? 1 : 0);
    };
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
            g.drawText(view.showFreq ? hzText(m * 100.0) : noteLabel(m, view.scaleFormat), juce::Rectangle<float>(r.getX() + 4, y - 8, r.getWidth() - 8, 16),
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
        g.drawText(view.showFreq ? hzText(c) : noteLabel(m, view.scaleFormat) + (off == 0 ? juce::String() : (off > 0 ? "+" : "") + juce::String(off)),
                   pill, juce::Justification::centred, false);
    }
}

void PitchEditor::paintWave(juce::Graphics& g, juce::Rectangle<float> p) {
    auto* it = cur();
    const int n = (int)it->ctrl.size();
    const auto wl = p.withTop(p.getBottom() - kWaveH);
    const float mid = wl.getCentreY(), half = wl.getHeight() * 0.48f;
    // 원본 166: 파형 로그 축 (-48 dB .. 0 dB)
    auto shape = [this](float a) {
        if (!view.logWave) return juce::jlimit(-1.0f, 1.0f, a);
        const float m = std::abs(a);
        const float v = m <= 0.0f ? 0.0f : juce::jmax(0.0f, 1.0f + 20.0f * std::log10(m) / 48.0f);
        return a < 0 ? -v : v;
    };
    g.setColour(juce::Colours::white.withAlpha(0.10f));
    const double spf = it->hdr.ctrlPntPs > 0 ? (double)it->hdr.sampFreq / it->hdr.ctrlPntPs : 0.0;
    const int ns = (int)(it->wave.size() / 2);
    const bool fine = pxPerFrame >= 4.0 && ns > 0 && spf > 0;   // 크게 확대하면 원음 샘플로
    for (float x = p.getX(); x < p.getRight(); x += 1.0f) {
        float hiF = 0.0f, loF = 0.0f;
        if (fine) {
            const int s0 = (int)std::floor(frameAt(x) * spf), s1 = juce::jmax(s0 + 1, (int)std::floor(frameAt(x + 1.0f) * spf));
            if (s1 <= 0 || s0 >= ns) continue;
            loF = 1.0f; hiF = -1.0f;
            for (int k = juce::jmax(0, s0); k < juce::jmin(ns, s1); ++k) {
                const float v = (float)(0.5 * (it->wave[(size_t)k * 2] + it->wave[(size_t)k * 2 + 1]));
                hiF = juce::jmax(hiF, v);
                loF = juce::jmin(loF, v);
            }
            if (hiF < loF) continue;
        } else {
            const int f0 = (int)std::floor(frameAt(x)), f1 = juce::jmax(f0 + 1, (int)std::floor(frameAt(x + 1.0f)));
            if (f1 <= 0 || f0 >= n) continue;
            int hi = 0, lo = 0;
            for (int f = juce::jmax(0, f0); f < juce::jmin(n, f1); ++f) {
                const auto& c = it->ctrl[(size_t)f];
                hi = juce::jmax(hi, juce::jmax((int)c.wave[0], (int)c.wave[2]));
                lo = juce::jmin(lo, juce::jmin((int)c.wave[1], (int)c.wave[3]));
            }
            hiF = (float)hi / 16384.0f;
            loF = (float)lo / 16384.0f;
        }
        const float y0 = mid - half * shape(hiF);
        const float y1 = mid - half * shape(loF);
        g.fillRect(juce::Rectangle<float>(x, juce::jmin(y0, y1), 1.0f, juce::jmax(1.0f, std::abs(y1 - y0))));
    }
}

// 스펙트럼: 보이는 영역만 그림으로 만들어 두고 보기가 바뀔 때만 다시 만든다
void PitchEditor::paintSpectrum(juce::Graphics& g, juce::Rectangle<float> p) {
    auto sp = s.spectrum(item);
    if (!sp || sp->frames <= 0) return;
    const int w = juce::jmax(1, (int)p.getWidth()), h = juce::jmax(1, (int)p.getHeight());
    double tsum = 0.0;
    if (auto* it = cur()) for (const auto& t : it->time) tsum += t.edt * 1.000001 + t.org;
    const juce::String key = juce::String::formatted("%p|%d|%d|%.6f|%.6f|%.6f|%.6f|%.3f|%.3f", (const void*)sp.get(), w, h, frameLeft,
                                                     pxPerFrame, centTop, pxPerCent, sp->ratio, tsum);
    if (key != spectrumKey || !spectrumImage.isValid()) {
        spectrumKey = key;
        spectrumImage = juce::Image(juce::Image::ARGB, w, h, true);
        juce::Image::BitmapData bd(spectrumImage, juce::Image::BitmapData::writeOnly);
        const double gain = 0.35 + 1.6 * sp->ratio;   // 진하기
        const auto base = col::accent;
        std::vector<int> binOfRow((size_t)h);
        for (int y = 0; y < h; ++y) {
            const double c = centAt(p.getY() + y + 0.5f);
            const int b = (int)std::lround((c - Session::Spectrum::kLo) / Session::Spectrum::kStep);
            binOfRow[(size_t)y] = b >= 0 && b < Session::Spectrum::kBins ? b : -1;
        }
        for (int x = 0; x < w; ++x) {
            const int f = (int)std::floor(frameAt(p.getX() + x + 0.5f));
            if (f < 0 || f >= sp->frames) continue;
            for (int y = 0; y < h; ++y) {
                const int b = binOfRow[(size_t)y];
                if (b < 0) continue;
                const double v = juce::jlimit(0.0, 1.0, (sp->at(f, b) / 255.0 - 0.35) / 0.65 * gain);
                if (v <= 0.01) continue;
                bd.setPixelColour(x, y, base.interpolatedWith(juce::Colours::white, (float)(v * v * 0.6)).withAlpha((float)(v * 0.75)));
            }
        }
    }
    g.drawImageAt(spectrumImage, (int)p.getX(), (int)p.getY());
}

// 원본 140~144: 다른 아이템을 같은 시각에 겹쳐 그린다 (프로젝트 시간으로 맞춘다)
void PitchEditor::paintLayers(juce::Graphics& g, juce::Rectangle<float> p) {
    const int nItems = s.numItems();
    for (int j = 0; j < nItems; ++j) {
        auto* other = s.item(j);
        if (j == item || !other || other->ctrl.empty()) continue;
        const auto tint = juce::Colour::fromHSV(0.12f + 0.17f * (float)j, 0.55f, 0.95f, 1.0f);
        auto build = [&](bool original) {
            juce::Path path;
            bool open = false;
            for (float x = p.getX(); x < p.getRight(); x += 2.0f) {
                const double fj = projectToFrame(j, frameToProject(item, frameAt(x)));
                const int k = (int)fj;
                if (fj < 0 || k >= (int)other->ctrl.size()) { open = false; continue; }
                const auto& c = other->ctrl[(size_t)k];
                const bool voiced = original ? c.fixOrg == 0 : c.fixEdit == 0;
                const int cent = original ? c.pitOrg : c.pitEdit;
                if (!voiced || cent <= 0) { open = false; continue; }
                if (!open) { path.startNewSubPath(x, yOf(cent)); open = true; }
                else path.lineTo(x, yOf(cent));
            }
            return path;
        };
        if (view.layerOriginal) {
            g.setColour(tint.withAlpha(0.18f));
            g.strokePath(build(true), juce::PathStrokeType(1.0f));
        }
        g.setColour(tint.withAlpha(0.45f));
        g.strokePath(build(false), juce::PathStrokeType(1.4f));
        if (view.layerWave) {   // 원본 141: 겹친 아이템의 파형을 파형 칸에 옅게
            const auto wl = p.withTop(p.getBottom() - kWaveH);
            const float mid = wl.getCentreY(), half = wl.getHeight() * 0.48f;
            g.setColour(tint.withAlpha(0.22f));
            for (float x = p.getX(); x < p.getRight(); x += 1.0f) {
                const double fa = projectToFrame(j, frameToProject(item, frameAt(x)));
                const double fb = projectToFrame(j, frameToProject(item, frameAt(x + 1.0f)));
                if (fa < 0 || fb < 0) continue;
                const int f0 = (int)fa, f1 = juce::jmax(f0 + 1, (int)fb);
                if (f0 >= (int)other->ctrl.size()) continue;
                int hi = 0, lo = 0;
                for (int f = f0; f < juce::jmin((int)other->ctrl.size(), f1); ++f) {
                    const auto& c = other->ctrl[(size_t)f];
                    hi = juce::jmax(hi, juce::jmax((int)c.wave[0], (int)c.wave[2]));
                    lo = juce::jmin(lo, juce::jmin((int)c.wave[1], (int)c.wave[3]));
                }
                const float y0 = mid - half * juce::jlimit(-1.0f, 1.0f, hi / 16384.0f);
                const float y1 = mid - half * juce::jlimit(-1.0f, 1.0f, lo / 16384.0f);
                g.fillRect(juce::Rectangle<float>(x, y0, 1.0f, juce::jmax(1.0f, y1 - y0)));
            }
        }
        if (view.layerLabels) {   // 원본 144: 겹친 아이템의 라벨을 위쪽에
            g.setFont(font(10.5f));
            for (int i = 0; i < other->hdr.nLabel; ++i) {
                vslib::LabelData d{};
                if (vslib::GetLabel(*other, i, &d) != vslib::kOk) continue;
                const double a = projectToFrame(item, frameToProject(j, d.pos));
                const double b = projectToFrame(item, frameToProject(j, juce::jmax(d.pos, d.length)));
                if (a < 0) continue;
                const float xa = xOf(a), xb = juce::jmax(xa + 2.0f, xOf(b));
                if (xb < p.getX() || xa > p.getRight()) continue;
                char buf[0x41] = {};
                std::memcpy(buf, d.text, 0x40);
                const float y = p.getY() + 2.0f + 13.0f * (float)(j % 3);
                g.setColour(tint.withAlpha(0.18f));
                g.fillRect(juce::Rectangle<float>(xa, y, xb - xa, 12.0f));
                g.setColour(tint.withAlpha(0.8f));
                g.drawVerticalLine((int)xa, y, y + 12.0f);
                g.drawText(juce::String::fromUTF8(buf), juce::Rectangle<float>(xa + 3, y, juce::jmax(50.0f, xb - xa), 12.0f),
                           juce::Justification::centredLeft, true);
            }
        }
        if (view.layerNotes) {
            for (int i = 0; i < other->hdr.nNote; ++i) {
                vslib::NoteData nd{};
                if (vslib::GetNoteData(*other, i, &nd) != vslib::kOk) continue;
                const double a = projectToFrame(item, frameToProject(j, nd.start));
                const double b = projectToFrame(item, frameToProject(j, nd.start + nd.length));
                if (a < 0 || b <= a) continue;
                const float h = juce::jmax(5.0f, (float)(100.0 * pxPerCent * 0.6));
                g.setColour(tint.withAlpha(0.35f));
                g.drawRoundedRectangle(juce::Rectangle<float>(xOf(a), yOf(nd.pitch) - h * 0.5f, xOf(b) - xOf(a), h), 3.0f, 1.0f);
            }
        }
    }
}

// 원본 146: 선택 구간 머리부터 복사해 둔 값을 점선으로 겹쳐 보인다 (붙여넣으면 이렇게 된다)
void PitchEditor::paintClipboard(juce::Graphics& g, juce::Rectangle<float> p) {
    auto* it = cur();
    if (!it || editops::clipboardLength() <= 0.0 || it->hdr.sampFreq <= 0) return;
    const int mode = editMode();
    const double fs = it->hdr.sampFreq, cps = it->hdr.ctrlPntPs;
    auto edtSec = [&](double f) { return it->orgToEdit(f * fs / cps) / fs; };
    const double t0 = edtSec(selStart);
    juce::Path path;
    bool open = false;
    for (float x = juce::jmax(p.getX(), xOf(selStart)); x < juce::jmin(p.getRight(), xOf(selEnd)); x += 2.0f) {
        double v = 0.0;
        bool voiced = true;
        if (!editops::clipboardValue(mode, edtSec(frameAt(x)) - t0, v, voiced) || !voiced) { open = false; continue; }
        float y;
        switch (param) {
        case Param::Pitch: case Param::OrgPitch: if (v <= 0) { open = false; continue; } y = yOf(v); break;
        case Param::Voicing: y = yOfValue(v == 0 ? 1.0 : 0.0); break;
        case Param::Volume: case Param::Pan: y = yOfValue(v * 100.0); break;
        case Param::Dynamics: {
            const int f = juce::jlimit(0, (int)it->ctrl.size() - 1, (int)frameAt(x));
            const double org = it->ctrl[(size_t)f].dynOrg;
            y = yOfValue(org != 0.0 ? v / org * 100.0 : 100.0);
            break;
        }
        case Param::Breath: case Param::Bright: case Param::Clear: case Param::Heq: y = yOfValue(v / 100.0); break;
        default: y = yOfValue(v); break;
        }
        if (!open) { path.startNewSubPath(x, y); open = true; }
        else path.lineTo(x, y);
    }
    juce::Path dashed;
    const float dash[] = {4.0f, 3.0f};
    juce::PathStrokeType(1.5f).createDashedStroke(dashed, path, dash, 2);
    g.setColour(juce::Colours::white.withAlpha(0.75f));
    g.fillPath(dashed);
}

// 원본 145: 커서 자리의 값을 작은 상자로
void PitchEditor::paintPopup(juce::Graphics& g, juce::Rectangle<float> p) {
    auto* it = cur();
    const double f = frameAt(hover.x);
    if (!it || f < 0 || f >= (double)it->ctrl.size()) return;
    const auto& c = it->ctrl[(size_t)f];
    const double a4 = s.project().prjItems[item].freqA4 > 0 ? s.project().prjItems[item].freqA4 : 440.0;
    auto popupHz = [a4](double cent) { return juce::String(a4 * std::pow(2.0, (cent - 6900.0) / 1200.0), 1) + "Hz"; };
    juce::String txt;
    if (isPitch()) {
        const double cent = centAt(hover.y);
        const int m = (int)std::lround(cent / 100.0);
        txt << noteLabel(m, view.scaleFormat) << " " << (cent - m * 100.0 >= 0 ? "+" : "") << (int)std::lround(cent - m * 100.0)
            << "  " << popupHz(cent);
        if (c.fixEdit == 0 && c.pitEdit > 0) {
            const int pm = (int)std::lround(c.pitEdit / 100.0);
            txt << "\n" << T("곡선 ") << noteLabel(pm, view.scaleFormat) << " " << (c.pitEdit - pm * 100 >= 0 ? "+" : "")
                << (int)(c.pitEdit - pm * 100) << "  " << popupHz(c.pitEdit);
        }
    } else {
        const auto& in = info(param);
        txt << T(in.name) << " " << juce::String(valueAtFrame((int)f), in.step < 1 ? 2 : 1) << in.unit
            << T("   커서 ") << juce::String(valueAt(hover.y), 1) << in.unit;
    }
    const double fs = juce::jmax(1, it->hdr.sampFreq);
    txt << "\n" << editops::formatTime(frameToProject(item, f) / fs);
    g.setFont(mono(11.0f));
    juce::StringArray lines;
    lines.addLines(txt);
    float w = 0;
    for (auto& l : lines) w = juce::jmax(w, (float)g.getCurrentFont().getStringWidth(l));
    auto box = juce::Rectangle<float>(hover.x + 14, hover.y + 14, w + 14, 15.0f * lines.size() + 8);
    if (box.getRight() > p.getRight()) box.setX(hover.x - 14 - box.getWidth());
    if (box.getBottom() > p.getBottom()) box.setY(hover.y - 14 - box.getHeight());
    g.setColour(juce::Colour(0xee15171c));
    g.fillRoundedRectangle(box, 5.0f);
    g.setColour(col::border);
    g.drawRoundedRectangle(box, 5.0f, 1.0f);
    g.setColour(col::text);
    for (int i = 0; i < lines.size(); ++i)
        g.drawText(lines[i], box.getX() + 7, box.getY() + 4 + 15.0f * i, w + 2, 15.0f, juce::Justification::centredLeft, false);
}

// 확장 설정: 배경 그림 (맞춤 / 9 자리 / 가운데)
void PitchEditor::paintBackground(juce::Graphics& g, juce::Rectangle<float> p) {
    const auto& img = view.background;
    juce::Rectangle<float> r((float)img.getWidth(), (float)img.getHeight());
    const int pos = view.backgroundPos;
    if (pos == 0) {
        r = p;
    } else {
        const float L = p.getX(), Rr = p.getRight() - r.getWidth(), Tp = p.getY(), B = p.getBottom() - r.getHeight();
        const float cx = p.getCentreX() - r.getWidth() * 0.5f, cy = p.getCentreY() - r.getHeight() * 0.5f;
        const float xs[10] = {0, L, cx, Rr, Rr, Rr, cx, L, L, cx};
        const float ys[10] = {0, Tp, Tp, Tp, cy, B, B, B, cy, cy};
        r.setPosition(xs[juce::jlimit(1, 9, pos)], ys[juce::jlimit(1, 9, pos)]);
    }
    g.setOpacity(juce::jlimit(0, 100, view.backgroundAlpha) / 100.0f);
    g.drawImage(img, r, juce::RectanglePlacement::stretchToFit);
    g.setOpacity(1.0f);
}

int PitchEditor::labelAt(juce::Point<float> pt) const {
    auto* it = cur();
    if (!it || !view.showLabels || pt.y >= kRulerH - 6 || pt.x < plot().getX()) return -1;
    for (int i = it->hdr.nLabel - 1; i >= 0; --i) {
        vslib::LabelData d{};
        vslib::GetLabel(*it, i, &d);
        const float xa = xOf(d.pos), xb = xOf(juce::jmax(d.pos, d.length));
        if (pt.x >= xa - 2 && pt.x <= juce::jmax(xa + 40.0f, xb)) return i;
    }
    return -1;
}

// 원본 151~156 펜 안정화: 입력을 지난 값 쪽으로 끌어 떨림을 줄인다
double PitchEditor::stabilized(double target) {
    static const double kAlpha[6] = {1.0, 0.6, 0.4, 0.25, 0.15, 0.08};
    return lastValue + (target - lastValue) * kAlpha[juce::jlimit(0, 5, view.stabilize)];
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
    if (drag == Drag::Note && noteB > noteA) {
        const float h = juce::jmax(6.0f, (float)(100.0 * pxPerCent * 0.78));
        auto box = juce::Rectangle<float>(xOf(noteA), yOf(noteCent) - h * 0.5f, xOf(noteB) - xOf(noteA), h);
        g.setColour(col::accent2.withAlpha(0.35f));
        g.fillRoundedRectangle(box, 4.0f);
        g.setColour(col::accent2);
        g.drawRoundedRectangle(box, 4.0f, 1.2f);
    }
    const int hot = drag == Drag::None ? noteAt(hover) : -1;
    const auto boxes = noteBoxes();
    for (size_t i = 0; i < boxes.size(); ++i) {
        const auto& nb = boxes[i];
        if (nb.box.getRight() < p.getX() || nb.box.getX() > p.getRight()) continue;
        const float rad = juce::jmin(6.0f, nb.box.getHeight() * 0.5f);
        const bool isHot = (int)i == hot && (tool == Tool::Select || tool == Tool::Note);
        g.setColour(col::accent2.withAlpha(isHot ? 0.22f : 0.12f));
        g.fillRoundedRectangle(nb.box, rad);
        g.setColour(col::accent2.withAlpha(isHot ? 0.6f : 0.30f));
        g.drawRoundedRectangle(nb.box, rad, 1.0f);
        if (nb.box.getWidth() > 34 && nb.box.getHeight() >= 12) {
            const int m = (int)std::lround(nb.avg / 100.0);
            const int off = (int)std::lround(nb.avg - m * 100.0);
            g.setColour(col::accent2.withAlpha(0.85f));
            g.setFont(font(11.0f, true));
            juce::String t = noteLabel(m, view.scaleFormat);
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
    // kind: 0 원래 피치 1 편집 피치 2 분석 후보 (*PIT 편집 때)
    auto build = [&](int kind) {
        juce::Path path;
        bool open = false;
        for (int f = fa; f < fb; f += step) {
            const auto& c = it->ctrl[(size_t)f];
            const bool voiced = kind == 1 ? c.fixEdit == 0 : kind == 0 ? c.fixOrg == 0 : true;
            const int cent = kind == 1 ? c.pitEdit : kind == 0 ? c.pitOrg : c.pitAnalyze[0];
            if (!voiced || cent <= 0) { open = false; continue; }
            const float x = xOf(f + 0.5), y = yOf(cent);
            if (!open) { path.startNewSubPath(x, y); open = true; }
            else path.lineTo(x, y);
        }
        return path;
    };
    const juce::PathStrokeType thin(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    const bool orgEdit = param == Param::OrgPitch;
    if (orgEdit) {   // *PIT: 분석 후보(흐린) · 편집 피치(흐린) 위에 원래 피치를 굵게
        g.setColour(view.colours[8].withMultipliedAlpha(alpha));
        g.strokePath(build(2), thin);
        g.setColour(view.colours[0].withMultipliedAlpha(alpha));
        g.strokePath(build(1), thin);
    } else {
        g.setColour(view.colours[0].withMultipliedAlpha(alpha));
        g.strokePath(build(0), thin);
    }
    const auto e = build(orgEdit ? 0 : 1);
    const auto ec = view.colours[1];
    g.setColour(ec.withAlpha(0.18f * alpha));
    g.strokePath(e, juce::PathStrokeType(view.lineWidth + 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(ec.withMultipliedAlpha(alpha));
    g.strokePath(e, juce::PathStrokeType(view.lineWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// 원본 TIME 편집: 제어점마다 세로선 (편집 후 위치). 구간마다 늘인 비율을 옅은 색으로
void PitchEditor::paintTiming(juce::Graphics& g, juce::Rectangle<float> p) {
    auto* it = cur();
    const int n = (int)it->time.size();
    if (n < 2) return;
    const double k = it->hdr.ctrlPntPs > 0 ? (double)it->hdr.sampFreq / it->hdr.ctrlPntPs : 1.0;
    for (int i = 0; i + 1 < n; ++i) {
        const auto& a = it->time[(size_t)i];
        const auto& b = it->time[(size_t)i + 1];
        const double dOrg = b.org - a.org, dEdt = b.edt - a.edt;
        if (dOrg <= 0 || dEdt <= 0) continue;
        const double r = std::log2(dEdt / dOrg);
        if (std::abs(r) < 0.02) continue;
        const float x0 = xOfEditSample(a.edt), x1 = xOfEditSample(b.edt);
        if (x1 < p.getX() || x0 > p.getRight()) continue;
        g.setColour((r > 0 ? juce::Colour(0xffff8a65) : juce::Colour(0xff7aa2ff)).withAlpha((float)juce::jmin(0.16, std::abs(r) * 0.12)));
        g.fillRect(juce::Rectangle<float>(x0, p.getY(), x1 - x0, p.getHeight() - kWaveH));
    }
    const auto c = view.colours[7];
    for (int i = 0; i < n; ++i) {
        const auto& t = it->time[(size_t)i];
        const float x = xOfEditSample(t.edt);
        if (x < p.getX() - 2 || x > p.getRight() + 2) continue;
        const int fr = (int)(t.org / k + 0.5);
        const bool sel = hasSelection() && fr >= selStart && fr <= selEnd;
        const bool hot = i == timeHot || (drag == Drag::Time && i >= timeFirst && i <= timeLast);
        g.setColour(c.withAlpha(hot ? 1.0f : sel ? 0.85f : 0.55f));
        g.fillRect(juce::Rectangle<float>(x - (hot ? 1.0f : 0.5f), p.getY(), hot ? 2.0f : 1.0f, p.getHeight()));
        juce::Path tri;
        tri.addTriangle(x - 4, p.getY(), x + 4, p.getY(), x, p.getY() + 6);
        g.fillPath(tri);
    }
}

int PitchEditor::timeCtrlAt(float x) const {
    auto* it = cur();
    if (!it) return -1;
    for (int i = (int)it->time.size() - 1; i >= 1; --i)
        if (std::abs(xOfEditSample(it->time[(size_t)i].edt) - x) <= 5.0f) return i;
    return -1;
}

// 원본 prm1300 == 5: 끈 만큼(샘플) 제어점의 편집 위치를 옮긴다.
// Shift: 뒤쪽 제어점도 모두. Ctrl: 양옆 구간 비율대로 원음 위치도 같이 옮겨 늘이지 않고 민다 (처음·끝 제어점이 끼면 늘이기)
void PitchEditor::applyTimeDrag(float x, const juce::ModifierKeys& mods) {
    auto* it = cur();
    const int n = (int)timeBase.size();
    if (!it || n < 2 || timeFirst < 1 || (int)it->time.size() != n) return;
    const double k = it->hdr.ctrlPntPs > 0 ? (double)it->hdr.sampFreq / it->hdr.ctrlPntPs : 1.0;
    int d = (int)std::lround((x - dragStartPos.x) / pxPerFrame * k);
    d = juce::jmax(d, (int)(timeBase[(size_t)timeFirst - 1].edt - timeBase[(size_t)timeFirst].edt));
    const int last = mods.isShiftDown() ? n - 1 : timeLast;
    auto t = timeBase;
    const bool slide = (mods.isCommandDown() || mods.isCtrlDown()) && timeFirst != 0 && last != n - 1;
    for (int i = timeFirst; i <= last; ++i) {
        t[(size_t)i].edt += d;
        if (!slide) continue;
        double ratio = 1.0;
        const auto& a = d < 0 ? timeBase[(size_t)i - 1] : timeBase[(size_t)i];
        const auto& b = d < 0 ? timeBase[(size_t)i] : timeBase[(size_t)i + 1];
        if (b.edt - a.edt > 0.0) ratio = (b.org - a.org) / (b.edt - a.edt);
        t[(size_t)i].org += (double)(int)(ratio * d);
    }
    for (int i = n - 2; i >= 0; --i) {
        if (i < timeFirst || i > last) continue;
        if (t[(size_t)i].org >= t[(size_t)i + 1].org) t[(size_t)i].org = t[(size_t)i + 1].org - 1.0;
        if (t[(size_t)i].edt >= t[(size_t)i + 1].edt) t[(size_t)i].edt = t[(size_t)i + 1].edt - 1.0;
    }
    for (int i = 1; i < n; ++i) {
        if (i < timeFirst || i > last) continue;
        if (t[(size_t)i].org <= t[(size_t)i - 1].org) t[(size_t)i].org = t[(size_t)i - 1].org + 1.0;
        if (t[(size_t)i].edt <= t[(size_t)i - 1].edt) t[(size_t)i].edt = t[(size_t)i - 1].edt + 1.0;
    }
    {
        const juce::ScopedLock sl(s.lock);
        for (int i = 1; i < n; ++i) it->time[(size_t)i] = t[(size_t)i];
        vslib::UpdateRhythmTimeCtrl(*it);
    }
    if (d != lastTimeDelta) { lastTimeDelta = d; s.refreshAhead(); }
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
                g.setColour(editColour().withAlpha(0.55f));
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
        g.setColour(editColour().withAlpha(0.08f));
        g.fillPath(fill);
    }
    g.setColour(origColour());
    g.strokePath(orig, juce::PathStrokeType(1.2f));
    g.setColour(editColour());
    g.strokePath(ed, juce::PathStrokeType(view.lineWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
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
    if (!it || s.busy.isNotEmpty() || param == Param::Voicing || param == Param::Timing) return;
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
            case Param::Timing:   break;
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
    if (param == Param::Timing) {
        setMouseCursor(timeHot >= 0 || drag == Drag::Time ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        return;
    }
    if (tool != Tool::Select) { setMouseCursor(juce::MouseCursor::CrosshairCursor); return; }
    const double f = frameAt(hover.x);
    const bool inSel = hasSelection() && f >= selStart && f < selEnd;
    const bool onNote = param == Param::Pitch && noteAt(hover) >= 0;
    setMouseCursor((inSel && param != Param::Voicing) || onNote ? juce::MouseCursor::UpDownResizeCursor
                                                                : juce::MouseCursor::NormalCursor);
}

void PitchEditor::mouseMove(const juce::MouseEvent& e) {
    hover = e.position;
    timeHot = param == Param::Timing && !e.mods.isAltDown() && plot().contains(e.position) ? timeCtrlAt(e.position.x) : -1;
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
        const int li = labelAt(e.position);
        if (li >= 0) {   // 라벨을 누르면 그 라벨을 고르고 그 구간을 선택 (원본: 라벨 선택 → 290/291 의 대상)
            const juce::ScopedLock sl(s.lock);
            for (int i = 0; i < it->hdr.nLabel; ++i) {
                vslib::LabelData d{};
                vslib::GetLabel(*it, i, &d);
                d.flag = i == li ? 1 : 0;
                vslib::SetLabel(*it, i, d);
                if (i == li) { selStart = juce::jmax(0, d.pos); selEnd = juce::jmin((int)it->ctrl.size(), juce::jmax(d.pos, d.length)); }
            }
        }
        drag = Drag::Seek;
        seekToFrame(f);
        if (li >= 0 && e.getNumberOfClicks() >= 2 && onLabelDoubleClick) { drag = Drag::None; onLabelDoubleClick(li); }
        repaint();
        return;
    }
    if (!p.contains(e.position) || s.busy.isNotEmpty()) return;
    if (param == Param::Timing) {   // 원본 TIME: 제어점을 잡으면 옮기기, 그 밖은 구간 선택
        const int hot = timeCtrlAt(e.position.x);
        if (hot >= 1) {
            const double k = it->hdr.ctrlPntPs > 0 ? (double)it->hdr.sampFreq / it->hdr.ctrlPntPs : 1.0;
            timeFirst = timeLast = hot;
            if (hasSelection()) {   // 잡은 제어점이 선택 안이면 선택 안 제어점 모두
                int a = -1, b = -1;
                for (int i = 1; i < (int)it->time.size(); ++i) {
                    const int fr = (int)(it->time[(size_t)i].org / k + 0.5);
                    if (fr >= selStart && fr <= selEnd) { if (a < 0) a = i; b = i; }
                }
                if (a >= 0 && hot >= a && hot <= b) { timeFirst = a; timeLast = b; }
            }
            s.pushUndo(item);
            timeBase = it->time;
            lastTimeDelta = 0;
            drag = Drag::Time;
            updateCursor();
            repaint();
            return;
        }
        drag = Drag::Select;
        anchorFrame = juce::jlimit(0, (int)it->ctrl.size(), (int)std::lround(f));
        selStart = selEnd = anchorFrame;
        repaint();
        return;
    }
    const bool semis = isPitch() && (e.mods.isShiftDown() || view.semitoneDraw);
    if (tool == Tool::Draw) {
        drag = Drag::Draw;
        s.pushUndo(item);
        lastFrame = (int)std::floor(f);
        lastValue = valueAt(e.position.y);
        if (semis) lastValue = std::round(lastValue / 100.0) * 100.0;
        applyLine(lastFrame, lastValue, lastFrame, lastValue);
        repaint();
        return;
    }
    if (tool == Tool::Line) {   // 원본 149 직선 도구: 누른 곳에서 뗀 곳까지 곧은 선
        drag = Drag::Line;
        s.pushUndo(item);
        lineBase.clear();
        for (int k = 0; k < (int)it->ctrl.size(); ++k) lineBase.push_back(valueAtFrame(k));
        lineA = lineLo = lineHi = juce::jlimit(0, (int)it->ctrl.size() - 1, (int)std::floor(f));
        lineV0 = valueAt(e.position.y);
        if (semis) lineV0 = std::round(lineV0 / 100.0) * 100.0;
        applyLine(lineA, lineV0, lineA, lineV0);
        repaint();
        return;
    }
    if (tool == Tool::Note) {   // 원본 150 노트 도구: 끌어서 노트를 만든다 (반음 격자)
        if (param != Param::Pitch) return;
        drag = Drag::Note;
        noteA = noteB = lineA = juce::jlimit(0, (int)it->ctrl.size(), (int)std::lround(f));
        noteCent = std::round(centAt(e.position.y) / 100.0) * 100.0;
        repaint();
        return;
    }
    const bool inSel = hasSelection() && f >= selStart && f < selEnd;
    int note = -1;
    if (!inSel && param == Param::Pitch) note = noteAt(e.position);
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
    case Drag::Time:
        applyTimeDrag(e.position.x, e.mods);
        break;
    case Drag::Draw: {
        const int fr = (int)std::floor(f);
        const bool semis = isPitch() && (e.mods.isShiftDown() || view.semitoneDraw);
        double v = stabilized(valueAt(e.position.y));
        if (semis) v = std::round(v / 100.0) * 100.0;
        applyLine(lastFrame, lastValue, fr, v);
        lastFrame = fr;
        lastValue = v;
        break;
    }
    case Drag::Line: {
        const int n = (int)it->ctrl.size();
        const int fr = juce::jlimit(0, n - 1, (int)std::floor(f));
        double v = valueAt(e.position.y);
        if (isPitch() && (e.mods.isShiftDown() || view.semitoneDraw)) v = std::round(v / 100.0) * 100.0;
        {
            const juce::ScopedLock sl(s.lock);
            for (int k = lineLo; k <= lineHi && k < n; ++k) setValueAtFrame(k, lineBase[(size_t)k]);   // 지난 선을 지운다
        }
        applyLine(lineA, lineV0, fr, v);
        lineLo = juce::jmin(lineA, fr);
        lineHi = juce::jmax(lineA, fr);
        break;
    }
    case Drag::Note: {
        const int fr = juce::jlimit(0, (int)it->ctrl.size(), (int)std::lround(f));
        noteA = juce::jmin(lineA, fr);
        noteB = juce::jmax(lineA, fr);
        noteCent = std::round(centAt(e.position.y) / 100.0) * 100.0;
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
            d = -(e.position.y - dragStartPos.y) / lane().getHeight();   // 축 비율 (로그 축이면 dB 쪽에서 옮긴다)
            if (e.mods.isShiftDown()) d = std::round(d * (pi.max - pi.min) / pi.step) * pi.step / (pi.max - pi.min);
        }
        if (d != lastDelta) {
            lastDelta = d;
            const juce::ScopedLock sl(s.lock);
            const bool logAxis = view.logVolDyn && (param == Param::Volume || param == Param::Dynamics);
            const auto& pi = info(param);
            for (int k = selStart; k < selEnd && k < (int)it->ctrl.size(); ++k) {
                const double b = moveBase[(size_t)(k - selStart)];
                setValueAtFrame(k, isPitch() ? b + d : logAxis ? fromNorm(toNorm(b) + d) : b + d * (pi.max - pi.min));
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
    if (d == Drag::Draw || d == Drag::Move || d == Drag::Line || d == Drag::Time) edited();
    if (d == Drag::Time) { timeBase.clear(); timeFirst = timeLast = -1; }
    if (d == Drag::Note && it && noteB - noteA >= 2) {
        s.pushUndo(item);
        {
            const juce::ScopedLock sl(s.lock);
            vslib::AddNoteData(*it, noteA, noteB - noteA, (int16_t)juce::jlimit(0, 12700, (int)noteCent));
        }
        edited();
    }
    lineBase.clear();
    if (d == Drag::Select && it && e.getDistanceFromDragStart() < 3) {   // 클릭: 선택 해제하고 그 위치로 이동
        selStart = selEnd = 0;
        seekToFrame(frameAt(e.position.x));
    }
    updateCursor();
    repaint();
}

void PitchEditor::mouseDoubleClick(const juce::MouseEvent& e) {
    if (param == Param::Pitch && cur() && tool == Tool::Note) {   // 노트 도구: 노트를 두 번 누르면 지운다
        auto* it = cur();
        const float h = juce::jmax(6.0f, (float)(100.0 * pxPerCent * 0.78));
        for (int i = 0; i < it->hdr.nNote; ++i) {
            vslib::NoteData nd{};
            if (vslib::GetNoteData(*it, i, &nd) != vslib::kOk) continue;
            const auto box = juce::Rectangle<float>(xOf(nd.start), yOf(nd.pitch) - h * 0.5f, xOf(nd.start + nd.length) - xOf(nd.start), h);
            const auto boxes = noteBoxes();
            bool hit = box.expanded(0, 3).contains(e.position);
            for (const auto& b : boxes) if (b.start == nd.start && b.box.expanded(0, 3).contains(e.position)) hit = true;
            if (!hit) continue;
            drag = Drag::None;
            s.pushUndo(item);
            {
                const juce::ScopedLock sl(s.lock);
                vslib::DelNoteData(*it, i);
            }
            edited();
            return;
        }
        return;
    }
    if (param != Param::Pitch || !cur() || tool != Tool::Select) return;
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
    // 원본 스크롤 설정: 휠·틸트 휠마다 [가로 스크롤, 가로 확대, 세로 스크롤, 세로 확대] 를 보조키 조합으로 고른다
    const int mods = (e.mods.isAltDown() ? 1 : 0) | (e.mods.isCommandDown() || e.mods.isCtrlDown() ? 2 : 0) | (e.mods.isShiftDown() ? 4 : 0);
    auto act = [&](int src, float d) {
        if (d == 0.0f) return;
        int a = -1;
        for (int k = 0; k < 4 && a < 0; ++k) if (view.wheelMods[src][k] == mods) a = k;
        if (a < 0) a = src == 0 ? (isPitch() ? 2 : 0) : 0;   // 맞는 조합이 없으면 기본 동작
        if (a == 2 && !isPitch()) a = 0;
        switch (a) {
        case 0: frameLeft -= d * 400.0 / pxPerFrame; break;
        case 1: zoomTime(1.0 + d * 1.5, e.position.x); return;
        case 2: centTop += d * 400.0 / pxPerCent; break;
        case 3:
            if (isPitch()) {
                const double c = centAt(e.position.y);
                pxPerCent = juce::jlimit(0.03, 2.0, pxPerCent * (1.0 + d * 1.5));
                centTop = c + (e.position.y - plot().getY()) / pxPerCent;
            }
            break;
        }
    };
    act(0, w.deltaY);
    if (view.tiltWheel) act(1, w.deltaX);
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
    if (code == juce::KeyPress::escapeKey && drag == Drag::Time) {   // 원본: 끄는 중 Esc → 되돌림
        if (auto* it = cur(); it && it->time.size() == timeBase.size()) {
            const juce::ScopedLock sl(s.lock);
            it->time = timeBase;
            vslib::UpdateRhythmTimeCtrl(*it);
        }
        drag = Drag::None;
        timeBase.clear();
        s.refreshAhead();
        repaint();
        return true;
    }
    if (param == Param::Timing && (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)) return false;   // 262 제어점 삭제
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) { resetSelection(); return true; }
    if (code == juce::KeyPress::escapeKey) { clearSelection(); return true; }
    if (mods.isCommandDown() && (code == 'A' || code == 'a') && cur()) {
        selStart = 0;
        selEnd = (int)cur()->ctrl.size();
        repaint();
        return true;
    }
    if (!mods.isCommandDown() && code >= '0' && code <= '9') {   // 1~9: 편집 대상, 0: 타이밍
        setParam(code == '0' ? Param::Timing : (Param)(code - '1'));
        if (onEdited) onEdited();
        return true;
    }
    if (mods.isCommandDown()) return false;
    if (code == 'D' || code == 'd') { setTool(Tool::Draw); if (onEdited) onEdited(); return true; }
    if (code == 'S' || code == 's') { setTool(Tool::Select); if (onEdited) onEdited(); return true; }
    if (code == 'L' || code == 'l') { setTool(Tool::Line); if (onEdited) onEdited(); return true; }
    if (code == 'N' || code == 'n') { setTool(Tool::Note); if (onEdited) onEdited(); return true; }
    if (code == 'F' || code == 'f') { fitView(); return true; }
    return false;
}
