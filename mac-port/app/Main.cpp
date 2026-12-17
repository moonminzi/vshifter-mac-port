#include <juce_gui_extra/juce_gui_extra.h>
#include "MainComponent.h"

// 실행:
//   VocalShifterMac                       보통 실행
//   VocalShifterMac --snapshot out.png [음원.wav ...] [--demo-edit]
//       창·오디오 장치 없이 1440×900 화면을 그려 PNG로 저장하고 끝낸다 (CI 화면 확인용).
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
        mainWindow.reset(new MainWindow(getApplicationName()));
    }
    void shutdown() override { mainWindow = nullptr; }
    void systemRequestedQuit() override { quit(); }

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
