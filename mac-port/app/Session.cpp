#include "Session.h"

#include <cstring>
#include "Theme.h"
#include "world4vs.h"

using ui::T;

namespace {
bool isBuiltin(int mode) { return vslib::IsBuiltinSynthMode(mode); }

// 끝난 작업을 메시지 스레드로 돌려보낸다 (세션이 이미 없어졌으면 버린다)
void postBack(std::shared_ptr<std::atomic<bool>> alive, std::function<void()> fn) {
    juce::MessageManager::callAsync([alive, fn = std::move(fn)] { if (alive->load()) fn(); });
}
} // namespace

Session::Session() {
    vslib::CreateProject(proj);
    tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("VocalShifterMac");
    tempDir.createDirectory();
    // 엔진 분석 캐시 폴더 (끝에 구분자)
    vslib::SetTempDir((tempDir.getFullPathName() + juce::File::getSeparatorString()).toRawUTF8());
    mixBuf.reserve(1 << 16);
}

Session::~Session() {
    alive->store(false);
    playing = false;
    deviceManager.removeAudioCallback(&player);
    player.setSource(nullptr);
    juce::Thread::sleep(0);
}

juce::String Session::itemName(int i) const {
    if (auto* it = item(i)) return juce::File(juce::String::fromUTF8(it->fileName.c_str())).getFileNameWithoutExtension();
    return {};
}

int Session::totalSamples() const {
    int total = 0;
    for (int i = 0; i < proj->hdr.nItem; ++i)
        if (auto* it = proj->items[i].get()) total = juce::jmax(total, (int)proj->prjItems[i].offset + it->editSample());
    return total;
}

// ---- 파일 ------------------------------------------------------------------
// WAV가 아니거나 vslib가 못 읽는 WAV(float 등)는 24비트 PCM WAV로 바꿔 임시 폴더에 둔다.
juce::String Session::prepareWave(const juce::File& in, juce::File& wavOut, int& fs) const {
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(in));
    if (!r) return T("오디오 파일을 읽을 수 없습니다: ") + in.getFileName();
    fs = (int)r->sampleRate;
    const bool plainWav = in.hasFileExtension("wav") && !r->usesFloatingPointData &&
                          (r->bitsPerSample == 16 || r->bitsPerSample == 24) && r->numChannels <= 2;
    if (plainWav) { wavOut = in; return {}; }
    wavOut = tempDir.getNonexistentChildFile(in.getFileNameWithoutExtension(), ".wav", false);
    const int ch = (int)juce::jmin(2u, r->numChannels);
    std::unique_ptr<juce::AudioFormatWriter> w(juce::WavAudioFormat().createWriterFor(
        new juce::FileOutputStream(wavOut), r->sampleRate, (unsigned)ch, 24, {}, 0));
    if (!w) return T("임시 WAV를 만들 수 없습니다");
    juce::AudioBuffer<float> buf((int)r->numChannels, 1 << 15);
    for (juce::int64 pos = 0; pos < r->lengthInSamples;) {
        const int n = (int)juce::jmin<juce::int64>(buf.getNumSamples(), r->lengthInSamples - pos);
        r->read(&buf, 0, n, pos, true, true);
        juce::AudioBuffer<float> view(buf.getArrayOfWritePointers(), ch, n);
        w->writeFromAudioSampleBuffer(view, 0, n);
        pos += n;
    }
    return {};
}

void Session::addAudioAsync(const juce::File& f, std::function<void(juce::String)> done) {
    busy = T("분석 중 · ") + f.getFileNameWithoutExtension();
    sendChangeMessage();
    auto alive_ = alive;
    juce::Thread::launch([this, f, done, alive_] {
        juce::File wav;
        int fs = 0;
        juce::String err = prepareWave(f, wav, fs);
        std::unique_ptr<vslib::Project> tmp;
        if (err.isEmpty()) {
            vslib::CreateProject(tmp);
            tmp->hdr.sampFreq = fs;
            int idx = -1;
            const int r = vslib::AddItem(*tmp, wav.getFullPathName().toRawUTF8(), 0, 0.0, &idx);
            if (r != vslib::kOk || idx < 0) err = T("분석에 실패했습니다 (코드 ") + juce::String(r) + ")";
        }
        auto holder = std::make_shared<std::unique_ptr<vslib::Project>>(std::move(tmp));
        postBack(alive_, [this, err, f, done, holder] {
            busy.clear();
            juce::String e = err;
            if (e.isEmpty()) e = insertItem(std::move(*holder), f);
            sendChangeMessage();
            if (done) done(e);
        });
    });
}

