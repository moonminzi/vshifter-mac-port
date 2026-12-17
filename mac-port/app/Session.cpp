#include <algorithm>
#include "Session.h"

#include <cstring>
#include "Theme.h"
#include "analyzer.h"
#include "builtin_fft.h"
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
    // WORLD: 재생 블록(~10 ms)으로 잘게 불러도 한 번에 합성한 것과 같게 (원본 엔진은 호출 경계마다 프레임이 끼어 깨짐)
    W4VS_SetSeamless(1);
    vslib::CreateProject(proj);
    tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("VocalShifterMac");
    tempDir.createDirectory();
    // 엔진 분석 캐시 폴더 (끝에 구분자)
    vslib::SetTempDir((tempDir.getFullPathName() + juce::File::getSeparatorString()).toRawUTF8());
    mixBuf.reserve(1 << 16);
}

class Session::RenderThread : public juce::Thread {
public:
    explicit RenderThread(Session& s) : juce::Thread("vs-render"), owner(s) {}
    void run() override {
        while (!threadShouldExit()) {
            if (!owner.renderStep()) owner.renderWake.wait(20);
        }
    }
private:
    Session& owner;
};

Session::~Session() {
    alive->store(false);
    playing = false;
    if (renderThread) { renderThread->signalThreadShouldExit(); renderWake.signal(); renderThread->stopThread(2000); }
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
    int track = 0;   // 아무 아이템도 쓰지 않는 첫 트랙 (타임라인에서 고른 트랙이 있으면 그 트랙)
    const bool targeted = addTrackTarget >= 0 && addTrackTarget < proj->hdr.nTrack;
    if (targeted) track = addTrackTarget;
    else
    for (bool used = true; used && track < vslib::kMaxTracks;) {
        used = false;
        for (int k = 0; k < proj->hdr.nItem; ++k) if (proj->items[k] && proj->prjItems[k].track == track) { used = true; ++track; break; }
    }
    if (track >= vslib::kMaxTracks) return T("트랙을 더 만들 수 없습니다");
    const bool fresh = track >= proj->hdr.nTrack;
    while (proj->hdr.nTrack <= track) vslib::AddTrack(*proj);
    if (fresh) {
        proj->tracks[track].mute = 0;
        proj->tracks[track].solo = 0;
        proj->tracks[track].volume = 1.0;
        proj->tracks[track].pan = 0.0;
    }
    vslib::PrjItem pi = tmp->prjItems[0];
    pi.track = track;
    pi.offset = targeted ? juce::jmax(0.0, std::round(addOffsetTarget)) : 0.0;
    addTrackTarget = -1;
    addOffsetTarget = 0.0;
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
    bool nameIt = !targeted;
    if (targeted) {   // 기본 이름(TrackNNN)인 빈 트랙이면 파일 이름으로
        int users = 0;
        for (int k = 0; k < idx; ++k) if (proj->prjItems[k].track == track) ++users;
        nameIt = users == 0 && juce::String(proj->tracks[track].name).startsWith("Track");
    }
    if (nameIt)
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
                spectra.clear();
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
        while (proj->hdr.nTrack < juce::jlimit(1, 64, initialTracks)) vslib::AddTrack(*proj);
        selected = -1;
        projectFile = juce::File();
        dirty = false;
        undoStack.clear();
        redoStack.clear();
        playPos = 0;
        loopA = 0;
        loopB = 0;
        spectra.clear();
    }
    sendChangeMessage();
}

void Session::setSynthMode(int itemIndex, int mode, std::function<void(juce::String)> done) {
    refreshAhead();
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
    refreshAhead();
    if (!item(itemIndex)) return;
    const juce::ScopedLock sl(lock);
    proj->tracks[proj->prjItems[itemIndex].track].mute = mute ? 1 : 0;
    sendChangeMessage();
}

void Session::setItemOffset(int itemIndex, double seconds) {
    refreshAhead();
    if (!item(itemIndex)) return;
    {
        const juce::ScopedLock sl(lock);
        proj->prjItems[itemIndex].offset = juce::jmax(0.0, std::round(seconds * sampleRate()));
        dirty = true;
    }
    sendChangeMessage();
}

void Session::setTempo(double bpm) {
    refreshAhead();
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
        spectra.erase(proj->items[itemIndex].get());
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
        dropUndoItems({ itemIndex });
        if (selected >= proj->hdr.nItem) selected = proj->hdr.nItem - 1;
    }
    sendChangeMessage();
    reopenEngines();
}

