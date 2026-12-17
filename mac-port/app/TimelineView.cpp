#include "TimelineView.h"
#include <cstring>
#include <cmath>
#include "Theme.h"

using namespace ui;

namespace {
juce::Colour trackTint(int t) { return juce::Colour::fromHSV(std::fmod(0.58f + 0.13f * (float)t, 1.0f), 0.45f, 0.9f, 1.0f); }
}

TimelineView::TimelineView(Session& session) : s(session) {
    setWantsKeyboardFocus(true);
    startTimerHz(30);
}

TimelineView::~TimelineView() { stopTimer(); }

const char* TimelineView::snapName(int u) {
    static const char* n[19] = {"온음표", "2분음표", "4분음표", "8분음표", "16분음표", "32분음표", "64분음표",
                                "점2분음표", "점4분음표", "점8분음표", "점16분음표", "점32분음표", "점64분음표",
                                "셋잇단 2분음표", "셋잇단 4분음표", "셋잇단 8분음표", "셋잇단 16분음표", "셋잇단 32분음표", "셋잇단 64분음표"};
    return n[juce::jlimit(0, 18, u)];
}

double TimelineView::beatSamples() const {
    const double bpm = s.tempo() > 0 ? s.tempo() : 120.0;
    return s.sampleRate() * 60.0 / bpm;   // 4분음표
}

double TimelineView::snapLength() const {
    const double q = beatSamples();
    const int u = juce::jlimit(0, 18, snapUnit);
    if (u <= 6) return q * 4.0 / (double)(1 << u);
    if (u <= 12) return q * 4.0 / (double)(1 << (u - 6)) * 1.5;     // 점음표: 2분부터
    return q * 4.0 / (double)(1 << (u - 12)) * 2.0 / 3.0;            // 셋잇단: 2분부터
}

double TimelineView::snapSample(double v) const {
    if (!snap) return v;
    const double u = snapLength();
    return u > 0 ? std::round(v / u) * u : v;
}

// ---- 배치 ----------------------------------------------------------------------
juce::Rectangle<int> TimelineView::ruler() const { return {kHeaderW, 0, getWidth() - kHeaderW, kRulerH}; }
juce::Rectangle<int> TimelineView::headers() const { return {0, kRulerH, kHeaderW, getHeight() - kRulerH}; }
juce::Rectangle<int> TimelineView::body() const { return {kHeaderW, kRulerH, getWidth() - kHeaderW, getHeight() - kRulerH}; }
float TimelineView::xOf(double sample) const { return (float)(kHeaderW + (sample - leftSample) / sampPerPx); }
double TimelineView::sampleAt(float x) const { return leftSample + (x - kHeaderW) * sampPerPx; }
float TimelineView::yOfTrack(int t) const { return kRulerH + (float)(t * trackH) - trackScroll; }
int TimelineView::trackAt(float y) const { return (int)std::floor((y - kRulerH + trackScroll) / trackH); }

juce::Rectangle<float> TimelineView::itemRect(int i) const {
    auto* it = s.item(i);
    if (!it) return {};
    const auto& pi = s.project().prjItems[i];
    const float x0 = xOf(pi.offset), x1 = xOf(pi.offset + it->editSample());
    const float y = yOfTrack(pi.track);
    return {x0, y + 3.0f, juce::jmax(3.0f, x1 - x0), (float)trackH - 6.0f};
}

int TimelineView::itemAt(juce::Point<float> p) const {
    for (int i = s.numItems() - 1; i >= 0; --i)   // 뒤에 그린 것(위에 보이는 것)부터
        if (itemRect(i).contains(p)) return i;
    return -1;
}

void TimelineView::resized() { clampView(); }

void TimelineView::clampView() {
    const double total = juce::jmax(s.totalSamples(), s.sampleRate() * 10);
    sampPerPx = juce::jlimit(1.0, juce::jmax(2.0, total / 100.0), sampPerPx);
    leftSample = juce::jlimit(0.0, juce::jmax(0.0, total - body().getWidth() * sampPerPx * 0.5), leftSample);
    const float maxScroll = juce::jmax(0.0f, (float)((s.numTracks() + 1) * trackH) - (float)body().getHeight());
    trackScroll = juce::jlimit(0.0f, maxScroll, trackScroll);
}

void TimelineView::scrollPage(int dir) {
    leftSample += dir * body().getWidth() * sampPerPx;
    clampView();
    repaint();
}

