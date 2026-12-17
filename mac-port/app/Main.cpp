#include <juce_gui_extra/juce_gui_extra.h>
#include "MainComponent.h"
#include <thread>
#include <atomic>
#include <cstdio>

// 실행:
//   VocalShifterMac                       보통 실행
//   VocalShifterMac --snapshot out.png [음원.wav ...] [--demo-edit]
//       창·오디오 장치 없이 1440×900 화면을 그려 PNG로 저장하고 끝낸다 (CI 화면 확인용).
//   VocalShifterMac --playtest 음원.wav [합성모드] [블록]
//       장치 없이 실제 재생 경로(미리 렌더 링 → 오디오 콜백)를 실시간 속도로 돌려,
//       끊긴 프레임 수와 한 번에 통째로 믹스한 결과와의 차이를 출력한다. 중간중간 편집 잠금도 흉내 낸다.
class VocalShifterMacApp : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const juce::String&) override {
        const auto args = getCommandLineParameterArray();
        const int si = args.indexOf("--snapshot");
        if (si >= 0) {
            juce::MessageManager::callAsync([this, args, si] { setApplicationReturnValue(snapshot(args, si)); quit(); });
            return;
        }
        const int pi = args.indexOf("--playtest");
        if (pi >= 0) {
            juce::MessageManager::callAsync([this, args, pi] { setApplicationReturnValue(playtest(args, pi)); quit(); });
            return;
        }
        mainWindow.reset(new MainWindow(getApplicationName()));
    }
    void shutdown() override { mainWindow = nullptr; }
    void systemRequestedQuit() override { quit(); }

    static int playtest(const juce::StringArray& args, int pi) {
        Session s;
        s.startRenderer();
        const auto wav = juce::File::getCurrentWorkingDirectory().getChildFile(args[pi + 1]);
        if (auto err = s.addAudioSync(wav); err.isNotEmpty()) { std::fprintf(stderr, "add failed\n"); return 2; }
        const int mode = args.size() > pi + 2 ? args[pi + 2].getIntValue() : 1;
        const int blk = args.size() > pi + 3 ? args[pi + 3].getIntValue() : 480;
        {
            const juce::ScopedLock sl(s.lock);
            s.project().items[0]->hdr.synthMode = (int16_t)mode;
            vslib::UpdateItemTable(s.project());
        }
        const int total = s.totalSamples(), fs = s.sampleRate();
        std::vector<double> ref((size_t)total * 2);
        vslib::GetMixData(s.project(), ref.data(), 0, total);
        // 편집 흉내: 0.2 초마다 프로젝트 잠금을 30ms 잡는다
        std::atomic<bool> stop{false};
        std::thread editor([&] {
            while (!stop) { juce::Thread::sleep(200); const juce::ScopedLock sl(s.lock); juce::Thread::sleep(30); }
        });
        juce::AudioBuffer<float> buf(2, blk);
        std::vector<float> got;
        got.reserve((size_t)total * 2 + 4096);
        int underrunBlocks = 0, blocks = 0, startBlocks = 0;
        juce::int64 underrunFrames = 0;
        s.play();
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        while (s.isPlaying()) {
            const juce::int64 before = s.position();
            juce::AudioSourceChannelInfo info(&buf, 0, blk);
            s.getNextAudioBlock(info);
            const juce::int64 adv = s.position() - before;
            const int n = (int)juce::jlimit<juce::int64>(0, blk, adv);
            if (got.empty() && n == 0) { ++startBlocks; }            // 재생 직후 첫 덩어리를 기다리는 동안 (시작 지연)
            else if (n < blk && s.position() < total) { ++underrunBlocks; underrunFrames += blk - n; }
            for (int k = 0; k < n; ++k) { got.push_back(buf.getSample(0, k)); got.push_back(buf.getSample(1, k)); }
            ++blocks;
            const double due = t0 + blocks * 1000.0 * blk / fs;   // 실시간 속도
            const double now = juce::Time::getMillisecondCounterHiRes();
            if (due > now) juce::Thread::sleep((int)(due - now));
        }
        stop = true;
        editor.join();
        double maxDiff = 0;
        const size_t m = juce::jmin(got.size(), ref.size());
        for (size_t k = 0; k < m; ++k) maxDiff = juce::jmax(maxDiff, std::abs((double)got[k] - (double)(float)juce::jlimit(-1.0, 1.0, ref[k])));
        // WORLD(엔진) 모드는 무성음에 난수 잡음을 써서 렌더할 때마다 값이 달라진다 → 차이 대신 샘플 간 튐을 비교
        double jumpRef = 0, jumpGot = 0;
        for (size_t k = 2; k < ref.size(); k += 2) jumpRef = juce::jmax(jumpRef, std::abs(ref[k] - ref[k - 2]));
        for (size_t k = 2; k < got.size(); k += 2) jumpGot = juce::jmax(jumpGot, std::abs((double)got[k] - (double)got[k - 2]));
        const bool engine = !vslib::IsBuiltinSynthMode(mode);
        std::printf("maxJump ref=%.4f play=%.4f\n", jumpRef, jumpGot);
        std::printf("playtest mode=%d blk=%d startDelayBlocks=%d frames=%d/%d underrunBlocks=%d underrunFrames=%lld maxDiff=%.3g\n",
                    mode, blk, startBlocks, (int)(got.size() / 2), total, underrunBlocks, (long long)underrunFrames, maxDiff);
        const bool same = engine ? jumpGot <= jumpRef * 1.5 + 0.02 : maxDiff == 0;
        return underrunBlocks == 0 && got.size() == ref.size() && same ? 0 : 1;
    }

    static int snapshot(const juce::StringArray& args, int si) {
        const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile(args[si + 1]);
        juce::Array<juce::File> wavs;
        bool demo = false;
        for (int k = si + 2; k < args.size(); ++k) {
            if (args[k] == "--demo-edit") demo = true;
            else wavs.add(juce::File::getCurrentWorkingDirectory().getChildFile(args[k]));
        }
        MainComponent mc(false);
        mc.setSize(1440, 900);
        for (int k = 0; k < wavs.size(); ++k) {   // 여러 개면 트랙마다 하나씩, 1.5 초씩 늦춰서 (타임라인 확인용)
            const auto err = mc.session().addAudioSync(wavs[k]);
            if (err.isNotEmpty()) { std::fprintf(stderr, "add failed: %s\n", err.toRawUTF8()); return 2; }
            if (k > 0) mc.session().placeItem(k, k, 1.5 * k * mc.session().sampleRate());
        }
        mc.session().selected = wavs.isEmpty() ? -1 : 0;
        mc.refresh();
        mc.resized();
        if (demo && mc.session().item(0)) {
            auto& ed = mc.editor();
            const int n = (int)mc.session().item(0)->ctrl.size();
            ed.setSelection(n / 3, n / 2);
            ed.snapToNotes();          // 선택 범위 음정 맞추기
            ed.transposeSelection(200); // 그리고 2반음 올리기
            ed.setTool(PitchEditor::Tool::Select);
            mc.refresh();
        }
        const auto img = mc.createComponentSnapshot(mc.getLocalBounds(), true, 2.0f);
        out.deleteFile();
        juce::FileOutputStream os(out);
        if (!os.openedOk() || !juce::PNGImageFormat().writeImageToStream(img, os)) {
            std::fprintf(stderr, "cannot write %s\n", out.getFullPathName().toRawUTF8());
            return 1;
        }
        std::printf("snapshot %s (%d x %d)\n", out.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
        return 0;
    }

    class MainWindow : public juce::DocumentWindow {
    public:
        explicit MainWindow(juce::String name) : DocumentWindow(name, juce::Colour(0xff0d0d0d), DocumentWindow::allButtons) {
            setUsingNativeTitleBar(true);
            setContentOwned(new MainComponent(), true);
            setResizable(true, true);
            setResizeLimits(980, 620, 10000, 10000);
            centreWithSize(1360, 860);
            setVisible(true);
        }
        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }
    };

private:
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION(VocalShifterMacApp)