// ---- 타임라인 ---------------------------------------------------------------------
int Session::freeItemId() const {
    int id = 1;
    for (bool used = true; used;) {
        used = false;
        for (int k = 0; k < proj->hdr.nItem; ++k) if (proj->prjItems[k].id == id) { used = true; ++id; break; }
    }
    return id;
}

void Session::closeEnginesFrom(int itemIndex) {
    for (int k = juce::jmax(0, itemIndex); k < proj->hdr.nItem; ++k)
        if (auto* it = proj->items[k].get(); it && it->engine) { W4VS_CloseWaveFile(it->engine); it->engine = nullptr; }
}

double Session::itemEnd(int i) const {
    auto* it = item(i);
    return it ? proj->prjItems[i].offset + it->editSample() : 0.0;
}

int Session::addTrack() {
    int t = -1;
    {
        const juce::ScopedLock sl(lock);
        if (vslib::AddTrack(*proj) != vslib::kOk) return -1;
        t = proj->hdr.nTrack - 1;
        dirty = true;
    }
    sendChangeMessage();
    return t;
}

void Session::moveItems(const std::vector<int>& items, double delta, int deltaTrack) {
    refreshAhead();
    if (items.empty()) return;
    {
        const juce::ScopedLock sl(lock);
        // 맨 앞 아이템이 0 앞으로, 트랙이 0 앞으로 나가지 않게 함께 막는다
        for (int i : items) if (item(i)) {
            delta = juce::jmax(delta, -proj->prjItems[i].offset);
            deltaTrack = juce::jmax(deltaTrack, -proj->prjItems[i].track);
            deltaTrack = juce::jmin(deltaTrack, vslib::kMaxTracks - 1 - proj->prjItems[i].track);
        }
        for (int i : items) if (item(i)) {
            auto& pi = proj->prjItems[i];
            pi.offset = std::round(pi.offset + delta);
            pi.track += deltaTrack;
            while (proj->hdr.nTrack <= pi.track) vslib::AddTrack(*proj);
        }
        dirty = true;
    }
    sendChangeMessage();
}

std::vector<int> Session::moveTracks(std::vector<int> tracks, int dir) {
    refreshAhead();
    std::sort(tracks.begin(), tracks.end());
    const int nt = numTracks();
    if (tracks.empty() || (dir < 0 && tracks.front() <= 0) || (dir > 0 && tracks.back() >= nt - 1)) return tracks;
    {
        const juce::ScopedLock sl(lock);
        auto swapTracks = [&](int a, int b) {
            std::swap(proj->tracks[(size_t)a], proj->tracks[(size_t)b]);
            for (int i = 0; i < numItems(); ++i) {
                auto& t = proj->prjItems[i].track;
                if (t == a) t = b;
                else if (t == b) t = a;
            }
        };
        if (dir < 0) for (int t : tracks) swapTracks(t, t - 1);
        else for (auto k = tracks.rbegin(); k != tracks.rend(); ++k) swapTracks(*k, *k + 1);
        dirty = true;
    }
    for (int& t : tracks) t += dir < 0 ? -1 : 1;
    sendChangeMessage();
    return tracks;
}

void Session::placeItem(int i, int track, double offset) {
    refreshAhead();
    if (!item(i)) return;
    {
        const juce::ScopedLock sl(lock);
        track = juce::jlimit(0, vslib::kMaxTracks - 1, track);
        while (proj->hdr.nTrack <= track) vslib::AddTrack(*proj);
        proj->prjItems[i].track = track;
        proj->prjItems[i].offset = juce::jmax(0.0, std::round(offset));
        dirty = true;
    }
    sendChangeMessage();
}

void Session::removeItems(std::vector<int> items) {
    refreshAhead();
    std::sort(items.begin(), items.end());
    items.erase(std::unique(items.begin(), items.end()), items.end());
    if (items.empty() || busy.isNotEmpty()) return;
    pause();
    {
        const juce::ScopedLock sl(lock);
        closeEnginesFrom(items.front());
        int w = items.front();
        const int n = proj->hdr.nItem;
        for (int r = items.front(); r < n; ++r) {
            if (std::binary_search(items.begin(), items.end(), r)) {
                spectra.erase(proj->items[r].get());
                proj->items[r].reset();
                continue;
            }
            if (w != r) { proj->prjItems[w] = proj->prjItems[r]; proj->items[w] = std::move(proj->items[r]); }
            ++w;
        }
        for (int k = w; k < n; ++k) { proj->prjItems[k] = vslib::PrjItem{}; proj->items[k].reset(); }
        proj->hdr.nItem = w;
        dirty = true;
        dropUndoItems(items);
        if (selected >= proj->hdr.nItem) selected = proj->hdr.nItem - 1;
    }
    sendChangeMessage();
    reopenEngines();
}