juce::String Session::addAudioSync(const juce::File& f) {
    juce::File wav;
    int fs = 0;
    juce::String err = prepareWave(f, wav, fs);
    if (err.isNotEmpty()) return err;
    std::unique_ptr<vslib::Project> tmp;
    vslib::CreateProject(tmp);
    tmp->hdr.sampFreq = fs;
    int idx = -1;
    const int r = vslib::AddItem(*tmp, wav.getFullPathName().toRawUTF8(), 0, 0.0, &idx);
    if (r != vslib::kOk || idx < 0) return T("분석에 실패했습니다 (코드 ") + juce::String(r) + ")";
    err = insertItem(std::move(tmp), f);
    sendChangeMessage();
    return err;
}

juce::String Session::insertItem(std::unique_ptr<vslib::Project> tmp, const juce::File& source) {
    const juce::ScopedLock sl(lock);
    if (proj->hdr.nItem == 0) proj->hdr.sampFreq = tmp->hdr.sampFreq;
    else if (proj->hdr.sampFreq != tmp->hdr.sampFreq)
        return T("샘플레이트가 프로젝트와 다릅니다 (") + juce::String(tmp->hdr.sampFreq) + " Hz / " +
               juce::String(proj->hdr.sampFreq) + " Hz)";
    const int idx = proj->hdr.nItem;
    if (idx >= vslib::kMaxItems) return T("아이템을 더 넣을 수 없습니다");
    int track = 0;   // 아무 아이템도 쓰지 않는 첫 트랙
    for (bool used = true; used && track < vslib::kMaxTracks;) {
        used = false;
        for (int k = 0; k < proj->hdr.nItem; ++k) if (proj->items[k] && proj->prjItems[k].track == track) { used = true; ++track; break; }
    }
    if (track >= vslib::kMaxTracks) return T("트랙을 더 만들 수 없습니다");
    while (proj->hdr.nTrack <= track) vslib::AddTrack(*proj);
    proj->tracks[track].mute = 0;
    proj->tracks[track].solo = 0;
    proj->tracks[track].volume = 1.0;
    proj->tracks[track].pan = 0.0;
    vslib::PrjItem pi = tmp->prjItems[0];
    pi.track = track;
    pi.offset = 0.0;
    pi.selected = 0;
    int id = 1;
    for (bool used = true; used;) {   // 원본 AddPrjItemInit: 빈 번호
        used = false;
        for (int k = 0; k < proj->hdr.nItem; ++k) if (proj->prjItems[k].id == id) { used = true; ++id; break; }
    }
    pi.id = id;
    proj->prjItems[idx] = pi;
    proj->items[idx] = std::move(tmp->items[0]);
    proj->hdr.nItem = idx + 1;
    std::snprintf(proj->tracks[track].name, sizeof(proj->tracks[track].name), "%s",
                  source.getFileNameWithoutExtension().toRawUTF8());
    selected = idx;
    dirty = true;
    return {};
}

void Session::openProjectAsync(const juce::File& f, std::function<void(juce::String)> done) {
    pause();
    busy = T("여는 중 · ") + f.getFileNameWithoutExtension();
    sendChangeMessage();
    auto alive_ = alive;
    juce::Thread::launch([this, f, done, alive_] {
        std::unique_ptr<vslib::Project> tmp;
        const int r = vslib::OpenProject(tmp, f.getFullPathName().toRawUTF8());
        bool needEngine = false;
        if (r == vslib::kOk)
            for (int i = 0; i < tmp->hdr.nItem; ++i)
                if (tmp->items[i] && !isBuiltin(tmp->items[i]->hdr.synthMode)) needEngine = true;
        if (r == vslib::kOk && needEngine) vslib::UpdateItemTable(*tmp);   // 엔진 분석 (오래 걸림)
        auto holder = std::make_shared<std::unique_ptr<vslib::Project>>(std::move(tmp));
        postBack(alive_, [this, r, f, done, holder] {
            busy.clear();
            juce::String err;
            if (r != vslib::kOk || !*holder) {
                err = T("프로젝트를 열 수 없습니다 (코드 ") + juce::String(r) + ")";
            } else {
                const juce::ScopedLock sl(lock);
                proj = std::move(*holder);
                selected = proj->hdr.nItem > 0 ? 0 : -1;
                projectFile = f;
                dirty = false;
                undoStack.clear();
                redoStack.clear();
                playPos = 0;
            }
            sendChangeMessage();
            if (done) done(err);
        });
    });
}

