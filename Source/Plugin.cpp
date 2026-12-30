#include <juce_audio_utils/juce_audio_utils.h>
#include "Dsp.h"

using APVTS = juce::AudioProcessorValueTreeState;
static const char* floatIds[] = { "f0","g0","q0","f1","g1","q1","f2","g2","q2","f3","g3","q3","red","thr","sens","att","rel" };

static APVTS::ParameterLayout layout() {
    APVTS::ParameterLayout l;
    auto num = [&l](const juce::String& id, const juce::String& name, float lo, float hi, float def, float centre, std::function<juce::String(float,int)> text) {
        juce::NormalisableRange<float> r(lo, hi);
        if (centre > lo) r.setSkewForCentre(centre);
        l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1}, name, r, def,
              juce::AudioParameterFloatAttributes().withStringFromValueFunction(text)));
    };
    auto flag = [&l](const char* id, const char* name, bool def) {
        l.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{id,1}, name, def));
    };
    auto hz  = [](float v, int) { return v >= 1000 ? juce::String(v/1000, 1) + " kHz" : juce::String(juce::roundToInt(v)) + " Hz"; };
    auto dbG = [](float v, int) { return (v > 0.05f ? "+" : "") + juce::String(std::abs(v) < 0.05f ? 0.f : v, 1) + " dB"; };
    auto two = [](float v, int) { return juce::String(v, 2); };
    auto pct = [](float v, int) { return juce::String(juce::roundToInt(v)) + " %"; };
    auto ms  = [](float v, int) { return juce::String(v, v < 20 ? 1 : 0) + " ms"; };
    const char* names[] = { "Low", "Low Mid", "High Mid", "High" };
    const float lo[] = {20,100,500,2000}, hi[] = {500,2000,8000,20000}, fd[] = {80,320,2800,10000}, qd[] = {.7f,1.4f,1.2f,.8f};
    for (int b = 0; b < 4; ++b) {
        const juce::String i(b), n(names[b]);
        const bool bell = b == 1 || b == 2;
        num("f"+i, n+" Frequency", lo[b], hi[b], fd[b], std::sqrt(lo[b]*hi[b]), hz);
        num("g"+i, n+" Gain", -12, 12, 0, -12, dbG);
        num("q"+i, n+" Q", bell ? .1f : .3f, bell ? 10.f : 1.2f, qd[b], bell ? 1.f : 0.f, two);
    }
    num("red", "Reduction", 0, 100, 70, 0, pct);
    num("thr", "Threshold", -80, 0, -28, -80, dbG);
    num("sens", "Sensitivity", 0, 100, 65, 0, pct);
    num("att", "Attack", 5, 100, 5, 25, ms);
    num("rel", "Release", 20, 500, 120, 120, ms);
    flag("eqOn", "EQ On", true); flag("dnOn", "Denoiser On", false);
    flag("listen", "Noise Listen", false); flag("bypass", "Bypass", false);
    return l;
}

class Processor : public juce::AudioProcessor {
public:
    Processor() : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                                                  .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
                  state(*this, nullptr, "SPECTRA_VOX", layout()) {}