void TimelineView::scrollToEdge(bool end) {
    leftSample = end ? 1.0e18 : 0.0;
    clampView();
    repaint();
}

void TimelineView::zoomBy(double f) {
    const double centre = s.isPlaying() ? (double)s.position() : sampleAt(body().getCentreX());
    sampPerPx /= f;
    clampView();
    leftSample = centre - body().getWidth() * 0.5 * sampPerPx;
    clampView();
    repaint();
}

void TimelineView::zoomFit() {
    const double total = juce::jmax(s.totalSamples(), s.sampleRate() * 4);
    sampPerPx = total / juce::jmax(100, body().getWidth() - 20);
    leftSample = 0.0;
    clampView();
    repaint();
}

void TimelineView::zoomTracks(double f) {
    trackH = juce::jlimit(30, 220, (int)std::lround(trackH * f));
    clampView();
    repaint();
}

void TimelineView::setLeftSample(double s0) {
    leftSample = s0;
    clampView();
    lastScrolled = leftSample;
    repaint();
}

void TimelineView::selectAllItems() {
    selectedItems.clear();
    for (int i = 0; i < s.numItems(); ++i) selectedItems.insert(i);
    if (onSelectionChanged) onSelectionChanged();
    repaint();
}

void TimelineView::selectAllTracks() {
    selectedTracks.clear();
    for (int t = 0; t < s.numTracks(); ++t) selectedTracks.insert(t);
    repaint();
}

std::vector<int> TimelineView::trackSelection() const {
    std::set<int> t = selectedTracks;
    if (t.empty())
        for (int i : selectedItems) if (s.item(i)) t.insert(s.project().prjItems[i].track);
    return {t.begin(), t.end()};
}

int TimelineView::focusTrack() const {
    if (!selectedTracks.empty()) return *selectedTracks.begin();
    if (!selectedItems.empty() && s.item(*selectedItems.begin())) return s.project().prjItems[*selectedItems.begin()].track;
    if (s.item(s.selected)) return s.project().prjItems[s.selected].track;
    return 0;
}

void TimelineView::timerCallback() {
    const double pos = (double)s.position();
    if (s.isPlaying() && autoScroll) {
        const float x = xOf(pos);
        const auto b = body();
        if (autoScrollMode == 2) {
            leftSample = pos - b.getWidth() * 0.5 * sampPerPx;
            clampView();
        } else if (x > b.getRight() - 30 || x < b.getX()) {
            double to = pos - 30 * sampPerPx;
            if (autoScrollMode == 1) {
                const double bar = beatSamples() * juce::jmax(1, (int)s.project().hdr.beatNum);
                to = std::floor(pos / bar) * bar;
            }
            leftSample = to;
            clampView();
        }
    }
    if (onScrolled && std::abs(leftSample - lastScrolled) > 0.5) {
        lastScrolled = leftSample;
        onScrolled(leftSample);
    }
    if (pos != lastPlay || s.isPlaying()) { lastPlay = pos; repaint(); }
}