juce::String Session::saveProject(const juce::File& f) {
    const juce::ScopedLock sl(lock);
    proj->hdr.flags |= 1;   // 상대 경로로 저장 (원본 옵션)
    const int r = vslib::SaveProject(*proj, f.getFullPathName().toRawUTF8());
    if (r != vslib::kOk) return T("저장하지 못했습니다 (코드 ") + juce::String(r) + ")";
    projectFile = f;
    dirty = false;
    sendChangeMessage();
    return {};
}

juce::String Session::exportMix(const juce::File& f) {
    pause();
    const int total = totalSamples();
    if (total <= 0) return T("내보낼 내용이 없습니다");
    f.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w(juce::WavAudioFormat().createWriterFor(
        new juce::FileOutputStream(f), sampleRate(), 2, 24, {}, 0));
    if (!w) return T("파일을 만들 수 없습니다: ") + f.getFileName();
    constexpr int kChunk = 8192;
    std::vector<double> buf((size_t)kChunk * 2);
    juce::AudioBuffer<float> out(2, kChunk);
    for (int pos = 0; pos < total; pos += kChunk) {
        const int n = juce::jmin(kChunk, total - pos);
        std::fill(buf.begin(), buf.end(), 0.0);
        {
            const juce::ScopedLock sl(lock);
            vslib::GetMixData(*proj, buf.data(), pos, n);
        }
        for (int s = 0; s < n; ++s) {
            out.setSample(0, s, (float)buf[(size_t)s * 2]);
            out.setSample(1, s, (float)buf[(size_t)s * 2 + 1]);
        }
        w->writeFromAudioSampleBuffer(out, 0, n);
    }
    return {};
}

juce::String Session::exportItem(int itemIndex, const juce::File& f, int start, int end) {
    pause();
    auto* it = item(itemIndex);
    if (!it) return T("아이템이 없습니다");
    const int total = start < end ? end - start : it->editSample();
    if (total <= 0) return T("내보낼 내용이 없습니다");
    f.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w(juce::WavAudioFormat().createWriterFor(
        new juce::FileOutputStream(f), it->hdr.sampFreq > 0 ? it->hdr.sampFreq : sampleRate(), 2, 24, {}, 0));
    if (!w) return T("파일을 만들 수 없습니다: ") + f.getFileName();
    vslib::MixMode mm;
    mm.mode = 5;
    mm.item = itemIndex;
    mm.start = start;
    mm.end = end;
    constexpr int kChunk = 8192;
    std::vector<double> buf((size_t)kChunk * 2);
    juce::AudioBuffer<float> out(2, kChunk);
    for (int pos = 0; pos < total; pos += kChunk) {
        const int n = juce::jmin(kChunk, total - pos);
        std::fill(buf.begin(), buf.end(), 0.0);
        {
            const juce::ScopedLock sl(lock);
            vslib::GetMixData(*proj, buf.data(), pos, n, mm);
        }
        for (int s = 0; s < n; ++s) {
            out.setSample(0, s, (float)buf[(size_t)s * 2]);
            out.setSample(1, s, (float)buf[(size_t)s * 2 + 1]);
        }
        w->writeFromAudioSampleBuffer(out, 0, n);
    }
    return {};
}

void Session::newProject() {
    pause();
    {
        const juce::ScopedLock sl(lock);
        vslib::CreateProject(proj);
        selected = -1;
        projectFile = juce::File();
        dirty = false;
        undoStack.clear();
        redoStack.clear();
        playPos = 0;
        loopA = 0;
        loopB = 0;
    }
    sendChangeMessage();
}

void Session::setSynthMode(int itemIndex, int mode, std::function<void(juce::String)> done) {
    auto* it = item(itemIndex);
    if (!it) return;
    {
        const juce::ScopedLock sl(lock);
        it->hdr.synthMode = (int16_t)mode;
        dirty = true;
    }
    if (isBuiltin(mode) || it->engine) { sendChangeMessage(); if (done) done({}); return; }
    // WORLD 엔진: 처음 한 번 분석 (오디오 스레드는 그동안 무음)
    busy = T("WORLD 분석 중 · ") + itemName(itemIndex);
    sendChangeMessage();
    auto alive_ = alive;
    juce::Thread::launch([this, done, alive_] {
        {
            const juce::ScopedLock sl(lock);
            vslib::UpdateItemTable(*proj);
        }
        postBack(alive_, [this, done] { busy.clear(); sendChangeMessage(); if (done) done({}); });
    });
}