    float value(const juce::String& id) const { return state.getRawParameterValue(id)->load(); }
    sv::Settings settings() const {
        sv::Settings s;
        for (int b = 0; b < 4; ++b) s.band[b] = { value(floatIds[3*b]), value(floatIds[3*b+1]), value(floatIds[3*b+2]) };
        s.reduction = value("red"); s.threshold = value("thr"); s.sensitivity = value("sens");
        s.attack = value("att"); s.release = value("rel");
        s.eqOn = value("eqOn") > .5f; s.dnOn = value("dnOn") > .5f;
        s.listen = value("listen") > .5f; s.bypass = value("bypass") > .5f;
        return s;
    }
    void setValue(const juce::String& id, float v) {
        if (auto* p = state.getParameter(id)) { p->beginChangeGesture(); p->setValueNotifyingHost(p->convertTo0to1(v)); p->endChangeGesture(); }
    }
    void prepareToPlay(double rate, int) override { sampleRate = rate; engine.prepare(rate, settings()); setLatencySamples(engine.latency()); }
    void releaseResources() override {}
    void reset() override { if (sampleRate > 0) engine.prepare(sampleRate, settings()); }
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        const auto in = l.getMainInputChannelSet();
        return in == l.getMainOutputChannelSet() && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
    }
    void run(juce::AudioBuffer<float>& buf, bool forceBypass) {
        juce::ScopedNoDenormals noDenormals;
        const int ch = juce::jmin(2, buf.getNumChannels()), n = buf.getNumSamples();
        if (ch == 0) return;
        auto s = settings(); s.bypass = s.bypass || forceBypass;
        engine.process(buf.getArrayOfWritePointers(), ch, n, s);
        for (int c = 0; c < 2; ++c) peak[c] = juce::jmax(peak[c].load(), buf.getMagnitude(juce::jmin(c, ch-1), 0, n));
        reduction = s.dnOn && ! s.bypass ? engine.reductionDb() : 0.f;
    }
    void processBlock(juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { run(b, false); }
    void processBlockBypassed(juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { run(b, true); }
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;
    juce::AudioProcessorParameter* getBypassParameter() const override { return state.getParameter("bypass"); }
    const juce::String getName() const override { return "SpectraVoxRR"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.1; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& d) override { if (auto x = state.copyState().createXml()) copyXmlToBinary(*x, d); }
    void setStateInformation(const void* d, int size) override {
        if (auto x = getXmlFromBinary(d, size)) if (x->hasTagName("SPECTRA_VOX")) state.replaceState(juce::ValueTree::fromXml(*x));
    }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    APVTS state;
    std::atomic<float> peak[2] { {0.f}, {0.f} }, reduction { 0.f };
    double sampleRate = 0;
    sv::Engine engine;
};

static const juce::Colour cyan(0xff19d3f0), ink(0xffe6edf5), dark(0xff0b0f15);
static juce::Font bold(float h) { return juce::Font(juce::FontOptions(h, juce::Font::bold)); }

struct Look : juce::LookAndFeel_V4 {
    Look() {
        setColour(juce::Slider::textBoxTextColourId, ink);
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colour(0xff3a4452));
        setColour(juce::Slider::textBoxBackgroundColourId, dark);
        setColour(juce::TextButton::textColourOffId, ink);
        setColour(juce::TextButton::textColourOnId, juce::Colours::white);
    }
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override {
        const float r = juce::jmin(w, h) * .5f - 3, cx = x + w * .5f, cy = y + h * .5f, a = a0 + pos * (a1 - a0);
        juce::Path track, arc;
        track.addCentredArc(cx, cy, r, r, 0, a0, a1, true); arc.addCentredArc(cx, cy, r, r, 0, a0, a, true);
        g.setColour(juce::Colour(0xff222a35)); g.strokePath(track, juce::PathStrokeType(3));
        g.setColour(cyan.withAlpha(.25f)); g.strokePath(arc, juce::PathStrokeType(6));
        g.setColour(cyan); g.strokePath(arc, juce::PathStrokeType(2.5f));
        const float k = r - 5;
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff8d949e), cx - k, cy - k, juce::Colour(0xff171b21), cx + k, cy + k, false));
        g.fillEllipse(cx - k, cy - k, 2 * k, 2 * k);
        g.setColour(juce::Colours::black); g.drawEllipse(cx - k, cy - k, 2 * k, 2 * k, 1.5f);
        g.setColour(cyan);
        g.drawLine(cx + std::sin(a) * k * .4f, cy - std::cos(a) * k * .4f, cx + std::sin(a) * k * .92f, cy - std::cos(a) * k * .92f, 2);
    }
    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool) override {
        auto r = b.getLocalBounds().toFloat().reduced(1);
        g.setColour(b.getToggleState() ? juce::Colour(0xff0d3b46) : juce::Colour(over ? 0xff2a323d : 0xff1a2029));
        g.fillRoundedRectangle(r, 3);
        g.setColour(b.getToggleState() ? cyan : juce::Colour(0xff4a5564)); g.drawRoundedRectangle(r, 3, 1);
    }
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return bold(10); }
    juce::Font getLabelFont(juce::Label&) override { return bold(9.5f); }
};