// ---- 그리기 --------------------------------------------------------------------
void TimelineView::paint(juce::Graphics& g) {
    g.fillAll(col::panel);
    const auto b = body();
    {
        juce::Graphics::ScopedSaveState ss(g);
        g.reduceClipRegion(b);
        // 트랙 줄
        for (int t = 0; t < s.numTracks() + 1; ++t) {
            const float y = yOfTrack(t);
            if (y > b.getBottom() || y + trackH < b.getY()) continue;
            if (t < s.numTracks() && selectedTracks.count(t)) {
                g.setColour(col::accent.withAlpha(0.05f));
                g.fillRect(juce::Rectangle<float>((float)b.getX(), y, (float)b.getWidth(), (float)trackH));
            }
            g.setColour(col::border);
            g.drawHorizontalLine((int)(y + trackH), (float)b.getX(), (float)b.getRight());
        }
        // 격자
        const double sr = juce::jmax(1, s.sampleRate());
        if (measureGrid) {
            const double beat = beatSamples();
            const int beatNum = juce::jmax(1, (int)s.project().hdr.beatNum);
            const double unit = snap && snapLength() / sampPerPx >= 6.0 ? snapLength() : beat;
            if (unit / sampPerPx >= 4.0) {
                for (double v = std::floor(leftSample / unit) * unit; xOf(v) < b.getRight(); v += unit) {
                    const bool bar = std::fmod(v + 0.5, beat * beatNum) < 1.0;
                    const bool onBeat = std::fmod(v + 0.5, beat) < 1.0;
                    g.setColour(juce::Colours::white.withAlpha(bar ? 0.10f : onBeat ? 0.05f : 0.025f));
                    g.drawVerticalLine((int)xOf(v), (float)b.getY(), (float)b.getBottom());
                }
            }
        }
        if (secondGrid) {
            const double step = sr * (sampPerPx * 80 / sr > 1 ? 10.0 : 1.0);
            for (double v = std::floor(leftSample / step) * step; xOf(v) < b.getRight(); v += step) {
                g.setColour(juce::Colours::white.withAlpha(0.05f));
                g.drawVerticalLine((int)xOf(v), (float)b.getY(), (float)b.getBottom());
            }
        }
        // 반복 구간
        if (s.hasLoop()) {
            const float xa = xOf((double)s.loopStart()), xbb = xOf((double)s.loopEnd());
            g.setColour(col::accent.withAlpha(0.06f));
            g.fillRect(juce::Rectangle<float>(xa, (float)b.getY(), xbb - xa, (float)b.getHeight()));
        }
        // 아이템
        for (int i = 0; i < s.numItems(); ++i) {
            auto r = itemRect(i);
            if (drag == Drag::Move && selectedItems.count(i))
                r = r.translated((float)(moveDelta / sampPerPx), (float)(moveTracks * trackH));
            if (r.getRight() < b.getX() || r.getX() > b.getRight() || r.getBottom() < b.getY() || r.getY() > b.getBottom()) continue;
            paintItem(g, i, r);
        }
        if (drag == Drag::Band) {
            const auto r = juce::Rectangle<float>(downPos, curPos);
            g.setColour(col::accent.withAlpha(0.10f));
            g.fillRect(r);
            g.setColour(col::accent.withAlpha(0.6f));
            g.drawRect(r, 1.0f);
        }
        const float px = xOf((double)s.position());
        g.setColour(playColour);
        g.fillRect(juce::Rectangle<float>(px - 0.75f, (float)b.getY(), 1.5f, (float)b.getHeight()));
    }
    paintRuler(g, ruler());
    paintHeaders(g, headers());
    g.setColour(col::panel);
    g.fillRect(0, 0, kHeaderW, kRulerH);
    g.setColour(col::muted);
    g.setFont(font(11.0f, true));
    g.drawText(T(tool == Tool::Edit ? "편집 도구" : "선택 도구") + (snap ? T(" · ") + T(snapName(snapUnit)) : juce::String()),
               juce::Rectangle<int>(8, 0, kHeaderW - 12, kRulerH), juce::Justification::centredLeft, true);
    g.setColour(col::border);
    g.drawHorizontalLine(kRulerH, 0, (float)getWidth());
    g.drawVerticalLine(kHeaderW, 0, (float)getHeight());
}

void TimelineView::paintRuler(juce::Graphics& g, juce::Rectangle<int> r) {
    g.setColour(col::panel);
    g.fillRect(r);
    juce::Graphics::ScopedSaveState ss(g);
    g.reduceClipRegion(r);
    g.setFont(mono(10.5f));
    const double beat = beatSamples();
    const int beatNum = juce::jmax(1, (int)s.project().hdr.beatNum);
    const double bar = beat * beatNum;
    int every = 1;
    while (bar * every / sampPerPx < 48.0 && every < 4096) every *= 2;
    for (int m = (int)std::floor(leftSample / bar); ; ++m) {
        const double v = m * bar;
        const float x = xOf(v);
        if (x > r.getRight()) break;
        if (m < 0 || m % every) continue;
        g.setColour(juce::Colours::white.withAlpha(0.25f));
        g.drawVerticalLine((int)x, (float)r.getY() + 12, (float)r.getBottom());
        g.setColour(col::muted);
        g.drawText(juce::String(m + 1), juce::Rectangle<float>(x + 3, (float)r.getY(), 60, 14), juce::Justification::centredLeft, false);
    }
    if (s.hasLoop()) {
        const float xa = xOf((double)s.loopStart()), xb = xOf((double)s.loopEnd());
        g.setColour(col::accent.withAlpha(0.35f));
        g.fillRect(juce::Rectangle<float>(xa, (float)r.getBottom() - 5, xb - xa, 5));
    }
    const float x = xOf((double)s.position());
    juce::Path tri;
    tri.addTriangle(x - 5, (float)r.getBottom() - 9, x + 5, (float)r.getBottom() - 9, x, (float)r.getBottom() - 1);
    g.setColour(juce::Colours::white);
    g.fillPath(tri);
}

