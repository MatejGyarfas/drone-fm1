// SPDX-License-Identifier: GPL-3.0-only
// DRONE as a plugin: the FM-1 firmware (plugin/drone_core.h) makes the sound and draws its own screen; this file is
// the shell around it: notes in, sound out, its settings as parameters and as the project's saved state, and a window
// with the screen, the seven encoders and the buttons.
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include "drone_core.h"

namespace {
const char* const kParamId[DRONE_NPARAM] = {"engine", "knob1", "knob2", "knob3", "knob4", "more1", "drift", "abyss", "size", "space", "doom", "attack", "release", "chorale", "oct"};
const char* const kParamName[DRONE_NPARAM] = {"Engine", "Knob 1", "Knob 2", "Knob 3", "Knob 4", "More 1", "Drift", "Abyss", "Size", "Space", "Doom / Drive", "Attack", "Release", "Chorale", "Octave"};
const bool kByEngine[DRONE_NPARAM] = {false, true, true, true, true, true, false, false, false, false, true, false, false, false, false};
float toNorm(int v, int count) { return count > 1 ? (float) v / (float) (count - 1) : 0.0f; }
int toStep(float n, int count) { return juce::jlimit(0, juce::jmax(0, count - 1), juce::roundToInt(n * (float) (count - 1))); }
}

class DroneProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    DroneProcessor() : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
    {
        DroneProcessor* none = nullptr;
        owner = sOwner.compare_exchange_strong(none, this);   // the firmware's state is global: one instance plays
        if (owner) drone_init();
        for (int i = 0; i < DRONE_NPARAM; ++i)
        {
            const int v = owner ? drone_param_get(i) : 0, c = owner ? drone_param_count(i) : 2;
            last[i] = v; hold[i] = false;
            addParameter(params[i] = new juce::AudioParameterFloat(juce::ParameterID{kParamId[i], 1}, kParamName[i], 0.0f, 1.0f, toNorm(v, c)));
        }
        lastEngine = last[DRONE_P_ENGINE].load();
        if (owner) startTimerHz(15);
    }
    ~DroneProcessor() override
    {
        stopTimer();
        DroneProcessor* me = this;
        sOwner.compare_exchange_strong(me, nullptr);
    }
    bool isOwner() const { return owner; }

    const juce::String getName() const override { return "DRONE"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 60.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    bool isBusesLayoutSupported(const BusesLayout& l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }

    void prepareToPlay(double sampleRate, int) override { step = 44100.0 / sampleRate; pos = 1.0; s0[0] = s0[1] = s1[0] = s1[1] = 0.0f; }
    void releaseResources() override {}

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        const int n = buffer.getNumSamples();
        buffer.clear();
        if (! owner || buffer.getNumChannels() < 2) return;
        // the engine changed (from the panel or from a saved state): the knobs are another engine's now. What the host
        // holds for them is stale until the timer has told it: not taken until then
        const int eng = drone_param_get(DRONE_P_ENGINE);
        if (eng != lastEngine) { lastEngine = eng; holdByEngine(); }
        for (int i = 0; i < DRONE_NPARAM; ++i)
        {
            if (hold[i].load()) continue;
            const int q = toStep(params[i]->get(), drone_param_count(i));
            if (q != last[i].load())
            {
                drone_param_set(i, q);
                last[i] = q;
                if (i == DRONE_P_ENGINE) { lastEngine = q; holdByEngine(); }
            }
        }
        float* l = buffer.getWritePointer(0);
        float* r = buffer.getWritePointer(1);
        int done = 0;
        for (const auto meta : midi)                           // the notes where they fall in the block
        {
            const int at = juce::jlimit(done, n, meta.samplePosition);
            render(l + done, r + done, at - done);
            done = at;
            const auto m = meta.getMessage();
            const juce::uint8* d = m.getRawData();
            if (m.getRawDataSize() >= 1 && m.getRawDataSize() <= 3 && d[0] >= 0x80 && d[0] < 0xF0)
                drone_midi(d[0], m.getRawDataSize() > 1 ? d[1] : 0, m.getRawDataSize() > 2 ? d[2] : 0);
        }
        render(l + done, r + done, n - done);
        midi.clear();
    }

    void getStateInformation(juce::MemoryBlock& dest) override
    {
        if (! owner) return;
        dest.setSize((size_t) drone_state_size());
        drone_state_get(dest.getData());
    }
    void setStateInformation(const void* data, int size) override
    {
        if (owner) drone_state_set(data, size);
    }

