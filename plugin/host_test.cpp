// SPDX-License-Identifier: GPL-3.0-only
// Loads DRONE.vst3 through the VST3 interface, as a host does: plays a chord at 44.1 and at 48 kHz, moves a
// parameter, saves and restores the state, and takes a picture of the window.
#include <juce_audio_utils/juce_audio_utils.h>
#include <cstdio>

static double rms(const juce::AudioBuffer<float>& b) { double s = 0; for (int c = 0; c < 2; ++c) for (int i = 0; i < b.getNumSamples(); ++i) s += b.getSample(c, i) * b.getSample(c, i); return std::sqrt(s / (2.0 * b.getNumSamples())); }

int main(int argc, char** argv)
{
    if (argc < 4) { std::puts("usage: DroneHostTest DRONE.vst3 out.wav out.png"); return 2; }
    juce::ScopedJuceInitialiser_GUI gui;
    juce::VST3PluginFormat fmt;
    juce::OwnedArray<juce::PluginDescription> found;
    fmt.findAllTypesForFile(found, argv[1]);
    if (found.isEmpty()) { std::puts("FAIL: no plugin found in the bundle"); return 1; }
    std::printf("found: %s by %s, %s, instrument %d\n", found[0]->name.toRawUTF8(), found[0]->manufacturerName.toRawUTF8(), found[0]->pluginFormatName.toRawUTF8(), (int) found[0]->isInstrument);
    juce::String err;
    int fail = 0;
    juce::MemoryBlock state;
    juce::AudioBuffer<float> all(2, 0);
    for (double sr : {44100.0, 48000.0})
    {
        auto inst = fmt.createInstanceFromDescription(*found[0], sr, 512, err);
        if (! inst) { std::printf("FAIL: could not create it: %s\n", err.toRawUTF8()); return 1; }
        inst->enableAllBuses();
        inst->prepareToPlay(sr, 512);
        auto& ps = inst->getParameters();
        std::printf("%.0f Hz: %d parameters, %d outputs\n", sr, ps.size(), inst->getTotalNumOutputChannels());
        juce::AudioBuffer<float> buf(juce::jmax(2, inst->getTotalNumOutputChannels()), 512), part(2, 0);
        auto run = [&](int blocks, int note, bool on) {
            juce::AudioBuffer<float> acc(2, blocks * 512);
            for (int b = 0; b < blocks; ++b)
            {
                juce::MidiBuffer m;
                if (b == 0 && note >= 0) m.addEvent(on ? juce::MidiMessage::noteOn(1, note, (juce::uint8) 100) : juce::MidiMessage::noteOff(1, note), 100);
                buf.clear();
                inst->processBlock(buf, m);
                for (int c = 0; c < 2; ++c) acc.copyFrom(c, b * 512, buf, c, 0, 512);
                juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
            }
            const int at = part.getNumSamples();
            part.setSize(2, at + acc.getNumSamples(), true);
            for (int c = 0; c < 2; ++c) part.copyFrom(c, at, acc, c, 0, acc.getNumSamples());
            return rms(acc);
        };
        const double quiet = run(20, -1, false), held = run(260, 48, true);
        std::printf("  silence %.5f, a held C3 %.5f\n", quiet, held);
        // (the second time round the first one's tail still rings: the firmware's state is the process's, and its space is long)
        if ((sr == 44100.0 && quiet > 0.001) || held < 0.02) { std::puts("  FAIL: it does not play"); fail = 1; }
        if (sr == 44100.0)
        {
            for (auto* p : ps) if (p->getName(32) == "Engine") { p->setValueNotifyingHost(1.0f); }   // the last engine
            run(40, -1, false);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            inst->getStateInformation(state);
            std::printf("  state %d bytes, with the engine set to the last one\n", (int) state.getSize());
            if (auto* ed = inst->createEditorIfNeeded())
            {
                ed->setVisible(true);
                juce::MessageManager::getInstance()->runDispatchLoopUntil(400);
                run(10, -1, false);
                juce::MessageManager::getInstance()->runDispatchLoopUntil(400);
                auto img = ed->createComponentSnapshot(ed->getLocalBounds());
                juce::File out(juce::File::getCurrentWorkingDirectory().getChildFile(argv[3]));
                out.deleteFile();
                juce::FileOutputStream os(out);
                juce::PNGImageFormat().writeImageToStream(img, os);
                std::printf("  window %d x %d -> %s\n", ed->getWidth(), ed->getHeight(), argv[3]);
                delete ed;
            }
            else { std::puts("  FAIL: no window"); fail = 1; }
            all = part;
        }
        else
        {
            inst->setStateInformation(state.getData(), (int) state.getSize());
            run(40, -1, false);
            juce::MessageManager::getInstance()->runDispatchLoopUntil(300);
            for (auto* p : ps) if (p->getName(32) == "Engine") { std::printf("  after the state came back the host sees Engine at %.2f\n", p->getValue()); if (p->getValue() < 0.99f) { std::puts("  FAIL: the state did not come back"); fail = 1; } }
        }
        run(8, 48, false);
        inst->releaseResources();
    }
    {
        juce::File out(juce::File::getCurrentWorkingDirectory().getChildFile(argv[2]));
        out.deleteFile();
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(new juce::FileOutputStream(out), 44100.0, 2, 16, {}, 0));
        if (w) w->writeFromAudioSampleBuffer(all, 0, all.getNumSamples());
    }
    std::puts(fail ? "FAILED" : "passed");
    return fail;
}