void TimelineView::paintHeaders(juce::Graphics& g, juce::Rectangle<int> r) {
    juce::Graphics::ScopedSaveState ss(g);
    g.reduceClipRegion(r);
    g.setColour(col::sidebar);
    g.fillRect(r);
    auto& prj = s.project();
    for (int t = 0; t < s.numTracks(); ++t) {
        const float y = yOfTrack(t);
        if (y > r.getBottom() || y + trackH < r.getY()) continue;
        const auto& tr = prj.tracks[t];
        auto row = juce::Rectangle<float>(0, y, (float)kHeaderW, (float)trackH);
        if (selectedTracks.count(t)) {
            g.setColour(col::active);
            g.fillRect(row);
        }
        g.setColour(trackTint(t));
        g.fillRect(row.withWidth(3.0f).reduced(0, 4));
        g.setColour(col::text);
        g.setFont(font(12.5f, true));
        char name[0x41] = {};
        std::memcpy(name, tr.name, 0x40);
        g.drawText(juce::String(t + 1) + "  " + juce::String::fromUTF8(name), row.withTrimmedLeft(10).withHeight(22).translated(0, 4),
                   juce::Justification::centredLeft, true);
        // M / S
        auto btns = juce::Rectangle<float>(10, y + trackH - 24.0f, 22, 17);
        for (int k = 0; k < 2; ++k) {
            const bool on = k == 0 ? tr.mute != 0 : tr.solo != 0;
            const auto c = k == 0 ? col::danger : juce::Colour(0xffffcb6b);
            g.setColour(on ? c.withAlpha(0.85f) : col::raised);
            g.fillRoundedRectangle(btns, 4.0f);
            g.setColour(on ? juce::Colours::black : col::muted);
            g.setFont(font(10.5f, true));
            g.drawText(k == 0 ? "M" : "S", btns, juce::Justification::centred, false);
            btns.translate(26, 0);
        }
        g.setColour(col::faint);
        g.setFont(mono(10.0f));
        g.drawText(juce::String(juce::Decibels::gainToDecibels(tr.volume, -60.0), 1) + "dB  " +
                       (std::abs(tr.pan) < 0.005 ? juce::String("C") : (tr.pan < 0 ? "L" : "R") + juce::String((int)std::lround(std::abs(tr.pan) * 100))),
                   juce::Rectangle<float>(64, y + trackH - 25.0f, (float)kHeaderW - 70, 18), juce::Justification::centredRight, false);
        g.setColour(col::border);
        g.drawHorizontalLine((int)(y + trackH), 0, (float)kHeaderW);
    }
    // 빈 줄: 트랙 추가 안내
    const float y = yOfTrack(s.numTracks());
    g.setColour(col::faint);
    g.setFont(font(11.5f));
    g.drawText(T("+ 트랙 추가 (두 번 누르기)"), juce::Rectangle<float>(10, y, (float)kHeaderW - 14, (float)trackH),
               juce::Justification::centredLeft, false);
}