private:
    void holdByEngine()
    {
        for (int i = 0; i < DRONE_NPARAM; ++i)
            if (kByEngine[i]) { last[i] = drone_param_get(i); hold[i] = true; }
    }
    void render(float* l, float* r, int n)                     // the firmware runs at 44.1 kHz: in between, a straight line
    {
        if (n <= 0) return;
        if (step > 0.999999 && step < 1.000001) { drone_render(l, r, n); return; }
        for (int i = 0; i < n; ++i)
        {
            while (pos >= 1.0)
            {
                s0[0] = s1[0]; s0[1] = s1[1];
                drone_render(&s1[0], &s1[1], 1);
                pos -= 1.0;
            }
            l[i] = s0[0] + (s1[0] - s0[0]) * (float) pos;
            r[i] = s0[1] + (s1[1] - s0[1]) * (float) pos;
            pos += step;
        }
    }
    void timerCallback() override                              // what the panel changed: told to the host
    {
        for (int i = 0; i < DRONE_NPARAM; ++i)
        {
            const int v = drone_param_get(i);
            if (hold[i].load() || v != last[i].load())
            {
                params[i]->setValueNotifyingHost(toNorm(v, drone_param_count(i)));
                last[i] = v;
                hold[i] = false;
            }
        }
    }

    static std::atomic<DroneProcessor*> sOwner;
    bool owner = false;
    juce::AudioParameterFloat* params[DRONE_NPARAM] = {};
    std::atomic<int> last[DRONE_NPARAM];
    std::atomic<bool> hold[DRONE_NPARAM];
    int lastEngine = 0;
    double step = 1.0, pos = 1.0;
    float s0[2] = {0, 0}, s1[2] = {0, 0};
};
std::atomic<DroneProcessor*> DroneProcessor::sOwner{nullptr};

// ---- the window: the firmware's own screen, twice the size, and its panel
namespace {
const juce::Colour kBg(0xff111111), kPanel(0xff1c1c1c), kGrey(0xff8a8a86), kText(0xfff4f1f0), kRed(0xffe5352b), kTrack(0xff3a3a3a);

class Encoder : public juce::Component
{
public:
    Encoder(int e, juce::String t) : enc(e), name(std::move(t)) {}
    void paint(juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        auto label = b.removeFromBottom(16.0f);
        const float d = juce::jmin(b.getWidth(), b.getHeight()) - 6.0f;
        auto c = b.withSizeKeepingCentre(d, d);
        g.setColour(kPanel); g.fillEllipse(c);
        g.setColour(kTrack); g.drawEllipse(c, 2.0f);
        const float a = (float) turned * 0.2618f;              // 15 degrees a detent
        const auto m = c.getCentre();
        g.setColour(kText);
        g.drawLine(m.x + std::sin(a) * d * 0.18f, m.y - std::cos(a) * d * 0.18f, m.x + std::sin(a) * d * 0.44f, m.y - std::cos(a) * d * 0.44f, 2.5f);
        g.setColour(kGrey); g.setFont(juce::FontOptions(11.0f));
        g.drawText(name, label, juce::Justification::centred);
    }
    void mouseDown(const juce::MouseEvent&) override { owed = 0.0f; }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        const float y = (float) -e.getDistanceFromDragStartY() / 7.0f;   // 7 px a detent
        const int k = (int) std::floor(y) - (int) std::floor(owed);
        owed = y;
        turn(k);
    }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        wheel += w.deltaY * 6.0f;
        const int k = (int) wheel;
        wheel -= (float) k;
        turn(k);
    }
private:
    void turn(int k) { if (k) { drone_enc(enc, k); turned += k; repaint(); } }
    int enc, turned = 0;
    float owed = 0.0f, wheel = 0.0f;
    juce::String name;
};

