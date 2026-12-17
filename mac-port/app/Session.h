#pragma once
// 앱의 문서 상태: vslib 프로젝트, 재생, 파일 입출력, 되돌리기.
// 프로젝트는 메시지 스레드가 고치고 렌더 스레드가 믹스한다. 둘 다 lock을 잡는다.
// 렌더 스레드는 재생 위치보다 ~0.5 초 앞서 링 버퍼를 채우고, 오디오 스레드는 링에서 꺼내기만 한다
// (WORLD 합성은 블록 하나가 장치 버퍼 시간(약 10ms)을 넘길 때가 있어, 오디오 스레드에서 바로 돌리면 소리가 깨진다).
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "vslib.h"

class Session : public juce::AudioSource, public juce::ChangeBroadcaster {
public:
    Session();
    ~Session() override;

    juce::CriticalSection lock;
    vslib::Project& project() { return *proj; }
    int numItems() const { return proj->hdr.nItem; }
    vslib::Item* item(int i) const { return i >= 0 && i < proj->hdr.nItem ? proj->items[i].get() : nullptr; }
    juce::String itemName(int i) const;
    int sampleRate() const { return proj->hdr.sampFreq; }
    int totalSamples() const;

    int selected = -1;
    juce::File projectFile;
    bool dirty = false;
    juce::String busy;   // 비어 있지 않으면 백그라운드 작업 중 (화면에 표시)

    // 파일 (메시지 스레드에서 부르고, 무거운 일은 백그라운드). done(오류 문자열, 빈 값이면 성공)
    void addAudioAsync(const juce::File& f, std::function<void(juce::String)> done);
    juce::String addAudioSync(const juce::File& f);
    void openProjectAsync(const juce::File& f, std::function<void(juce::String)> done);
    juce::String saveProject(const juce::File& f);
    juce::String exportMix(const juce::File& f);
    // 원본 f0333 모드 5: 아이템 하나만, 트랙 볼륨·팬 없이. start<end 면 아이템 원본 샘플 [start, end) 만
    juce::String exportItem(int itemIndex, const juce::File& f, int start = 0, int end = 0);
    void newProject();
    void setSynthMode(int itemIndex, int mode, std::function<void(juce::String)> done);
    void setTrackMute(int itemIndex, bool mute);
    vslib::Track* trackOf(int itemIndex) { return item(itemIndex) ? &proj->tracks[proj->prjItems[itemIndex].track] : nullptr; }
    void setItemOffset(int itemIndex, double seconds);
    void removeItem(int itemIndex);
    // 타임라인 (원본 주 창): 트랙 추가·삭제, 아이템 옮기기, 트랙·아이템 클립보드
    int numTracks() const { return proj->hdr.nTrack; }
    int addTrack();                                                        // 원본 92. 새 트랙 번호, 실패하면 -1
    void moveItems(const std::vector<int>& items, double deltaSamples, int deltaTrack);
    void placeItem(int itemIndex, int track, double offsetSamples);
    void removeItems(std::vector<int> items);
    void removeTracks(std::vector<int> tracks);                            // 트랙과 그 위의 아이템
    std::vector<int> moveTracks(std::vector<int> tracks, int dir);         // 원본 40/41: 위·아래로. 옮긴 뒤 번호
    void copyItems(const std::vector<int>& items);                         // 원본 99~101
    void copyTracks(const std::vector<int>& tracks);                       // 원본 86~88
    juce::String pasteItems(int track, double offsetSamples);              // 가장 앞 아이템이 offset 에 오도록
    juce::String pasteTracks();                                            // 맨 끝에 새 트랙으로
    bool hasItemClip() const { return !clip.empty() && !clipIsTracks; }
    bool hasTrackClip() const { return clipIsTracks && !clipTracks.empty(); }   // 빈 트랙만 복사해도 붙여넣기 된다
    double itemEnd(int itemIndex) const;                                   // 프로젝트 샘플
    int initialTracks = 1;                                                 // 확장 설정: 새 프로젝트의 트랙 수
    int addTrackTarget = -1;                                               // 다음 오디오 추가를 놓을 트랙 (-1: 빈 트랙)
    double addOffsetTarget = 0.0;

    // 원본 트랙·아이템 메뉴
    juce::String duplicateItem(int itemIndex);                  // 아이템 복사 → 새 트랙에 붙여넣기 (CopyItem)
    juce::String exportTrack(int track, const juce::File& f);   // 원본 95: 트랙 하나만 (믹스 모드 3)
    void peakLevelAsync(std::function<void(double peak, int atSample)> done);   // 원본 26: 최대 음량 확인
    // 원본 112/113: 원래 파일을 다시 읽는다. keepEdits 면 편집 값을 옮긴다 (CopyItemEditPrm)
    void reloadItemAsync(int itemIndex, bool keepEdits, std::function<void(juce::String)> done);
    // 원본 114: 피치 탐색 범위(MIDI 노트)를 바꿔 다시 분석. 피치 말고 다른 편집 값은 유지한다
    void reanalyzePitchAsync(int itemIndex, int lowNote, int highNote, std::function<void(juce::String)> done);

    // 스펙트럼 (원본 175/176 InitItemSpcData·AnalyzeItemSpc: 편집 화면 뒤에 깔리는 음색 그림)
    // 프레임(5 ms)마다 cent 2400..10780 을 20 cent 간격 (419 칸) dB 로. 0..255 = -90..0 dB
    struct Spectrum {
        int frames = 0;
        static constexpr int kLo = 2400, kStep = 20, kBins = 420;
        std::vector<uint8_t> mag;     // frames × kBins
        double ratio = 0.5;           // 진하기 0..1 (원본 GetSpcRatio/4096 의 제곱근)
        uint8_t at(int f, int b) const { return mag[(size_t)f * kBins + (size_t)b]; }
    };
    void analyzeSpectrumAsync(int itemIndex, std::function<void(juce::String)> done);
    void deleteSpectrum(int itemIndex);
    std::shared_ptr<Spectrum> spectrum(int itemIndex) const;