void TimelineView::paintItem(juce::Graphics& g, int i, juce::Rectangle<float> r) {
    auto* it = s.item(i);
    const auto& pi = s.project().prjItems[i];
    const bool sel = selectedItems.count(i) > 0;
    const bool editing = i == s.selected;
    const auto tint = trackTint(pi.track);
    const bool muted = s.project().tracks[pi.track].mute != 0;
    g.setColour(tint.withAlpha(muted ? 0.07f : sel ? 0.30f : 0.16f));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(sel ? col::text : editing ? tint : tint.withAlpha(0.55f));
    g.drawRoundedRectangle(r.reduced(0.5f), 5.0f, sel || editing ? 1.6f : 1.0f);
    // 파형: 편집 후 시간 → 원래 시간 → 제어점(5 ms)의 최대·최소
    const auto vis = r.getIntersection(body().toFloat());
    const float mid = r.getCentreY() + 6.0f, half = (r.getHeight() - 20.0f) * 0.5f;
    const double fs = juce::jmax(1, it->hdr.sampFreq), cps = juce::jmax(1, it->hdr.ctrlPntPs);
    const int n = (int)it->ctrl.size();
    g.setColour(tint.withAlpha(muted ? 0.25f : 0.75f));
    if (half > 3.0f)
        for (float x = std::floor(vis.getX()); x < vis.getRight(); x += 1.0f) {
            const double e0 = sampleAt(x) - pi.offset, e1 = sampleAt(x + 1.0f) - pi.offset;
            if (e1 <= 0 || e0 >= it->editSample()) continue;
            const int f0 = (int)(it->editToOrg(juce::jmax(0.0, e0)) * cps / fs);
            const int f1 = juce::jmax(f0 + 1, (int)(it->editToOrg(juce::jmax(0.0, e1)) * cps / fs));
            int hi = 0, lo = 0;
            for (int f = juce::jmax(0, f0); f < juce::jmin(n, f1); ++f) {
                const auto& c = it->ctrl[(size_t)f];
                hi = juce::jmax(hi, juce::jmax((int)c.wave[0], (int)c.wave[2]));
                lo = juce::jmin(lo, juce::jmin((int)c.wave[1], (int)c.wave[3]));
            }
            const float y0 = mid - half * juce::jlimit(0.0f, 1.0f, hi / 16384.0f);
            const float y1 = mid - half * juce::jlimit(-1.0f, 0.0f, lo / 16384.0f);
            g.fillRect(juce::Rectangle<float>(x, y0, 1.0f, juce::jmax(1.0f, y1 - y0)));
        }
    // 피치 곡선을 작게
    if (half > 8.0f) {
        juce::Path path;
        bool open = false;
        for (float x = std::floor(vis.getX()); x < vis.getRight(); x += 2.0f) {
            const double e = sampleAt(x) - pi.offset;
            if (e < 0 || e >= it->editSample()) { open = false; continue; }
            const int f = (int)(it->editToOrg(e) * cps / fs);
            if (f < 0 || f >= n || it->ctrl[(size_t)f].fixEdit != 0 || it->ctrl[(size_t)f].pitEdit <= 0) { open = false; continue; }
            const float y = r.getBottom() - 4.0f - (float)juce::jlimit(0.0, 1.0, (it->ctrl[(size_t)f].pitEdit - 3600.0) / 4800.0) * (r.getHeight() - 22.0f);
            if (!open) { path.startNewSubPath(x, y); open = true; }
            else path.lineTo(x, y);
        }
        g.setColour(col::accent.withAlpha(muted ? 0.3f : 0.9f));
        g.strokePath(path, juce::PathStrokeType(1.2f));
    }
    g.setColour(col::text.withAlpha(muted ? 0.5f : 1.0f));
    g.setFont(font(11.5f, true));
    g.drawText(s.itemName(i), juce::Rectangle<float>(juce::jmax(r.getX(), (float)body().getX()) + 6, r.getY() + 2, r.getWidth() - 10, 15),
               juce::Justification::centredLeft, true);
}

// ---- 마우스 ----------------------------------------------------------------------
void TimelineView::mouseMove(const juce::MouseEvent& e) {
    const auto p = e.position;
    if (p.x > kHeaderW && p.y > kRulerH && tool == Tool::Edit && itemAt(p) >= 0) setMouseCursor(juce::MouseCursor::DraggingHandCursor);
    else if (p.x > kHeaderW && p.y > kRulerH && tool == Tool::Select) setMouseCursor(juce::MouseCursor::IBeamCursor);
    else setMouseCursor(juce::MouseCursor::NormalCursor);
}

