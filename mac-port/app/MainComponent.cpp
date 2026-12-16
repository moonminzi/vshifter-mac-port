#include "MainComponent.h"
#include "world4vs.h"

MainComponent::MainComponent() {
    W4VSInitParam p{8, 0x78c2f615u};
    W4VS_Initialize(&p);

    status.setText("VocalShifter Mac port - engine skeleton loaded", juce::dontSendNotification);
    status.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(status);
    setSize(1024, 640);
}

void MainComponent::paint(juce::Graphics& g) {
    g.fillAll(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
}

void MainComponent::resized() {
    status.setBounds(getLocalBounds());
}