class PanelButton : public juce::Component
{
public:
    PanelButton(int b, juce::String t) : btn(b), name(std::move(t)) {}
    ~PanelButton() override { drone_button(btn, 0); }
    void setLit(bool on) { if (on != lit) { lit = on; repaint(); } }
    void paint(juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced(2.0f);
        g.setColour(down || latched ? kTrack : kPanel); g.fillRoundedRectangle(b, 4.0f);
        g.setColour(latched ? kRed : kTrack); g.drawRoundedRectangle(b, 4.0f, 1.0f);
        g.setColour(lit ? kRed : kTrack); g.fillEllipse(b.getX() + 7.0f, b.getCentreY() - 3.0f, 6.0f, 6.0f);
        g.setColour(kText); g.setFont(juce::FontOptions(12.0f));
        g.drawText(name, b.withTrimmedLeft(16.0f), juce::Justification::centred);
    }
    void mouseDown(const juce::MouseEvent& e) override       // shift or the right button: it stays held (FX + ALGORITHM, SAVE + a key)
    {
        if (e.mods.isShiftDown() || e.mods.isPopupMenu()) { latched = ! latched; drone_button(btn, latched ? 1 : 0); }
        else { latched = false; down = true; drone_button(btn, 1); }
        repaint();
    }
    void mouseUp(const juce::MouseEvent&) override
    {
        if (down) { down = false; juce::Timer::callAfterDelay(40, [b = btn] { drone_button(b, 0); }); repaint(); }
    }
private:
    int btn;
    bool down = false, latched = false, lit = false;
    juce::String name;
};
}

class DroneEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit DroneEditor(DroneProcessor& p) : AudioProcessorEditor(p), proc(p), screen(juce::Image::RGB, 240, 240, true)
    {
        static const char* const encName[DRONE_NENC] = {"SELECT", "ALGORITHM", "KNOB 1", "KNOB 2", "KNOB 3", "KNOB 4", "PRESETS"};
        static const char* const btnName[DRONE_NBTN] = {"OCT -", "OCT +", "FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "HOLD", "SEQ", "PLAY", "REC"};
        for (int i = 0; i < DRONE_NENC; ++i) addAndMakeVisible(encs.add(new Encoder(i, encName[i])));
        for (int i = 0; i < DRONE_NBTN; ++i) addAndMakeVisible(btns.add(new PanelButton(i, btnName[i])));
        setSize(760, 600);
        startTimerHz(30);
    }
    void resized() override
    {
        static const int dialX[4] = {36, 92, 148, 204};         // where the dials sit on the screen: the knobs over them
        for (int k = 0; k < 4; ++k) encs[DRONE_ENC_KNOB1 + k]->setBounds(kSx + 2 * dialX[k] - 40, 12, 80, 80);
        encs[DRONE_ENC_SELECT]->setBounds(540, 96, 90, 90);
        encs[DRONE_ENC_ALGORITHM]->setBounds(646, 96, 90, 90);
        encs[DRONE_ENC_PRESETS]->setBounds(593, 196, 90, 90);
        for (int i = 0; i < DRONE_NBTN; ++i) btns[i]->setBounds(540 + (i % 2) * 100, 308 + (i / 2) * 38, 96, 34);
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(kBg);
        g.setColour(kRed); g.setFont(juce::FontOptions(22.0f));
        g.drawText(juce::String::fromUTF8("DR\xD1\xBANE"), 540, 28, 196, 30, juce::Justification::centred);
        g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
        g.drawImage(screen, juce::Rectangle<float>((float) kSx, (float) kSy, 480.0f, 480.0f));
        g.setColour(kGrey); g.setFont(juce::FontOptions(11.0f));
        if (! proc.isOwner())
        {
            g.setColour(kRed); g.setFont(juce::FontOptions(15.0f));
            g.drawFittedText("DRONE plays once in a project: this is a second copy and stays silent.", kSx, kSy, 480, 480, juce::Justification::centred, 3);
        }
        else
            g.drawText("drag a knob up or down, or use the wheel  -  shift-click holds a button down", kSx, 582, 480, 14, juce::Justification::centredLeft);
    }
private:
    void timerCallback() override
    {
        if (! proc.isOwner()) return;
        const uint16_t* fb = drone_screen();
        {
            juce::Image::BitmapData bd(screen, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < 240; ++y)
                for (int x = 0; x < 240; ++x)
                {
                    const uint16_t c = fb[y * 240 + x];
                    bd.setPixelColour(x, y, juce::Colour((juce::uint8) ((c >> 11) * 255 / 31), (juce::uint8) ((c >> 5 & 63) * 255 / 63), (juce::uint8) ((c & 31) * 255 / 31)));
                }
        }
        const uint64_t leds = drone_leds();
        for (int i = 0; i < DRONE_NBTN; ++i) btns[i]->setLit((leds >> i & 1u) != 0);
        repaint(kSx, kSy, 480, 480);
    }
    enum { kSx = 24, kSy = 100 };
    DroneProcessor& proc;
    juce::Image screen;
    juce::OwnedArray<Encoder> encs;
    juce::OwnedArray<PanelButton> btns;
};

juce::AudioProcessorEditor* DroneProcessor::createEditor() { return new DroneEditor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DroneProcessor(); }