void TimelineView::mouseDown(const juce::MouseEvent& e) {
    grabKeyboardFocus();
    downPos = curPos = e.position;
    downSample = sampleAt(e.position.x);
    drag = Drag::None;
    moveDelta = 0.0;
    moveTracks = 0;
    if (e.mods.isMiddleButtonDown()) { drag = Drag::Pan; return; }
    const auto p = e.position;
    // 머리글: 트랙 고르기, M/S
    if (p.x < kHeaderW && p.y > kRulerH) {
        const int t = trackAt(p.y);
        if (t < 0 || t >= s.numTracks()) return;
        const float y = yOfTrack(t);
        const auto mute = juce::Rectangle<float>(10, y + trackH - 24.0f, 22, 17), solo = mute.translated(26, 0);
        if (mute.contains(p) || solo.contains(p)) {
            {
                const juce::ScopedLock sl(s.lock);
                auto& tr = s.project().tracks[t];
                if (mute.contains(p)) tr.mute = tr.mute ? 0 : 1;
                else tr.solo = tr.solo ? 0 : 1;
                s.dirty = true;
            }
            s.refreshAhead();
            s.sendChangeMessage();
            repaint();
            return;
        }
        if (e.mods.isPopupMenu()) {
            if (!selectedTracks.count(t)) { selectedTracks = {t}; }
            if (onContextMenu) onContextMenu(e.getPosition(), -1, t);
            return;
        }
        if (e.mods.isCommandDown() || e.mods.isShiftDown()) {
            if (selectedTracks.count(t)) selectedTracks.erase(t);
            else selectedTracks.insert(t);
        } else {
            selectedTracks = {t};
        }
        selectedItems.clear();
        for (int i = 0; i < s.numItems(); ++i)
            if (selectedTracks.count(s.project().prjItems[i].track)) selectedItems.insert(i);
        if (onSelectionChanged) onSelectionChanged();
        repaint();
        return;
    }
    // 눈금자: 재생 위치
    if (p.y <= kRulerH) {
        drag = Drag::Seek;
        s.seek((juce::int64)juce::jmax(0.0, snapSample(downSample)));
        return;
    }
    const int hit = itemAt(p);
    if (e.mods.isPopupMenu()) {
        if (hit >= 0 && !selectedItems.count(hit)) { selectedItems = {hit}; if (onSelectionChanged) onSelectionChanged(); }
        if (onContextMenu) onContextMenu(e.getPosition(), hit, trackAt(p.y));
        repaint();
        return;
    }
    if (tool == Tool::Edit) {
        if (hit >= 0) {
            if (e.mods.isCommandDown() || e.mods.isShiftDown()) {
                if (selectedItems.count(hit)) selectedItems.erase(hit);
                else selectedItems.insert(hit);
            } else if (!selectedItems.count(hit)) {
                selectedItems = {hit};
            }
            selectedTracks.clear();
            anchorOffset = s.project().prjItems[hit].offset;
            drag = selectedItems.count(hit) ? Drag::Move : Drag::None;
            if (onSelectionChanged) onSelectionChanged();
        } else {
            if (!e.mods.isCommandDown() && !e.mods.isShiftDown()) { selectedItems.clear(); selectedTracks.clear(); }
            drag = Drag::Band;
            if (onSelectionChanged) onSelectionChanged();
        }
    } else {
        drag = Drag::Range;
        rangeA = snapSample(downSample);
    }
    repaint();
}

void TimelineView::mouseDrag(const juce::MouseEvent& e) {
    curPos = e.position;
    switch (drag) {
    case Drag::Pan:
        leftSample -= (e.position.x - downPos.x) * sampPerPx;
        trackScroll -= e.position.y - downPos.y;
        downPos = e.position;
        clampView();
        break;
    case Drag::Seek:
        s.seek((juce::int64)juce::jmax(0.0, snapSample(sampleAt(e.position.x))));
        break;
    case Drag::Move: {
        const double raw = sampleAt(e.position.x) - downSample;
        moveDelta = (e.mods.isAltDown() ? anchorOffset + raw : snapSample(anchorOffset + raw)) - anchorOffset;
        double minOff = 1e300;
        for (int i : selectedItems) if (s.item(i)) minOff = juce::jmin(minOff, s.project().prjItems[i].offset);
        moveDelta = juce::jmax(moveDelta, -minOff);
        moveTracks = trackAt(e.position.y) - trackAt(downPos.y);
        int minTrack = 1 << 30;
        for (int i : selectedItems) if (s.item(i)) minTrack = juce::jmin(minTrack, (int)s.project().prjItems[i].track);
        moveTracks = juce::jmax(moveTracks, -minTrack);
        break;
    }
    case Drag::Range: {
        const double b = snapSample(sampleAt(e.position.x));
        s.setLoop((juce::int64)juce::jmax(0.0, juce::jmin(rangeA, b)), (juce::int64)juce::jmax(0.0, juce::jmax(rangeA, b)));
        break;
    }
    case Drag::Band:
    case Drag::None:
        break;
    }
    // 가장자리에서 저절로 넘김
    if (drag == Drag::Move || drag == Drag::Range || drag == Drag::Band) {
        const auto b = body();
        if (e.position.x > b.getRight() - 10) { leftSample += 12 * sampPerPx; clampView(); }
        if (e.position.x < b.getX() + 10 && leftSample > 0) { leftSample -= 12 * sampPerPx; clampView(); }
    }
    repaint();
}

