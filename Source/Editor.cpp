#include "Processor.h"
#include <BinaryData.h>
using namespace juce;
using SA = AudioProcessorValueTreeState::SliderAttachment;

struct Look : LookAndFeel_V4 {
    void drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider&) override {
        auto b = Rectangle<int> (x, y, w, h).toFloat().reduced (5);
        const float d = jmin (b.getWidth(), b.getHeight()); b = b.withSizeKeepingCentre (d, d);
        g.setGradientFill ({ Colour (0xff555555), b.getX(), b.getY(), Colour (0xff0a0a0a), b.getRight(), b.getBottom(), false });
        g.fillEllipse (b);
        Path arc; const float a = a0 + pos * (a1 - a0);
        arc.addCentredArc (b.getCentreX(), b.getCentreY(), d / 2 + 3, d / 2 + 3, 0, a0, a, true);
        g.setColour (Colour (0xfff2e6d0)); g.strokePath (arc, PathStrokeType (2.5f));
        g.drawLine ({ b.getCentre().getPointOnCircumference (d * 0.15f, a), b.getCentre().getPointOnCircumference (d * 0.48f, a) }, 3);
    }
};

struct Knob : Component {
    Slider s { Slider::RotaryHorizontalVerticalDrag, Slider::TextBoxBelow };
    Label name; std::unique_ptr<SA> att;
    Knob() { addAndMakeVisible (s); addAndMakeVisible (name); name.setJustificationType (Justification::centred); }
    void attach (AbovProcessor& p, const String& id, const String& text) {
        att.reset(); name.setText (text, dontSendNotification);
        att = std::make_unique<SA> (p.apvts, id, s);
        s.textFromValueFunction = [] (double v) { return String (v, 1); }; s.updateText();
    }
    void resized() override { auto r = getLocalBounds(); name.setBounds (r.removeFromTop (18)); s.setBounds (r); }
};

struct Editor : AudioProcessorEditor, Timer {
    AbovProcessor& proc; Look look;
    Image nat = ImageCache::getFromMemory (BinaryData::sprites_natural_png, BinaryData::sprites_natural_pngSize),
          agg = ImageCache::getFromMemory (BinaryData::sprites_aggressive_png, BinaryData::sprites_aggressive_pngSize);
    Knob amount, knobs[4], lim, extra[6];
    TextButton natural { "NATURAL" }, aggressive { "AGGRESSIVE" }, compare { "COMPARE" }, power { "BYPASS" },
               settings { "SETTINGS" }, sc { "SC: INT" }, bands[3] { TextButton ("LOW"), TextButton ("MID"), TextButton ("HIGH") };
    std::unique_ptr<AudioProcessorValueTreeState::ButtonAttachment> bypassAtt, scAtt;
    float meter[7]{};