void Session::removeTracks(std::vector<int> tracks) {
    refreshAhead();
    std::sort(tracks.begin(), tracks.end());
    tracks.erase(std::unique(tracks.begin(), tracks.end()), tracks.end());
    if (tracks.empty() || busy.isNotEmpty()) return;
    std::vector<int> doomed;
    for (int i = 0; i < numItems(); ++i)
        if (std::binary_search(tracks.begin(), tracks.end(), proj->prjItems[i].track)) doomed.push_back(i);
    removeItems(doomed);
    {
        const juce::ScopedLock sl(lock);
        std::vector<int> newIndex((size_t)proj->hdr.nTrack, -1);
        int w = 0;
        for (int r = 0; r < proj->hdr.nTrack; ++r) {
            if (std::binary_search(tracks.begin(), tracks.end(), r)) continue;
            proj->tracks[w] = proj->tracks[r];
            newIndex[(size_t)r] = w++;
        }
        for (int k = w; k < proj->hdr.nTrack; ++k) proj->tracks[k] = vslib::Track{};
        proj->hdr.nTrack = w;
        if (w == 0) vslib::AddTrack(*proj);
        for (int i = 0; i < proj->hdr.nItem; ++i) proj->prjItems[i].track = juce::jmax(0, newIndex[(size_t)proj->prjItems[i].track]);
        dirty = true;
    }
    sendChangeMessage();
}

void Session::copyItems(const std::vector<int>& items) {
    const juce::ScopedLock sl(lock);
    clip.clear();
    clipTracks.clear();
    clipIsTracks = false;
    double minOff = 1e300;
    int minTrack = 1 << 30;
    for (int i : items) if (item(i)) { minOff = juce::jmin(minOff, proj->prjItems[i].offset); minTrack = juce::jmin(minTrack, proj->prjItems[i].track); }
    for (int i : items) {
        if (!item(i)) continue;
        ClipItem c;
        vslib::CopyItem(c.item, *proj->items[i]);
        c.pi = proj->prjItems[i];
        c.relTrack = c.pi.track - minTrack;
        c.relOffset = c.pi.offset - minOff;
        clip.push_back(std::move(c));
    }
}

void Session::copyTracks(const std::vector<int>& tracks) {
    const juce::ScopedLock sl(lock);
    clip.clear();
    clipTracks.clear();
    clipIsTracks = true;
    auto sorted = tracks;
    std::sort(sorted.begin(), sorted.end());
    for (size_t k = 0; k < sorted.size(); ++k) {
        const int t = sorted[k];
        if (t < 0 || t >= proj->hdr.nTrack) continue;
        const int rel = (int)clipTracks.size();
        clipTracks.push_back(proj->tracks[t]);
        for (int i = 0; i < proj->hdr.nItem; ++i) {
            if (!item(i) || proj->prjItems[i].track != t) continue;
            ClipItem c;
            vslib::CopyItem(c.item, *proj->items[i]);
            c.pi = proj->prjItems[i];
            c.relTrack = rel;
            c.relOffset = c.pi.offset;
            clip.push_back(std::move(c));
        }
    }
}

juce::String Session::pasteItems(int track, double offset) {
    if (clip.empty() || clipIsTracks) return T("붙여넣을 아이템이 없습니다");
    if (busy.isNotEmpty()) return {};
    {
        const juce::ScopedLock sl(lock);
        if (proj->hdr.nItem + (int)clip.size() > vslib::kMaxItems) return T("아이템을 더 넣을 수 없습니다");
        track = juce::jmax(0, track);
        int first = -1;
        for (auto& c : clip) {
            const int t = track + c.relTrack;
            if (t >= vslib::kMaxTracks) return T("트랙을 더 만들 수 없습니다");
            while (proj->hdr.nTrack <= t) vslib::AddTrack(*proj);
            std::unique_ptr<vslib::Item> copy;
            vslib::CopyItem(copy, *c.item);
            vslib::PrjItem pi = c.pi;
            pi.track = t;
            pi.offset = std::round(juce::jmax(0.0, offset) + c.relOffset);
            pi.selected = 0;
            pi.id = freeItemId();
            const int idx = proj->hdr.nItem;
            proj->prjItems[idx] = pi;
            proj->items[idx] = std::move(copy);
            proj->hdr.nItem = idx + 1;
            if (first < 0) first = idx;
        }
        selected = first;
        dirty = true;
    }
    sendChangeMessage();
    reopenEngines();
    return {};
}