void TimelineView::mouseUp(const juce::MouseEvent& e) {
    if (drag == Drag::Move && (std::abs(moveDelta) > 0.5 || moveTracks != 0)) {
        s.moveItems(itemSelection(), moveDelta, moveTracks);
    } else if (drag == Drag::Move && e.getDistanceFromDragStart() < 3 && !e.mods.isCommandDown() && !e.mods.isShiftDown()) {
        const int hit = itemAt(e.position);
        if (hit >= 0) { selectedItems = {hit}; if (onSelectionChanged) onSelectionChanged(); }
    } else if (drag == Drag::Band) {
        const auto r = juce::Rectangle<float>(downPos, curPos);
        if (r.getWidth() < 3 && r.getHeight() < 3) {
            s.seek((juce::int64)juce::jmax(0.0, snapSample(downSample)));   // 빈 곳을 누르면 재생 위치
        } else {
            for (int i = 0; i < s.numItems(); ++i)
                if (itemRect(i).intersects(r)) selectedItems.insert(i);
            if (onSelectionChanged) onSelectionChanged();
        }
    } else if (drag == Drag::Range && e.getDistanceFromDragStart() < 3) {
        s.clearLoop();
        s.seek((juce::int64)juce::jmax(0.0, snapSample(downSample)));
    }
    drag = Drag::None;
    moveDelta = 0.0;
    moveTracks = 0;
    repaint();
}

void TimelineView::mouseDoubleClick(const juce::MouseEvent& e) {
    const auto p = e.position;
    if (p.y <= kRulerH) return;
    const int t = trackAt(p.y);
    if (p.x < kHeaderW) {
        if (t >= s.numTracks()) { s.addTrack(); clampView(); }
        return;
    }
    const int hit = itemAt(p);
    if (hit >= 0) { if (onOpenItem) onOpenItem(hit); return; }
    if (t >= 0 && onAddAt) onAddAt(juce::jmin(t, s.numTracks()), juce::jmax(0.0, snapSample(sampleAt(p.x))));
}

void TimelineView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& w) {
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
        const double at = sampleAt(e.position.x);
        sampPerPx /= (1.0 + w.deltaY * 1.5);
        clampView();
        leftSample = at - (e.position.x - kHeaderW) * sampPerPx;
    } else if (e.mods.isAltDown()) {
        zoomTracks(1.0 + w.deltaY);
        return;
    } else if (e.mods.isShiftDown()) {
        leftSample -= w.deltaY * 400.0 * sampPerPx;
    } else {
        leftSample -= w.deltaX * 400.0 * sampPerPx;
        trackScroll -= w.deltaY * 300.0f;
    }
    clampView();
    repaint();
}

void TimelineView::mouseMagnify(const juce::MouseEvent& e, float scale) {
    const double at = sampleAt(e.position.x);
    sampPerPx /= scale;
    clampView();
    leftSample = at - (e.position.x - kHeaderW) * sampPerPx;
    clampView();
    repaint();
}

bool TimelineView::keyPressed(const juce::KeyPress& k) {
    const int c = k.getKeyCode();
    const auto mods = k.getModifiers();
    if ((c == juce::KeyPress::deleteKey || c == juce::KeyPress::backspaceKey) && !selectedItems.empty()) {
        auto v = itemSelection();
        selectedItems.clear();
        s.removeItems(v);
        if (onSelectionChanged) onSelectionChanged();
        return true;
    }
    if (mods.isCommandDown() && (c == 'A' || c == 'a')) { selectAllItems(); return true; }
    if (mods.isCommandDown() && (c == 'C' || c == 'c') && !selectedItems.empty()) { s.copyItems(itemSelection()); return true; }
    if (mods.isCommandDown() && (c == 'X' || c == 'x') && !selectedItems.empty()) {
        s.copyItems(itemSelection());
        auto v = itemSelection();
        selectedItems.clear();
        s.removeItems(v);
        if (onSelectionChanged) onSelectionChanged();
        return true;
    }
    if (mods.isCommandDown() && (c == 'V' || c == 'v') && s.hasItemClip()) {
        s.pasteItems(focusTrack(), (double)s.position());
        return true;
    }
    if (c == juce::KeyPress::returnKey && !selectedItems.empty()) { if (onOpenItem) onOpenItem(*selectedItems.begin()); return true; }
    if (!mods.isCommandDown()) {
        const auto ch = k.getTextCharacter();
        if (ch == '+' || ch == '=') { zoomBy(1.5); return true; }
        if (ch == '-' || ch == '_') { zoomBy(1.0 / 1.5); return true; }
        if (ch == 'e' || ch == 'E') { setTool(Tool::Edit); return true; }
        if (ch == 'r' || ch == 'R') { setTool(Tool::Select); return true; }
    }
    return false;
}