    // 템포·메트로놈 (재생에만 섞는다. 내보내기에는 넣지 않음)
    bool metronome = false;
    double tempo() const { return proj->hdr.tempo; }
    void setTempo(double bpm);

    // 재생
    void attachAudio();
    void startRenderer();   // 미리 렌더 스레드만 (attachAudio가 부른다; 장치 없는 재생 시험용)
    juce::AudioDeviceManager& devices() { return deviceManager; }
    void play();
    void pause();
    void togglePlay() { isPlaying() ? pause() : play(); }
    void seek(juce::int64 samplePos);
    bool isPlaying() const { return playing.load(); }
    // 반복 구간 (원본 192~194). a < b 일 때 재생이 b 에 닿으면 a 로 돌아간다
    void setLoop(juce::int64 a, juce::int64 b) { loopA = a; loopB = b; refreshAhead(); sendChangeMessage(); }
    void clearLoop() { loopA = loopB = 0; refreshAhead(); sendChangeMessage(); }
    // 앞서 렌더해 둔 소리를 버린다: 편집·설정이 바뀌면 refreshAhead (곧 들리는 ~90ms만 남김), 위치가 바뀌면 restartRender
    void refreshAhead();
    void restartRender();
    bool hasLoop() const { return loopB.load() > loopA.load(); }
    juce::int64 loopStart() const { return loopA.load(); }
    juce::int64 loopEnd() const { return loopB.load(); }
    juce::int64 position() const { return playPos.load(); }
    // 원본 160 솔로 (편집 중인 아이템만 재생), 161 아이템 안에서만 재생
    std::atomic<bool> soloEdit{false}, limitToItem{false};
    std::atomic<bool> repeat{true};   // 원본 58 리피트 재생: 끄면 반복 구간을 지나쳐 계속 재생
    double metronomeVolume = 0.3;
    int metronomeType = 0;   // 0 사인 1 톱니 2 임펄스 (원본 AddMetronome)
    size_t undoLimit = 100;

    // 되돌리기 (선택 아이템의 피치·유무성 편집)
    void pushUndo(int itemIndex);
    bool undo();
    bool redo();
    bool canUndo() const { return !undoStack.empty(); }
    bool canRedo() const { return !redoStack.empty(); }
    void markEdited();

    void prepareToPlay(int samplesPerBlockExpected, double sampleRate) override;
    void releaseResources() override {}
    void getNextAudioBlock(const juce::AudioSourceChannelInfo&) override;

private:
    // 되돌리기: 아이템의 제어점 전체와 노트 표를 통째로 보관
    struct Snap { int item = -1; std::vector<vslib::CtrlPnt> ctrl; std::vector<uint8_t> notes; int32_t nNote = 0;
                  std::vector<vslib::TimeCtrl> time; std::vector<double> rhythm;
                  std::vector<uint8_t> labels; int32_t nLabel = 0; vslib::ItemHeader hdr{}; };
    Snap snapOf(int itemIndex) const;
    void restore(const Snap&);
    juce::String prepareWave(const juce::File& in, juce::File& wavOut, int& fs) const;
    juce::String insertItem(std::unique_ptr<vslib::Project> tmp, const juce::File& source);
    void updateRatio();
    void reopenEngines();
    void dropUndoItems(const std::vector<int>& removedSorted);   // 지운 아이템의 기록만 빼고 번호를 당긴다

    std::unique_ptr<vslib::Project> proj;
    std::atomic<bool> playing{false};
    std::atomic<juce::int64> playPos{0};
    std::atomic<juce::int64> loopA{0}, loopB{0};
    std::vector<double> mixBuf;
    // 미리 렌더 링 버퍼 (프레임 단위 절대 번호, ringLock 안에서만 고친다)
    static constexpr int kRingFrames = 1 << 16, kAheadFrames = 24576, kKeepFrames = 4096, kChunk = 1024;
    class RenderThread;
    std::unique_ptr<RenderThread> renderThread;
    juce::CriticalSection ringLock;
    std::vector<float> ring;                 // L,R
    std::vector<juce::int64> ringNext;       // 이 프레임 다음의 재생 위치
    juce::int64 readIdx = 0, writeIdx = 0, endIdx = -1;
    juce::int64 renderPos = 0;               // 다음에 렌더할 프로젝트 위치
    int reqGen = 0, ringGen = -1, softReq = 0, softDone = 0;
    juce::WaitableEvent renderWake;
    bool renderStep();                       // 렌더 스레드: 한 덩어리 채우면 true
    double deviceRate = 44100.0;
    juce::AudioDeviceManager deviceManager;
    juce::AudioSourcePlayer player;
    std::unique_ptr<juce::ResamplingAudioSource> resampler;
    std::vector<Snap> undoStack, redoStack;
    std::map<const vslib::Item*, std::shared_ptr<Spectrum>> spectra;
    struct ClipItem { std::unique_ptr<vslib::Item> item; vslib::PrjItem pi{}; int relTrack = 0; double relOffset = 0; };
    std::vector<ClipItem> clip;
    std::vector<vslib::Track> clipTracks;
    bool clipIsTracks = false;
    int freeItemId() const;
    void closeEnginesFrom(int itemIndex);
    void replaceItem(int itemIndex, std::unique_ptr<vslib::Item> fresh);
    bool itemRange(juce::int64& a, juce::int64& b) const;
    juce::File tempDir;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
};