juce::String Session::pasteTracks() {
    if (clipTracks.empty() || !clipIsTracks) return T("붙여넣을 트랙이 없습니다");
    if (busy.isNotEmpty()) return {};
    {
        const juce::ScopedLock sl(lock);
        if (proj->hdr.nTrack + (int)clipTracks.size() > vslib::kMaxTracks) return T("트랙을 더 만들 수 없습니다");
        if (proj->hdr.nItem + (int)clip.size() > vslib::kMaxItems) return T("아이템을 더 넣을 수 없습니다");
        const int base = proj->hdr.nTrack;
        for (const auto& tr : clipTracks) {
            vslib::AddTrack(*proj);
            proj->tracks[proj->hdr.nTrack - 1] = tr;
            proj->tracks[proj->hdr.nTrack - 1].solo = 0;
        }
        for (auto& c : clip) {
            std::unique_ptr<vslib::Item> copy;
            vslib::CopyItem(copy, *c.item);
            vslib::PrjItem pi = c.pi;
            pi.track = base + c.relTrack;
            pi.selected = 0;
            pi.id = freeItemId();
            const int idx = proj->hdr.nItem;
            proj->prjItems[idx] = pi;
            proj->items[idx] = std::move(copy);
            proj->hdr.nItem = idx + 1;
        }
        dirty = true;
    }
    sendChangeMessage();
    reopenEngines();
    return {};
}

// ---- 원본 트랙·아이템 메뉴 -----------------------------------------------------------
juce::String Session::duplicateItem(int itemIndex) {
    auto* src = item(itemIndex);
    if (!src || busy.isNotEmpty()) return T("복사할 아이템이 없습니다");
    std::unique_ptr<vslib::Item> copy;
    {
        const juce::ScopedLock sl(lock);
        if (proj->hdr.nItem >= vslib::kMaxItems) return T("아이템을 더 넣을 수 없습니다");
        vslib::CopyItem(copy, *src);
        int track = 0;
        for (bool used = true; used && track < vslib::kMaxTracks;) {
            used = false;
            for (int k = 0; k < proj->hdr.nItem; ++k) if (proj->items[k] && proj->prjItems[k].track == track) { used = true; ++track; break; }
        }
        if (track >= vslib::kMaxTracks) return T("트랙을 더 만들 수 없습니다");
        while (proj->hdr.nTrack <= track) vslib::AddTrack(*proj);
        const auto& srcTrack = proj->tracks[proj->prjItems[itemIndex].track];
        auto& tr = proj->tracks[track];
        tr = srcTrack;
        tr.solo = 0;
        std::snprintf(tr.name, sizeof(tr.name), "%.50s copy", srcTrack.name);
        vslib::PrjItem pi = proj->prjItems[itemIndex];
        pi.track = track;
        pi.selected = 0;
        int id = 1;
        for (bool used = true; used;) {
            used = false;
            for (int k = 0; k < proj->hdr.nItem; ++k) if (proj->prjItems[k].id == id) { used = true; ++id; break; }
        }
        pi.id = id;
        const int idx = proj->hdr.nItem;
        proj->prjItems[idx] = pi;
        proj->items[idx] = std::move(copy);
        proj->hdr.nItem = idx + 1;
        selected = idx;
        dirty = true;
    }
    sendChangeMessage();
    reopenEngines();
    return {};
}

