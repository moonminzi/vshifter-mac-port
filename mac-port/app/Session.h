#pragma once
// 앱의 문서 상태: vslib 프로젝트, 재생, 파일 입출력, 되돌리기.
// 프로젝트는 메시지 스레드가 고치고 오디오 스레드가 믹스한다. 둘 다 lock을 잡는다
// (오디오 스레드는 tryLock: 편집 중인 아주 짧은 순간에는 그 블록을 무음으로 넘긴다).
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <functional>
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
    void newProject();
    void setSynthMode(int itemIndex, int mode, std::function<void(juce::String)> done);
    void setTrackMute(int itemIndex, bool mute);

    // 재생
    void attachAudio();
    juce::AudioDeviceManager& devices() { return deviceManager; }
    void play();
    void pause();
    void togglePlay() { isPlaying() ? pause() : play(); }
    void seek(juce::int64 samplePos);
    bool isPlaying() const { return playing.load(); }
    juce::int64 position() const { return playPos.load(); }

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
    struct Snap { int item; std::vector<int16_t> pit, fix; };
    Snap snapOf(int itemIndex) const;
    void restore(const Snap&);
    juce::String prepareWave(const juce::File& in, juce::File& wavOut, int& fs) const;
    juce::String insertItem(std::unique_ptr<vslib::Project> tmp, const juce::File& source);
    void updateRatio();

    std::unique_ptr<vslib::Project> proj;
    std::atomic<bool> playing{false};
    std::atomic<juce::int64> playPos{0};
    std::vector<double> mixBuf;
    double deviceRate = 44100.0;
    juce::AudioDeviceManager deviceManager;
    juce::AudioSourcePlayer player;
    std::unique_ptr<juce::ResamplingAudioSource> resampler;
    std::vector<Snap> undoStack, redoStack;
    juce::File tempDir;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
};