    Editor (AbovProcessor& p) : AudioProcessorEditor (p), proc (p) {
        setLookAndFeel (&look);
        for (Component* c : std::initializer_list<Component*> { &amount, &lim, &natural, &aggressive, &compare, &power, &settings, &sc }) addAndMakeVisible (c);
        for (auto& k : knobs) addAndMakeVisible (k);
        for (int b = 0; b < 3; ++b) { addAndMakeVisible (bands[b]); bands[b].onClick = [this, b] { select (b); }; }
        const char* ids[] = { "inputGain", "outputGain", "ceiling", "lowGain", "midGain", "highGain" };
        const char* names[] = { "INPUT", "OUTPUT", "CEILING", "EQ LOW", "EQ MID", "EQ HIGH" };
        for (int i = 0; i < 6; ++i) { addChildComponent (extra[i]); extra[i].attach (proc, ids[i], names[i]); }
        amount.attach (proc, "amount", "AMOUNT %"); lim.attach (proc, "limiterDrive", "LIMITER dB");
        power.setClickingTogglesState (true); sc.setClickingTogglesState (true);
        bypassAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "bypass", power);
        scAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "scExt", sc);
        natural.onClick = [this] { setMode (0); }; aggressive.onClick = [this] { setMode (1); };
        compare.onClick = [this] { proc.toggleCompare(); };
        settings.setClickingTogglesState (true);
        settings.onClick = [this] { for (auto& k : extra) k.setVisible (settings.getToggleState()); };
        select (1); setSize (1000, 520); startTimerHz (30);
    }
    ~Editor() override { setLookAndFeel (nullptr); }
    void setMode (float v) { auto* q = proc.apvts.getParameter ("mode"); q->beginChangeGesture(); q->setValueNotifyingHost (v); q->endChangeGesture(); }
    void select (int b) {
        const char* n[] = { "low", "mid", "high" }; const char* s[] = { "Freq", "Q", "Attack", "Release" };
        const char* t[] = { "FREQ", "Q", "ATTACK", "RELEASE" };
        for (int i = 0; i < 4; ++i) knobs[i].attach (proc, String (n[b]) + s[i], t[i]);
        for (int i = 0; i < 3; ++i) bands[i].setToggleState (i == b, dontSendNotification);
    }
    void timerCallback() override {
        const float v[7] = { proc.inPk, proc.inRms, proc.outPk, proc.outRms, proc.gr[0], proc.gr[1], proc.gr[2] };
        for (int i = 0; i < 7; ++i) meter[i] = jmax (v[i], meter[i] * 0.85f);
        const bool m = *proc.apvts.getRawParameterValue ("mode") > 0.5f;
        natural.setToggleState (! m, dontSendNotification); aggressive.setToggleState (m, dontSendNotification);
        sc.setButtonText (sc.getToggleState() ? "SC: EXT" : "SC: INT");
        repaint();
    }
    void bar (Graphics& g, int x, float norm, const String& label, const String& value) {
        g.setColour (Colours::black); g.fillRect (x, 370, 18, 100);
        g.setColour (Colour (0xff6fdc3c)); const int h = roundToInt (jlimit (0.f, 1.f, norm) * 100); g.fillRect (x + 2, 470 - h, 14, h);
        g.setColour (Colours::white); g.setFont (12.0f);
        g.drawText (label, x - 14, 350, 46, 16, Justification::centred); g.drawText (value, x - 14, 475, 46, 16, Justification::centred);
    }
    void paint (Graphics& g) override {
        const bool m = aggressive.getToggleState();
        g.fillAll (m ? Colour (0xff141416) : Colour (0xff66686b));
        const float a = *proc.apvts.getRawParameterValue ("amount");
        const float at[] = { 0, 14, 29, 43, 57, 71, 86, 100 };
        int frame = 0; for (int i = 0; i < 8; ++i) if (a >= at[i]) frame = i;
        g.drawImage (m ? agg : nat, 367, 70, 266, 199, frame * 190, 0, 190, 142);
        g.setColour (Colours::white);
        g.setFont (38.0f); g.drawText ("A B O V", 0, 8, 1000, 40, Justification::centred);
        g.setFont (14.0f); g.drawText ("by gebe", 0, 46, 1000, 18, Justification::centred);
        auto level = [this, &g] (int x, int i, const String& n) {
            const float db = Decibels::gainToDecibels (meter[i], -60.f);
            bar (g, x, (db + 60) / 60, n, String (db, 1));
        };
        level (25, 0, "IN PK"); level (75, 1, "RMS"); level (890, 2, "OUT PK"); level (945, 3, "RMS");
        const char* n[] = { "LOW", "MID", "HIGH" };
        for (int b = 0; b < 3; ++b) bar (g, 660 + b * 48, meter[4 + b] / 12, "GR " + String (n[b]), String (-meter[4 + b], 1));
    }
    void resized() override {
        settings.setBounds (895, 15, 85, 28); power.setBounds (805, 15, 80, 28); compare.setBounds (20, 15, 90, 28);
        for (int i = 0; i < 4; ++i) knobs[i].setBounds (120 + i * 66, 350, 66, 115);
        natural.setBounds (330, 290, 100, 28); aggressive.setBounds (570, 290, 100, 28);
        amount.setBounds (420, 280, 160, 220);
        for (int b = 0; b < 3; ++b) bands[b].setBounds (648 + b * 48, 310, 44, 24);
        sc.setBounds (805, 340, 70, 28); lim.setBounds (800, 380, 80, 105);
        for (int i = 0; i < 6; ++i) extra[i].setBounds (i < 3 ? 40 + i * 90 : 690 + (i - 3) * 90, 100, 85, 120);
    }
};
AudioProcessorEditor* AbovProcessor::createEditor() { return new Editor (*this); }