// Todo se dibuja en las coordenadas de la imagen (724 x 488) y se escala entero
class Panel : public juce::Component, private juce::Timer {
public:
    explicit Panel(Processor& processor) : p(processor) {
        setLookAndFeel(&look);
        for (int i = 0; i < 17; ++i) {
            auto& s = knob[i];
            s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle(juce::Slider::TextBoxBelow, false, i < 12 ? 46 : 56, 15);
            addAndMakeVisible(s);
            attach.push_back(std::make_unique<APVTS::SliderAttachment>(p.state, floatIds[i], s));
            s.setDoubleClickReturnValue(true, p.state.getParameter(floatIds[i])->convertFrom0to1(p.state.getParameter(floatIds[i])->getDefaultValue()));
        }
        const int bandX[] = { 17, 195, 366, 538 };
        for (int b = 0; b < 4; ++b)
            for (int k = 0; k < 3; ++k) knob[3*b+k].setBounds(bandX[b] + 4 + k * 54, 233, 54, 68);
        const int dnX[] = { 72, 164, 258, 348, 440 };
        for (int k = 0; k < 5; ++k) knob[12+k].setBounds(dnX[k] - 36, 381, 72, 82);

        toggle(eqOn, "eqOn", "EQ ON", {287,64,65,21});
        toggle(bypass, "bypass", "BYPASS", {365,64,66,21});
        toggle(dnOn, "dnOn", "DENOISER OFF", {238,333,98,21});
        toggle(listen, "listen", "NOISE LISTEN", {351,333,100,21});

        button(prev, "<", {469,21,18,20}, [this] { step(-1); });
        button(next, ">", {598,21,18,20}, [this] { step(1); });
        button(save, "SAVE", {632,19,32,24}, [this] { savePreset(); });
        button(gear, "...", {668,19,28,24}, [this] { menu(); });
        startTimerHz(30);
    }
    ~Panel() override { setLookAndFeel(nullptr); }

