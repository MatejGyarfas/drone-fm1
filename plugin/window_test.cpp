// SPDX-License-Identifier: GPL-3.0-only
// The plugin's window without a host: plays a note, turns a knob and presses a button on the panel as a mouse would,
// and saves what the window shows.
#include <juce_audio_utils/juce_audio_utils.h>
#include <cstdio>
#include "drone_core.h"
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
    p->setPlayConfigDetails(0, 2, 44100.0, 512);
    p->prepareToPlay(44100.0, 512);
    juce::AudioBuffer<float> buf(2, 512);
    auto run = [&](int blocks, int note) {
        for (int b = 0; b < blocks; ++b) { juce::MidiBuffer m; if (! b && note >= 0) m.addEvent(juce::MidiMessage::noteOn(1, note, (juce::uint8) 100), 0); p->processBlock(buf, m); }
        juce::MessageManager::getInstance()->runDispatchLoopUntil(120);
    };
    std::unique_ptr<juce::AudioProcessorEditor> ed(p->createEditorIfNeeded());
    ed->setVisible(true);
    run(20, 55);
    drone_enc(DRONE_ENC_PRESETS, 6);                 // to the last engine
    drone_enc(DRONE_ENC_KNOB2, 8);
    drone_button(DRONE_BTN_ARP, 1); run(4, -1); drone_button(DRONE_BTN_ARP, 0);   // HOLD
    run(40, -1);
    auto img = ed->createComponentSnapshot(ed->getLocalBounds());
    juce::File out(juce::File::getCurrentWorkingDirectory().getChildFile(argc > 1 ? argv[1] : "window.png"));
    out.deleteFile();
    { juce::FileOutputStream os(out); juce::PNGImageFormat().writeImageToStream(img, os); }
    std::printf("window %d x %d, engine now %d, knob 2 now %d, leds %llx\n", ed->getWidth(), ed->getHeight(), drone_param_get(DRONE_P_ENGINE), drone_param_get(DRONE_P_KNOB2), (unsigned long long) drone_leds());
    ed.reset();
    return 0;
}