void Session::setTrackMute(int itemIndex, bool mute) {
    if (!item(itemIndex)) return;
    const juce::ScopedLock sl(lock);
    proj->tracks[proj->prjItems[itemIndex].track].mute = mute ? 1 : 0;
    sendChangeMessage();
}

void Session::setItemOffset(int itemIndex, double seconds) {
    if (!item(itemIndex)) return;
    {
        const juce::ScopedLock sl(lock);
        proj->prjItems[itemIndex].offset = juce::jmax(0.0, std::round(seconds * sampleRate()));
        dirty = true;
    }
    sendChangeMessage();
}

void Session::setTempo(double bpm) {
    {
        const juce::ScopedLock sl(lock);
        proj->hdr.tempo = juce::jlimit(20.0, 400.0, bpm);
        dirty = true;
    }
    sendChangeMessage();
}

// 엔진 핸들은 아이템 번호에 묶여 있으므로, 번호가 바뀌면 닫았다가 다시 연다 (분석 캐시가 있어 빠르다)
void Session::reopenEngines() {
    bool need = false;
    for (int i = 0; i < proj->hdr.nItem; ++i)
        if (auto* it = proj->items[i].get(); it && !isBuiltin(it->hdr.synthMode)) need = true;
    if (!need) return;
    busy = T("WORLD 다시 준비 중");
    sendChangeMessage();
    auto alive_ = alive;
    juce::Thread::launch([this, alive_] {
        {
            const juce::ScopedLock sl(lock);
            vslib::UpdateItemTable(*proj);
        }
        postBack(alive_, [this] { busy.clear(); sendChangeMessage(); });
    });
}

void Session::removeItem(int itemIndex) {
    if (!item(itemIndex) || busy.isNotEmpty()) return;
    pause();
    {
        const juce::ScopedLock sl(lock);
        const int n = proj->hdr.nItem;
        for (int k = itemIndex; k < n; ++k)   // 번호가 바뀌는 아이템의 엔진은 닫는다
            if (auto* it = proj->items[k].get(); it && it->engine) { W4VS_CloseWaveFile(it->engine); it->engine = nullptr; }
        for (int k = itemIndex; k + 1 < n; ++k) {
            proj->prjItems[k] = proj->prjItems[k + 1];
            proj->items[k] = std::move(proj->items[k + 1]);
        }
        proj->prjItems[n - 1] = vslib::PrjItem{};
        proj->items[n - 1].reset();
        proj->hdr.nItem = n - 1;
        dirty = true;
        undoStack.clear();
        redoStack.clear();
        if (selected >= proj->hdr.nItem) selected = proj->hdr.nItem - 1;
    }
    sendChangeMessage();
    reopenEngines();
}

// ---- 재생 ------------------------------------------------------------------
void Session::attachAudio() {
    resampler = std::make_unique<juce::ResamplingAudioSource>(this, false, 2);
    player.setSource(resampler.get());
    deviceManager.initialiseWithDefaultDevices(0, 2);
    deviceManager.addAudioCallback(&player);
}

void Session::updateRatio() {
    if (auto* d = deviceManager.getCurrentAudioDevice()) deviceRate = d->getCurrentSampleRate();
    if (resampler && deviceRate > 0) resampler->setResamplingRatio(sampleRate() / deviceRate);
}

void Session::play() {
    const int total = totalSamples();
    if (total <= 0 || !resampler) return;
    if (playPos.load() >= total) playPos = 0;
    updateRatio();
    playing = true;
    sendChangeMessage();
}

void Session::pause() {
    if (!playing.exchange(false)) return;
    sendChangeMessage();
}

void Session::seek(juce::int64 samplePos) {
    playPos = juce::jlimit<juce::int64>(0, juce::jmax(0, totalSamples()), samplePos);
    sendChangeMessage();
}

void Session::prepareToPlay(int samplesPerBlockExpected, double) {
    mixBuf.reserve((size_t)juce::jmax(1 << 16, samplesPerBlockExpected * 8));
}