    void paint(juce::Graphics& g) override {
        g.fillAll(dark);
        box(g, {6,55,712,265}); box(g, {6,326,602,156}); box(g, {615,326,103,156});
        g.setColour(ink); g.setFont(bold(29)); g.drawText("SPECTRA VOX", 100, 7, 205, 34, juce::Justification::centredRight);
        g.setColour(cyan); g.drawText("R.R.", 312, 7, 80, 34, juce::Justification::centredLeft);
        for (int i = 0; i < 13; ++i) { const float h = 4 + 26 * std::sin((i + 1) * .22f) * (i % 2 ? .55f : 1.f); g.fillRoundedRectangle(42 + i * 4.f, 28 - std::abs(h) / 2, 2.2f, std::abs(h), 1); }
        g.setColour(ink.withAlpha(.7f)); g.setFont(bold(9)); g.drawText("P R O F E S S I O N A L   V O C A L   P R O C E S S O R", 100, 39, 300, 12, juce::Justification::centred);
        g.setColour(dark); g.fillRoundedRectangle(465, 19, 155, 24, 4);
        g.setColour(ink); g.setFont(bold(11)); g.drawText(presetName(), 488, 19, 108, 24, juce::Justification::centred);
        g.setFont(bold(14));
        g.drawText("PARAMETRIC EQUALIZER", 46, 65, 230, 20, juce::Justification::centredLeft);
        g.drawText("DENOISER", 62, 334, 150, 20, juce::Justification::centredLeft);
        g.setColour(cyan); g.drawText("///", 18, 65, 28, 20, juce::Justification::centredLeft); g.drawText("|||||", 24, 334, 36, 20, juce::Justification::centredLeft);
        graph(g);
        const char* bands[] = { "LOW", "LOW MID", "HIGH MID", "HIGH" };
        const juce::Rectangle<int> br[] = { {17,196,170,114}, {195,196,162,114}, {366,196,163,114}, {538,196,169,114} };
        g.setFont(bold(9));
        for (int b = 0; b < 4; ++b) {
            box(g, br[b]);
            g.setColour(juce::Colour(b % 2 ? 0xff0f4f55 : 0xff123a63)); g.fillRoundedRectangle(br[b].withHeight(20).toFloat(), 4);
            shape(g, b, br[b].getX() + 14.f, 206.f);
            g.setColour(ink); g.setFont(bold(12)); g.drawText(bands[b], br[b].withHeight(20), juce::Justification::centred);
            g.setFont(bold(8.5f));
            const char* names[] = { "FREQUENCY", "GAIN", "Q" };
            for (int k = 0; k < 3; ++k) g.drawText(names[k], br[b].getX() + 4 + k * 54, 220, 54, 12, juce::Justification::centred);
        }
        const char* dn[] = { "REDUCTION", "THRESHOLD", "SENSITIVITY", "ATTACK", "RELEASE" };
        const int dnX[] = { 72, 164, 258, 348, 440 };
        g.setFont(bold(10));
        for (int k = 0; k < 5; ++k) g.drawText(dn[k], dnX[k] - 40, 364, 80, 14, juce::Justification::centred);
        g.drawText("NOISE REDUCTION", 494, 392, 110, 14, juce::Justification::centred);
        for (int i = 0; i < 14; ++i) { g.setColour(i < juce::roundToInt(-shownNr / 30 * 14) ? cyan : juce::Colour(0xff222a35)); g.fillRect(502 + i * 7, 412, 5, 14); }
        g.setColour(ink); g.drawText(juce::String(shownNr, 1) + " dB", 494, 432, 110, 14, juce::Justification::centred);
        meter(g);
    }

private:
    static void box(juce::Graphics& g, juce::Rectangle<int> r) {
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff232a35), 0, (float) r.getY(), juce::Colour(0xff11151c), 0, (float) r.getBottom(), false));
        g.fillRoundedRectangle(r.toFloat(), 5);
        g.setColour(juce::Colour(0xff4a5564)); g.drawRoundedRectangle(r.toFloat(), 5, 1);
    }
    static void shape(juce::Graphics& g, int b, float x, float y) {
        juce::Path path;
        if (b == 1 || b == 2) { path.startNewSubPath(x, y+5); path.cubicTo(x+9, y+5, x+8, y-6, x+12, y-6); path.cubicTo(x+16, y-6, x+15, y+5, x+24, y+5); }
        else { path.startNewSubPath(x, y+5); path.cubicTo(x+13, y+5, x+9, y-5, x+24, y-5); }
        g.setColour(cyan); g.strokePath(path, juce::PathStrokeType(1.6f));
    }
    void graph(juce::Graphics& g) {
        const juce::Rectangle<float> a(46, 93, 650, 78);
        g.setColour(dark); g.fillRect(17, 88, 690, 100);
        auto xOf = [&](double f) { return a.getX() + a.getWidth() * (float) (std::log(f / 20) / std::log(1000.0)); };
        auto yOf = [&](double db) { return a.getCentreY() - (float) db / 12 * a.getHeight() / 2; };
        g.setFont(bold(8));
        for (int db : { 12, 6, 0, -6, -12 }) {
            g.setColour(juce::Colour(0xff26303c)); g.drawHorizontalLine((int) yOf(db), a.getX(), a.getRight());
            g.setColour(ink); g.drawText((db > 0 ? "+" : "") + juce::String(db), 20, (int) yOf(db) - 5, 22, 10, juce::Justification::centredRight);
        }
        const double fr[] = { 20,50,100,200,500,1000,2000,5000,10000,20000 };
        const char* fl[] = { "20 Hz","50","100","200","500","1 k","2 k","5 k","10 k","20kHz" };
        for (int i = 0; i < 10; ++i) {
            g.setColour(juce::Colour(0xff26303c)); g.drawVerticalLine((int) xOf(fr[i]), a.getY(), a.getBottom());
            g.setColour(ink); g.drawText(fl[i], juce::jmin((int) xOf(fr[i]) - 17, 672), 174, 34, 11, juce::Justification::centred);
        }
        g.drawText("dB", 22, 174, 18, 11, juce::Justification::centred);
        const auto s = p.settings();
        const double rate = p.sampleRate > 0 ? p.sampleRate : 48000.0;
        sv::Coef c[4];
        for (int b = 0; b < 4; ++b) c[b] = sv::design(sv::typeOf(b), rate, s.band[b].freq, s.eqOn && ! s.bypass ? s.band[b].gain : 0, s.band[b].q);
        juce::Path curve;
        for (int i = 0; i <= 325; ++i) {
            const double f = 20 * std::pow(1000.0, i / 325.0);
            double db = 0; for (auto& k : c) db += sv::responseDb(k, rate, f);
            const float x = a.getX() + i * 2.f, y = yOf(juce::jlimit(-13.0, 13.0, db));
            if (i == 0) curve.startNewSubPath(x, y); else curve.lineTo(x, y);
        }
        auto fill = curve; fill.lineTo(a.getRight(), yOf(0)); fill.lineTo(a.getX(), yOf(0)); fill.closeSubPath();
        g.setColour(cyan.withAlpha(.18f)); g.fillPath(fill);
        g.setColour(cyan); g.strokePath(curve, juce::PathStrokeType(2));
    }
    void meter(juce::Graphics& g) {
        g.setColour(ink); g.setFont(bold(11)); g.drawText("LEVEL", 615, 331, 103, 14, juce::Justification::centred);
        const float marks[] = { 0,-6,-12,-18,-24,-36,-48 };
        g.setFont(bold(8));
        for (int i = 0; i < 7; ++i) g.drawText(juce::String((int) marks[i]), 678, 348 + i * 17, 24, 10, juce::Justification::centredLeft);
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < 27; ++i) {          // i = 0 arriba
                const float pos = i / 26.f * 6;
                const int m = juce::jmin(5, (int) pos);
                const float db = marks[m] + (marks[m+1] - marks[m]) * (pos - m);
                const auto col = db > -6 ? juce::Colours::red : db > -12 ? juce::Colours::yellow : juce::Colours::limegreen;
                g.setColour(shown[c] >= db ? col : col.withAlpha(.15f));
                g.fillRect(638 + c * 20, 350 + i * 4, 13, 3);
            }
            g.setColour(ink); g.drawText(c ? "R" : "L", 638 + c * 20, 461, 13, 10, juce::Justification::centred);
        }
        g.drawText("dB", 678, 461, 24, 10, juce::Justification::centredLeft);
    }
    void toggle(juce::TextButton& b, const char* id, const char* text, juce::Rectangle<int> r) {
        b.setButtonText(text); b.setClickingTogglesState(true); b.setBounds(r); addAndMakeVisible(b);
        buttons.push_back(std::make_unique<APVTS::ButtonAttachment>(p.state, id, b));
    }
    void button(juce::TextButton& b, const char* text, juce::Rectangle<int> r, std::function<void()> fn) {
        b.setButtonText(text); b.setBounds(r); b.onClick = std::move(fn); addAndMakeVisible(b);
    }
    void timerCallback() override {
        eqOn.setButtonText(eqOn.getToggleState() ? "EQ ON" : "EQ OFF");
        dnOn.setButtonText(dnOn.getToggleState() ? "DENOISER ON" : "DENOISER OFF");
        for (int c = 0; c < 2; ++c) shown[c] = juce::jmax(juce::Decibels::gainToDecibels(p.peak[c].exchange(0.f), -100.f), shown[c] - 1.5f);
        shownNr += .35f * (p.reduction.load() - shownNr);
        repaint(17, 88, 690, 100); repaint(490, 385, 115, 65); repaint(616, 345, 100, 130); repaint(465, 19, 155, 24);
    }
    // ---- presets ----
    static juce::File folder() {
        return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("SPECTRA VOX R.R.").getChildFile("Presets");
    }
    juce::String presetName() const { return p.state.state.getProperty("preset", "Vocal Clean").toString(); }
    juce::StringArray names() const {
        juce::StringArray n { "Vocal Clean", "Vocal Presence", "Denoise Vocal" };
        auto files = folder().findChildFiles(juce::File::findFiles, false, "*.svpreset");
        files.sort();
        for (auto& f : files) n.add(f.getFileNameWithoutExtension());
        return n;
    }
    void defaults() {
        for (auto* param : p.getParameters())
            if (auto* r = dynamic_cast<juce::RangedAudioParameter*>(param))
                if (r->getParameterID() != "bypass") p.setValue(r->getParameterID(), r->convertFrom0to1(r->getDefaultValue()));
    }
    void load(int i) {
        const auto all = names();
        const auto name = all[i];
        if (i < 3) {
            defaults();
            if (i == 1) { p.setValue("g0", 3); p.setValue("g1", -4); p.setValue("g2", 2.5f); p.setValue("g3", 4); }
            if (i == 2) p.setValue("dnOn", 1);
        } else {
            auto xml = juce::parseXML(folder().getChildFile(name + ".svpreset"));
            if (xml == nullptr || ! xml->hasTagName("SPECTRA_VOX")) return;
            for (auto* e : xml->getChildWithTagNameIterator("PARAM"))
                if (e->getStringAttribute("id") != "bypass" && e->getStringAttribute("id") != "listen")
                    p.setValue(e->getStringAttribute("id"), (float) e->getDoubleAttribute("value"));
        }
        p.state.state.setProperty("preset", name, nullptr);
    }
    void step(int d) { const int n = names().size(); load((juce::jmax(0, names().indexOf(presetName())) + d + n) % n); }
    void savePreset() {
        folder().createDirectory();
        chooser = std::make_unique<juce::FileChooser>("Save preset", folder().getChildFile("My Preset.svpreset"), "*.svpreset");
        juce::Component::SafePointer<Panel> safe(this);
        chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
            [safe](const juce::FileChooser& fc) {
                if (safe == nullptr || fc.getResult() == juce::File()) return;
                const auto file = folder().getChildFile(fc.getResult().getFileNameWithoutExtension() + ".svpreset");
                if (auto xml = safe->p.state.copyState().createXml())
                    if (xml->writeTo(file)) safe->p.state.state.setProperty("preset", file.getFileNameWithoutExtension(), nullptr);
            });
    }
    void menu() {
        juce::PopupMenu m;
        m.addItem(1, "Restore window size"); m.addItem(2, "Restore initial values");
        m.addSeparator(); m.addItem(3, "SPECTRA VOX R.R. 1.0.0", false);
        juce::Component::SafePointer<Panel> safe(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(gear), [safe](int r) {
            if (safe == nullptr) return;
            if (r == 1) if (auto* ed = safe->findParentComponentOfClass<juce::AudioProcessorEditor>()) ed->setSize(905, 610);
            if (r == 2) safe->load(0);
        });
    }
    Processor& p;
    Look look;
    juce::Slider knob[17];
    juce::TextButton eqOn, bypass, dnOn, listen, prev, next, save, gear;
    std::vector<std::unique_ptr<APVTS::SliderAttachment>> attach;
    std::vector<std::unique_ptr<APVTS::ButtonAttachment>> buttons;
    std::unique_ptr<juce::FileChooser> chooser;
    float shown[2] { -100, -100 }, shownNr = 0;
};

class Editor : public juce::AudioProcessorEditor {
public:
    explicit Editor(Processor& processor) : AudioProcessorEditor(processor), p(processor), panel(processor) {
        const int w = juce::jlimit(652, 1810, (int) p.state.state.getProperty("width", 905));
        addAndMakeVisible(panel);
        setResizable(true, true);
        setResizeLimits(652, 439, 1810, 1220);
        getConstrainer()->setFixedAspectRatio(724.0 / 488.0);
        setSize(w, juce::roundToInt(w * 488.0 / 724.0));
        ready = true;
    }
    void resized() override {
        panel.setBounds(0, 0, 724, 488);
        panel.setTransform(juce::AffineTransform::scale(getWidth() / 724.0f));
        if (ready) p.state.state.setProperty("width", getWidth(), nullptr);
    }
private:
    Processor& p;
    Panel panel;
    bool ready = false;
};
juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