// ---- 편집 탭 --------------------------------------------------------------------
std::vector<juce::Rectangle<float>> EditTabBar::tabRects() const {
    std::vector<juce::Rectangle<float>> out;
    float x = 4.0f;
    const float avail = (float)getWidth() - 8.0f;
    const float w = names.isEmpty() ? 0.0f : juce::jlimit(70.0f, 200.0f, avail / (float)names.size());
    for (int k = 0; k < names.size(); ++k) {
        out.push_back({x, 3.0f, w - 4.0f, (float)getHeight() - 3.0f});
        x += w;
    }
    return out;
}

void EditTabBar::paint(juce::Graphics& g) {
    const auto rects = tabRects();
    for (int k = 0; k < names.size(); ++k) {
        const auto r = rects[(size_t)k];
        const bool on = k == current;
        juce::Path p;
        p.addRoundedRectangle(r.getX(), r.getY(), r.getWidth(), r.getHeight(), 7.0f, 7.0f, true, true, false, false);
        g.setColour(on ? col::panel : col::raised.withAlpha(0.6f));
        g.fillPath(p);
        g.setColour(on ? col::border.withAlpha(0.25f) : col::border);
        g.strokePath(p, juce::PathStrokeType(1.0f));
        if (on) { g.setColour(col::accent); g.fillRect(r.withHeight(2.0f).reduced(6.0f, 0)); }
        g.setColour(on ? col::text : col::muted);
        g.setFont(font(12.0f, on));
        g.drawText(names[k], r.withTrimmedLeft(10).withTrimmedRight(22), juce::Justification::centredLeft, true);
        g.setColour(col::faint);
        g.drawText(juce::String::fromUTF8("×"), r.withLeft(r.getRight() - 20), juce::Justification::centred, false);
    }
    g.setColour(col::faint.withAlpha(0.5f));   // 끌개
    const float cx = rects.empty() ? getWidth() * 0.5f : juce::jmax(rects.back().getRight() + 30.0f, getWidth() - 40.0f);
    for (int k = -1; k <= 1; ++k) g.fillEllipse(cx + k * 6.0f - 1.5f, getHeight() * 0.5f - 1.5f, 3.0f, 3.0f);
}

void EditTabBar::mouseMove(const juce::MouseEvent& e) {
    bool onTab = false;
    for (const auto& r : tabRects()) if (r.contains(e.position)) onTab = true;
    setMouseCursor(onTab ? juce::MouseCursor::NormalCursor : juce::MouseCursor::UpDownResizeCursor);
}

void EditTabBar::mouseDown(const juce::MouseEvent& e) {
    const auto rects = tabRects();
    for (int k = 0; k < (int)rects.size(); ++k) {
        const auto r = rects[(size_t)k];
        if (!r.contains(e.position)) continue;
        if (e.mods.isPopupMenu()) { if (onMenu) onMenu(k, e.getScreenPosition()); return; }
        if (e.mods.isMiddleButtonDown() || e.position.x > r.getRight() - 20) { if (onClose) onClose(k); return; }
        if (onSelect) onSelect(k);
        return;
    }
    resizing = true;
}

void EditTabBar::mouseDrag(const juce::MouseEvent& e) {
    if (resizing && onResize) onResize(e.getDistanceFromDragStartY(), false);
}

void EditTabBar::mouseUp(const juce::MouseEvent& e) {
    if (resizing && onResize) onResize(e.getDistanceFromDragStartY(), true);
    resizing = false;
}