void Session::getNextAudioBlock(const juce::AudioSourceChannelInfo& info) {
    info.clearActiveBufferRegion();
    if (!playing.load()) return;
    const juce::ScopedTryLock sl(lock);
    if (!sl.isLocked()) return;
    const juce::int64 pos = playPos.load();
    const int total = totalSamples();
    if (pos >= total) { playing = false; return; }
    juce::int64 stop = total;
    const juce::int64 la = loopA.load(), lb = loopB.load();
    if (lb > la && pos < lb) stop = juce::jmin<juce::int64>(stop, lb);
    const int n = (int)juce::jmin<juce::int64>(info.numSamples, stop - pos);
    if (n <= 0) { playPos = la; return; }
    mixBuf.assign((size_t)n * 2, 0.0);
    vslib::GetMixData(*proj, mixBuf.data(), (int)pos, n);
    if (metronome) vslib::AddMetronome(*proj, mixBuf.data(), (int)pos, n, 0, 0.3);
    auto* buf = info.buffer;
    for (int ch = 0; ch < juce::jmin(2, buf->getNumChannels()); ++ch) {
        float* d = buf->getWritePointer(ch, info.startSample);
        for (int s = 0; s < n; ++s) d[s] = (float)juce::jlimit(-1.0, 1.0, mixBuf[(size_t)s * 2 + ch]);
    }
    playPos = (lb > la && pos + n >= lb) ? la : pos + n;
}

// ---- 되돌리기 ----------------------------------------------------------------
Session::Snap Session::snapOf(int itemIndex) const {
    Snap s;
    s.item = itemIndex;
    if (auto* it = item(itemIndex)) {
        s.ctrl = it->ctrl; s.notes = it->notes; s.nNote = it->hdr.nNote; s.time = it->time; s.rhythm = it->rhythm;
        s.labels = it->labels; s.nLabel = it->hdr.nLabel; s.hdr = it->hdr;
    }
    return s;
}

void Session::restore(const Snap& s) {
    auto* it = item(s.item);
    if (!it || it->ctrl.size() != s.ctrl.size()) return;
    {
        const juce::ScopedLock sl(lock);
        it->ctrl = s.ctrl;
        it->notes = s.notes;
        it->hdr.nNote = s.nNote;
        if (!s.time.empty()) {
            it->time = s.time;
            it->hdr.nTimeCtrl = (int32_t)s.time.size();
            it->rhythm = s.rhythm;
        }
        it->labels = s.labels;
        it->hdr.nLabel = s.nLabel;
        // 편집 명령이 고치는 헤더 값만 (유무성 문턱, EQ·HEQ 곡선)
        it->hdr._13a = s.hdr._13a;
        it->hdr._13e = s.hdr._13e;
        std::memcpy(it->hdr.brightCurve, s.hdr.brightCurve, sizeof(it->hdr.brightCurve));
        std::memcpy(it->hdr.clearCurve, s.hdr.clearCurve, sizeof(it->hdr.clearCurve));
        std::memcpy(it->hdr.heqCurve, s.hdr.heqCurve, sizeof(it->hdr.heqCurve));
    }
    selected = s.item;
    markEdited();
}

void Session::pushUndo(int itemIndex) {
    undoStack.push_back(snapOf(itemIndex));
    // 메모리 한도 약 300 MB (긴 음원은 단계 수가 줄어든다), 최대 100단계
    size_t bytes = 0;
    for (const auto& u : undoStack) bytes += u.ctrl.size() * sizeof(vslib::CtrlPnt);
    while (undoStack.size() > 1 && (undoStack.size() > 100 || bytes > ((size_t)300 << 20))) {
        bytes -= undoStack.front().ctrl.size() * sizeof(vslib::CtrlPnt);
        undoStack.erase(undoStack.begin());
    }
    redoStack.clear();
}

bool Session::undo() {
    if (undoStack.empty()) return false;
    Snap s = std::move(undoStack.back());
    undoStack.pop_back();
    redoStack.push_back(snapOf(s.item));
    restore(s);
    return true;
}

bool Session::redo() {
    if (redoStack.empty()) return false;
    Snap s = std::move(redoStack.back());
    redoStack.pop_back();
    undoStack.push_back(snapOf(s.item));
    restore(s);
    return true;
}

void Session::markEdited() {
    dirty = true;
    sendChangeMessage();
}