juce::String Session::exportTrack(int track, const juce::File& f) {
    pause();
    const int total = totalSamples();
    if (total <= 0) return T("내보낼 내용이 없습니다");
    f.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w(juce::WavAudioFormat().createWriterFor(
        new juce::FileOutputStream(f), sampleRate(), 2, 24, {}, 0));
    if (!w) return T("파일을 만들 수 없습니다: ") + f.getFileName();
    vslib::MixMode mm;
    mm.mode = 3;
    mm.track = track;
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

void Session::peakLevelAsync(std::function<void(double, int)> done) {
    pause();
    busy = T("최대 음량 확인 중");
    sendChangeMessage();
    auto alive_ = alive;
    juce::Thread::launch([this, done, alive_] {
        const int total = totalSamples();
        double peak = 0.0;
        int at = 0;
        constexpr int kChunk = 8192;
        std::vector<double> buf((size_t)kChunk * 2);
        for (int pos = 0; pos < total && alive_->load(); pos += kChunk) {
            const int n = juce::jmin(kChunk, total - pos);
            std::fill(buf.begin(), buf.end(), 0.0);
            {
                const juce::ScopedLock sl(lock);
                vslib::GetMixData(*proj, buf.data(), pos, n);
            }
            for (int s = 0; s < n * 2; ++s)
                if (std::abs(buf[(size_t)s]) > peak) { peak = std::abs(buf[(size_t)s]); at = pos + s / 2; }
        }
        postBack(alive_, [this, done, peak, at] { busy.clear(); sendChangeMessage(); if (done) done(peak, at); });
    });
}

void Session::replaceItem(int itemIndex, std::unique_ptr<vslib::Item> fresh) {
    refreshAhead();
    {
        const juce::ScopedLock sl(lock);
        auto& slot = proj->items[itemIndex];
        if (slot && slot->engine) { W4VS_CloseWaveFile(slot->engine); slot->engine = nullptr; }
        spectra.erase(slot.get());
        slot = std::move(fresh);
        undoStack.clear();
        redoStack.clear();
        dirty = true;
    }
    sendChangeMessage();
    reopenEngines();
}

void Session::reloadItemAsync(int itemIndex, bool keepEdits, std::function<void(juce::String)> done) {
    auto* old = item(itemIndex);
    if (!old || busy.isNotEmpty()) return;
    pause();
    const std::string path = old->fileName;
    const int fs = sampleRate();
    busy = T("다시 불러오는 중 · ") + itemName(itemIndex);
    sendChangeMessage();
    auto alive_ = alive;
    juce::Thread::launch([this, path, fs, itemIndex, keepEdits, done, alive_] {
        std::unique_ptr<vslib::Project> tmp;
        vslib::CreateProject(tmp);
        tmp->hdr.sampFreq = fs;
        int idx = -1;
        const int r = vslib::AddItem(*tmp, path.c_str(), 0, 0.0, &idx);
        auto holder = std::make_shared<std::unique_ptr<vslib::Project>>(std::move(tmp));
        postBack(alive_, [this, r, idx, itemIndex, keepEdits, done, holder] {
            busy.clear();
            juce::String err;
            auto* old = item(itemIndex);
            if (r != vslib::kOk || idx < 0 || !old) {
                err = T("원래 파일을 다시 읽지 못했습니다 (코드 ") + juce::String(r) + ")";
            } else {
                auto fresh = std::move((*holder)->items[(size_t)idx]);
                if (keepEdits) {
                    const juce::ScopedLock sl(lock);
                    vslib::CopyItemEditPrm(*fresh, *old);
                    fresh->notes = old->notes;
                    fresh->hdr.nNote = old->hdr.nNote;
                    fresh->labels = old->labels;
                    fresh->hdr.nLabel = old->hdr.nLabel;
                } else {
                    fresh->hdr.synthMode = old->hdr.synthMode;
                }
                replaceItem(itemIndex, std::move(fresh));
            }
            sendChangeMessage();
            if (done) done(err);
        });
    });
}

void Session::reanalyzePitchAsync(int itemIndex, int lowNote, int highNote, std::function<void(juce::String)> done) {
    auto* old = item(itemIndex);
    if (!old || busy.isNotEmpty()) return;
    pause();
    std::shared_ptr<vslib::Item> work;
    {
        const juce::ScopedLock sl(lock);
        std::unique_ptr<vslib::Item> c;
        vslib::CopyItem(c, *old);
        work = std::move(c);
    }
    work->hdr.pitchLow = (uint16_t)juce::jlimit(0, 127, lowNote);
    work->hdr.pitchWidth = (uint16_t)juce::jlimit(12, 127 - work->hdr.pitchLow, highNote - lowNote);
    work->hdr.flags |= 2;   // 분석 파라미터 지정됨
    busy = T("피치 다시 분석 중 · ") + itemName(itemIndex);
    sendChangeMessage();
    auto alive_ = alive;
    juce::Thread::launch([this, work, itemIndex, done, alive_] {
        const auto keep = work->ctrl;
        const auto keepTime = work->time;
        vslib::ana::AnalyzeItem(*work, work->hdr.analyzeMode, 0);
        // 피치 말고 다른 편집 값은 그대로 (원본 재분석은 피치·유무성만 새로 잡는다)
        for (size_t i = 0; i < work->ctrl.size() && i < keep.size(); ++i) {
            auto& a = work->ctrl[i];
            const auto& b = keep[i];
            a.frm = b.frm; a.breathiness = b.breathiness; a.brightness = b.brightness; a.clearness = b.clearness;
            a.dynEdit = b.dynEdit; a.vol = b.vol; a.pan = b.pan; a.heq = b.heq;
        }
        work->time = keepTime;
        work->hdr.nTimeCtrl = (int32_t)keepTime.size();
        vslib::UpdateRhythmTimeCtrl(*work);
        postBack(alive_, [this, work, itemIndex, done] {
            busy.clear();
            if (item(itemIndex)) {
                std::unique_ptr<vslib::Item> fresh;
                vslib::CopyItem(fresh, *work);
                fresh->wave = std::move(work->wave);
                replaceItem(itemIndex, std::move(fresh));
            }
            sendChangeMessage();
            if (done) done({});
        });
    });
}

// ---- 스펙트럼 (원본 175 InitItemSpcData(item, 24, 84, 5, 100) + AnalyzeItemSpc) -----------------
// 원본 vslib 스펙트럼 분석은 이식하지 않았다. 같은 용도(편집 화면 뒤 음색 그림)로 단시간 푸리에 변환을 쓴다.
void Session::analyzeSpectrumAsync(int itemIndex, std::function<void(juce::String)> done) {
    auto* it = item(itemIndex);
    if (!it || busy.isNotEmpty()) return;
    if (it->wave.empty()) { if (done) done(T("원음 데이터가 없습니다")); return; }
    const int fs = it->hdr.sampFreq, ps = it->hdr.ctrlPntPs > 0 ? it->hdr.ctrlPntPs : vslib::kFramesPerSecond;
    const int frames = (int)it->ctrl.size();
    auto mono = std::make_shared<std::vector<float>>(it->wave.size() / 2);
    for (size_t i = 0; i < mono->size(); ++i) (*mono)[i] = (float)(0.5 * (it->wave[i * 2] + it->wave[i * 2 + 1]));
    const vslib::Item* key = it;
    busy = T("스펙트럼 분석 중 · ") + itemName(itemIndex);
    sendChangeMessage();
    auto alive_ = alive;
    juce::Thread::launch([this, mono, fs, ps, frames, key, itemIndex, done, alive_] {
        auto sp = std::make_shared<Spectrum>();
        sp->frames = frames;
        sp->mag.assign((size_t)frames * Spectrum::kBins, 0);
        const int N = fs > 64000 ? 8192 : 4096;
        vslib::BuiltinRealFft fft(N);
        std::vector<double> win((size_t)N), buf((size_t)N), pw((size_t)N / 2 + 1);
        double wsum = 0;
        for (int i = 0; i < N; ++i) { win[(size_t)i] = 0.5 - 0.5 * std::cos(2.0 * juce::MathConstants<double>::pi * i / N); wsum += win[(size_t)i]; }
        std::vector<double> kOf(Spectrum::kBins);
        for (int b = 0; b < Spectrum::kBins; ++b)
            kOf[(size_t)b] = 440.0 * std::pow(2.0, (Spectrum::kLo + b * Spectrum::kStep - 6900) / 1200.0) * N / fs;
        const int total = (int)mono->size();
        for (int f = 0; f < frames && alive_->load(); ++f) {
            const int c = (int)((double)f * fs / ps + 0.5 * fs / ps);
            for (int i = 0; i < N; ++i) {
                const int k = c - N / 2 + i;
                buf[(size_t)i] = (k >= 0 && k < total ? (*mono)[(size_t)k] : 0.0f) * win[(size_t)i];
            }
            fft.forward(buf);
            pw[0] = buf[0] * buf[0];
            pw[(size_t)N / 2] = buf[1] * buf[1];
            for (int k = 1; k < N / 2; ++k) pw[(size_t)k] = buf[(size_t)k * 2] * buf[(size_t)k * 2] + buf[(size_t)k * 2 + 1] * buf[(size_t)k * 2 + 1];
            uint8_t* row = sp->mag.data() + (size_t)f * Spectrum::kBins;
            for (int b = 0; b < Spectrum::kBins; ++b) {
                const double k = kOf[(size_t)b];
                const int k0 = (int)k;
                if (k0 + 1 >= N / 2) break;
                const double t = k - k0;
                const double p = pw[(size_t)k0] * (1 - t) + pw[(size_t)k0 + 1] * t;
                const double amp = 2.0 * std::sqrt(p) / wsum;
                const double dbv = 20.0 * std::log10(amp + 1e-12);
                row[b] = (uint8_t)juce::jlimit(0, 255, (int)((dbv + 90.0) / 90.0 * 255.0));
            }
        }
        postBack(alive_, [this, sp, key, itemIndex, done] {
            busy.clear();
            if (item(itemIndex) == key) spectra[key] = sp;
            sendChangeMessage();
            if (done) done({});
        });
    });
}

void Session::deleteSpectrum(int itemIndex) {
    spectra.erase(item(itemIndex));
    sendChangeMessage();
}

std::shared_ptr<Session::Spectrum> Session::spectrum(int itemIndex) const {
    auto f = spectra.find(item(itemIndex));
    return f == spectra.end() ? nullptr : f->second;
}

// ---- 재생 ------------------------------------------------------------------
void Session::startRenderer() {
    if (renderThread) return;
    ring.assign((size_t)kRingFrames * 2, 0.0f);
    ringNext.assign((size_t)kRingFrames, 0);
    mixBuf.reserve((size_t)kChunk * 2);
    renderThread = std::make_unique<RenderThread>(*this);
    renderThread->startThread(juce::Thread::Priority::high);
}

void Session::attachAudio() {
    startRenderer();
    resampler = std::make_unique<juce::ResamplingAudioSource>(this, false, 2);
    player.setSource(resampler.get());
    deviceManager.initialiseWithDefaultDevices(0, 2);
    deviceManager.addAudioCallback(&player);
}

void Session::updateRatio() {
    if (auto* d = deviceManager.getCurrentAudioDevice()) deviceRate = d->getCurrentSampleRate();
    if (resampler && deviceRate > 0) resampler->setResamplingRatio(sampleRate() / deviceRate);
}

bool Session::itemRange(juce::int64& a, juce::int64& b) const {
    auto* it = item(selected);
    if (!it) return false;
    a = (juce::int64)proj->prjItems[selected].offset;
    b = a + it->editSample();
    return b > a;
}

void Session::restartRender() {
    { const juce::ScopedLock rl(ringLock); ++reqGen; }
    renderWake.signal();
}

void Session::refreshAhead() {
    { const juce::ScopedLock rl(ringLock); ++softReq; }
    renderWake.signal();
}

void Session::play() {
    const int total = totalSamples();
    if (total <= 0 || !renderThread) return;
    {
        const juce::ScopedLock rl(ringLock);
        if (playPos.load() >= total) playPos = 0;
        juce::int64 ia, ib;
        if (limitToItem.load() && itemRange(ia, ib) && (playPos.load() < ia || playPos.load() >= ib)) playPos = ia;
        ++reqGen;
    }
    updateRatio();
    playing = true;
    renderWake.signal();
    sendChangeMessage();
}

void Session::pause() {
    if (!playing.exchange(false)) return;
    sendChangeMessage();
}

void Session::seek(juce::int64 samplePos) {
    {
        const juce::ScopedLock rl(ringLock);
        playPos = juce::jlimit<juce::int64>(0, juce::jmax(0, totalSamples()), samplePos);
        ++reqGen;
    }
    renderWake.signal();
    sendChangeMessage();
}

void Session::prepareToPlay(int, double) {}

// 렌더 스레드: 재생 순서대로 (반복 구간·아이템 한정 포함) 링을 채운다
bool Session::renderStep() {
    if (!playing.load()) return false;
    juce::int64 pos, room;
    int gen;
    {
        const juce::ScopedLock rl(ringLock);
        if (ringGen != reqGen) {               // 위치가 바뀜: 처음부터
            ringGen = reqGen;
            readIdx = writeIdx = 0;
            endIdx = -1;
            renderPos = playPos.load();
            softDone = softReq;
        } else if (softDone != softReq) {      // 편집: 곧 나올 부분만 남기고 다시 렌더
            softDone = softReq;
            if (endIdx < 0 && writeIdx > readIdx + kKeepFrames) {
                writeIdx = readIdx + kKeepFrames;
                renderPos = ringNext[(size_t)((writeIdx - 1) % kRingFrames)];
            }
        }
        if (endIdx >= 0) return false;
        room = juce::jmin<juce::int64>(kAheadFrames - (writeIdx - readIdx), kRingFrames - (writeIdx - readIdx));
        if (room <= 0) return false;
        pos = renderPos;
        gen = ringGen;
    }
    juce::int64 next = pos;
    int n = 0;
    bool ended = false;
    {
        const juce::ScopedLock sl(lock);
        const int total = totalSamples();
        juce::int64 stop = total;
        const juce::int64 la = loopA.load(), lb = repeat.load() ? loopB.load() : la;
        if (lb > la && pos < lb) stop = juce::jmin<juce::int64>(stop, lb);
        juce::int64 ia, ib;
        if (pos >= total) ended = true;
        else if (limitToItem.load() && itemRange(ia, ib)) {
            stop = juce::jmin<juce::int64>(stop, ib);
            if (pos >= ib && !(lb > la)) ended = true;
        }
        if (!ended) {
            n = (int)juce::jmin<juce::int64>(juce::jmin<juce::int64>(kChunk, room), stop - pos);
            if (n <= 0) {
                if (lb > la) { next = la; n = 0; }
                else ended = true;
            } else {
                mixBuf.assign((size_t)n * 2, 0.0);
                if (soloEdit.load() && item(selected)) {
                    vslib::MixMode mm;
                    mm.mode = 4;
                    mm.item = selected;
                    vslib::GetMixData(*proj, mixBuf.data(), (int)pos, n, mm);
                } else {
                    vslib::GetMixData(*proj, mixBuf.data(), (int)pos, n);
                }
                if (metronome) vslib::AddMetronome(*proj, mixBuf.data(), (int)pos, n, metronomeType, metronomeVolume);
                next = (lb > la && pos + n >= lb) ? la : pos + n;
            }
        }
    }
    const juce::ScopedLock rl(ringLock);
    if (gen != ringGen || reqGen != ringGen || pos != renderPos) return true;   // 그사이 위치·편집이 바뀜: 버리고 다시
    if (softDone != softReq) return true;
    if (ended) { endIdx = writeIdx; return false; }
    for (int s = 0; s < n; ++s) {
        const size_t k = (size_t)((writeIdx + s) % kRingFrames);
        ring[2 * k] = (float)juce::jlimit(-1.0, 1.0, mixBuf[(size_t)s * 2]);
        ring[2 * k + 1] = (float)juce::jlimit(-1.0, 1.0, mixBuf[(size_t)s * 2 + 1]);
        ringNext[k] = s + 1 < n ? pos + s + 1 : next;
    }
    writeIdx += n;
    renderPos = next;
    return true;
}

void Session::getNextAudioBlock(const juce::AudioSourceChannelInfo& info) {
    info.clearActiveBufferRegion();
    if (!playing.load()) return;
    const juce::ScopedLock rl(ringLock);   // 링 잠금은 몇 마이크로초만 잡히므로 기다린다 (tryLock은 그 블록을 무음으로 만든다)
    if (ringGen != reqGen) { renderWake.signal(); return; }   // 새 위치에서 채우는 중
    const int n = (int)juce::jmin<juce::int64>(info.numSamples, writeIdx - readIdx);
    auto* buf = info.buffer;
    for (int ch = 0; ch < juce::jmin(2, buf->getNumChannels()); ++ch) {
        float* d = buf->getWritePointer(ch, info.startSample);
        for (int s = 0; s < n; ++s) d[s] = ring[2 * (size_t)((readIdx + s) % kRingFrames) + ch];
    }
    if (n > 0) {
        playPos = ringNext[(size_t)((readIdx + n - 1) % kRingFrames)];
        readIdx += n;
    }
    if (endIdx >= 0 && readIdx >= endIdx) playing = false;
    renderWake.signal();
}

// ---- 되돌리기 ----------------------------------------------------------------
void Session::dropUndoItems(const std::vector<int>& removed) {
    auto remap = [&removed](std::vector<Snap>& st) {
        std::vector<Snap> keep;
        for (auto& sn : st) {
            if (std::binary_search(removed.begin(), removed.end(), sn.item)) continue;
            sn.item -= (int)(std::lower_bound(removed.begin(), removed.end(), sn.item) - removed.begin());
            keep.push_back(std::move(sn));
        }
        st = std::move(keep);
    };
    remap(undoStack);
    remap(redoStack);
}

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
    while (undoStack.size() > 1 && (undoStack.size() > juce::jmax<size_t>(1, undoLimit) || bytes > ((size_t)300 << 20))) {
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
    refreshAhead();
    sendChangeMessage();
}
