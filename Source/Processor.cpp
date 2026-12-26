#include "Processor.h"
using namespace juce;
static const char* bandName[] = { "low", "mid", "high" };

AudioProcessorValueTreeState::ParameterLayout AbovProcessor::layout() {
    AudioProcessorValueTreeState::ParameterLayout l;
    auto add = [&] (String id, String name, float lo, float hi, float def, float centre = 0) {
        NormalisableRange<float> r (lo, hi);
        if (centre > 0) r.setSkewForCentre (centre);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def));
    };
    add ("amount", "Amount", 0, 100, 50);
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "Natural", "Aggressive" }, 0));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "scExt", 1 }, "External SC", false));
    add ("inputGain", "Input", -12, 12, 0); add ("outputGain", "Output", -12, 12, 0);
    add ("limiterDrive", "Limiter", 0, 12, 0); add ("ceiling", "Ceiling", -6, 0, -1);
    const float f[] = { 100, 1000, 8000 }, lo[] = { 30, 250, 3000 }, hi[] = { 400, 5000, 18000 },
                at[] = { 30, 10, 3 }, re[] = { 200, 120, 80 };
    for (int b = 0; b < 3; ++b) {
        String k = bandName[b];
        add (k + "Gain", k + " Gain", -6, 6, 0);
        add (k + "Freq", k + " Freq", lo[b], hi[b], f[b], f[b]);
        add (k + "Q", k + " Q", 0.3f, 4, 0.71f, 1);
        add (k + "Attack", k + " Attack", 0.1f, 100, at[b], 10);
        add (k + "Release", k + " Release", 20, 1000, re[b], 150);
    }
    return l;
}

AbovProcessor::AbovProcessor()
  : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                     .withOutput ("Output", AudioChannelSet::stereo(), true)
                                     .withInput ("Sidechain", AudioChannelSet::stereo(), false)),
    apvts (*this, nullptr, "ABOV", layout()) {}

bool AbovProcessor::isBusesLayoutSupported (const BusesLayout& b) const {
    const auto st = AudioChannelSet::stereo();
    if (b.getMainInputChannelSet() != st || b.getMainOutputChannelSet() != st) return false;
    if (b.inputBuses.size() < 2) return true;
    return b.inputBuses[1].isDisabled() || b.inputBuses[1] == st;
}

void AbovProcessor::prepareToPlay (double sampleRate, int) {
    fs = sampleRate;
    const int order = fs <= 50000 ? 2 : fs <= 100000 ? 1 : 0;
    os = std::make_unique<dsp::Oversampling<float>> (2, (size_t) order,
            dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
    os->initProcessing (32);
    const int osLat = roundToInt (os->getLatencyInSamples());
    limiter.prepare (fs);
    latency = osLat + limiter.L;
    setLatencySamples (latency);
    dsp::ProcessSpec spec { fs, 32, 2 };
    cleanDelay.prepare (spec); cleanDelay.setDelay ((float) osLat);
    dryDelay.prepare (spec); dryDelay.setDelay ((float) latency);
    for (auto* s : { &amount, &mode, &inG, &outG, &drive, &byp }) s->reset (fs / 32.0, 0.05);
    amount.setCurrentAndTargetValue (p ("amount") * 0.01f);
    mode.setCurrentAndTargetValue (p ("mode"));
    inG.setCurrentAndTargetValue (Decibels::decibelsToGain (p ("inputGain")));
    outG.setCurrentAndTargetValue (Decibels::decibelsToGain (p ("outputGain")));
    drive.setCurrentAndTargetValue (p ("limiterDrive"));
    byp.setCurrentAndTargetValue (p ("bypass"));
    for (auto& b : eq) for (auto& f : b) {
        f.coefficients = new dsp::IIR::Coefficients<float> (1, 0, 0, 1, 0, 0);
        f.reset();
    }
    zeromem (lp, sizeof (lp)); zeromem (split, sizeof (split)); zeromem (env, sizeof (env)); zeromem (dc, sizeof (dc)); zeromem (dcIn, sizeof (dcIn));
    sideLp = 0;
}

void AbovProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer&) {
    ScopedNoDenormals noDenormals;
    auto main = getBusBuffer (buffer, true, 0);
    const bool ext = p ("scExt") > 0.5f && getBusCount (true) > 1 && getChannelCountOfBus (true, 1) == 2;
    auto side = ext ? getBusBuffer (buffer, true, 1) : main;
    amount.setTargetValue (p ("amount") * 0.01f); mode.setTargetValue (p ("mode"));
    inG.setTargetValue (Decibels::decibelsToGain (p ("inputGain")));
    outG.setTargetValue (Decibels::decibelsToGain (p ("outputGain")));
    drive.setTargetValue (p ("limiterDrive")); byp.setTargetValue (p ("bypass"));
    inPk = main.getMagnitude (0, main.getNumSamples());
    inRms = 0.5f * (main.getRMSLevel (0, 0, main.getNumSamples()) + main.getRMSLevel (1, 0, main.getNumSamples()));
    for (int i = 0; i < main.getNumSamples(); i += 32) {
        const int n = jmin (32, main.getNumSamples() - i);
        chunk (main.getWritePointer (0, i), main.getWritePointer (1, i),
               side.getReadPointer (0, i), side.getReadPointer (1, i), n);
    }
    outPk = main.getMagnitude (0, main.getNumSamples());
    outRms = 0.5f * (main.getRMSLevel (0, 0, main.getNumSamples()) + main.getRMSLevel (1, 0, main.getNumSamples()));
}

void AbovProcessor::chunk (float* l, float* r, const float* sl, const float* sr, int n) {
    const float a = amount.getNextValue(), m = mode.getNextValue(), s = a * a * (3 - 2 * a);
    auto mix = [m] (float nat, float agg) { return nat + (agg - nat) * m; };
    const float ig = inG.getNextValue(), og = outG.getNextValue(), dr = drive.getNextValue(), bp = byp.getNextValue();
    float* io[] = { l, r };

    const float chr[] = { a * mix (1, 2), 0, a * mix (1, 1.5f) };
    for (int b = 0; b < 3; ++b) {
        const String k = bandName[b];
        const float f = jmin (p (k + "Freq"), (float) fs * 0.45f), q = p (k + "Q"),
                    g = Decibels::decibelsToGain (p (k + "Gain") + chr[b]);
        using C = dsp::IIR::ArrayCoefficients<float>;
        const auto c = b == 0 ? C::makeLowShelf (fs, f, q, g) : b == 1 ? C::makePeakFilter (fs, f, q, g)
                                                                        : C::makeHighShelf (fs, f, q, g);
        for (auto& flt : eq[b]) *flt.coefficients = c;
    }

    float atk[3], rls[3];
    for (int b = 0; b < 3; ++b) {
        atk[b] = 1.f - std::exp (-1.f / (float) (fs * 0.001 * p (String (bandName[b]) + "Attack")));
        rls[b] = 1.f - std::exp (-1.f / (float) (fs * 0.001 * p (String (bandName[b]) + "Release")));
    }
    const float ratio = 1.f + s * mix (0.8f, 2.f), thr = mix (-18.f, -22.f);
    const float k1 = 1.f - std::exp ((float) (-MathConstants<double>::twoPi * 250.0 / fs)),
                k2 = 1.f - std::exp ((float) (-MathConstants<double>::twoPi * 3500.0 / fs)),
                ks = 1.f - std::exp ((float) (-MathConstants<double>::twoPi * 150.0 / fs));
    const float width = Decibels::decibelsToGain (std::pow (a, 1.5f) * mix (0.8f, 1.5f)) - 1.f;
    float worst[3] = { 0, 0, 0 };

    for (int i = 0; i < n; ++i) {
        float det[2] = { sl[i], sr[i] }, x[2], band[2][3], level[3] = { 0, 0, 0 };
        for (int c = 0; c < 2; ++c) {
            const float dry = io[c][i];
            dryDelay.pushSample (c, dry);
            x[c] = dry * ig;
            for (int b = 0; b < 3; ++b) x[c] = eq[b][c].processSample (x[c]);
            // detector split (input, or external sidechain)
            lp[c][0] += k1 * (det[c] - lp[c][0]); lp[c][1] += k2 * (det[c] - lp[c][1]);
            level[0] = jmax (level[0], std::abs (lp[c][0]));
            level[1] = jmax (level[1], std::abs (lp[c][1] - lp[c][0]));
            level[2] = jmax (level[2], std::abs (det[c] - lp[c][1]));
        }
        float g[3];
        for (int b = 0; b < 3; ++b) {
            env[b] += (level[b] > env[b] ? atk[b] : rls[b]) * (level[b] - env[b]);
            const float over = Decibels::gainToDecibels (env[b], -100.f) - thr;
            const float knee = over <= -3 ? 0 : over >= 3 ? over : (over + 3) * (over + 3) / 12.f;
            const float red = knee * (1.f - 1.f / ratio);
            worst[b] = jmax (worst[b], red);
            g[b] = Decibels::decibelsToGain (-red);
        }
        // gain-delta compression: unity gains give back x exactly
        for (int c = 0; c < 2; ++c) {
            split[c][0] += k1 * (x[c] - split[c][0]); split[c][1] += k2 * (x[c] - split[c][1]);
            band[c][0] = split[c][0]; band[c][2] = x[c] - split[c][1]; band[c][1] = x[c] - band[c][0] - band[c][2];
            for (int b = 0; b < 3; ++b) x[c] += (g[b] - 1.f) * band[c][b];
        }
        const float sd = 0.5f * (x[0] - x[1]);
        sideLp += ks * (sd - sideLp);
        const float add = width * (sd - sideLp);
        io[0][i] = x[0] + add; io[1][i] = x[1] - add;
    }
    for (int b = 0; b < 3; ++b) gr[b] = worst[b];

    // saturation + clipper: only the difference is filtered back, so 0 % is clean
    dsp::AudioBlock<float> block (io, 2, (size_t) n);
    auto up = os->processSamplesUp (block);
    const float satMix = std::pow (a, 1.8f) * mix (0.25f, 0.6f), k = mix (1.2f, 2.f), bias = 0.15f,
                tb = std::tanh (k * bias), norm = 1.f / (k * (1 - tb * tb)),
                t = Decibels::decibelsToGain (a * a * mix (-1.5f, -3.f)), clipMix = jmin (1.f, a * 10.f),
                room = jmax (0.01f, 1.f - t);
    float diff[2][128];
    for (int c = 0; c < 2; ++c) {
        auto* u = up.getChannelPointer ((size_t) c);
        for (size_t i = 0; i < up.getNumSamples(); ++i) {
            const float v = u[i], sat = (std::tanh (k * (v + bias)) - tb) * norm;
            float y = v + satMix * (sat - v);
            const float ay = std::abs (y);
            if (ay > t) y += clipMix * (std::copysign (t + room * std::tanh ((ay - t) / room), y) - y);
            diff[c][i] = y - v;
        }
    }
    float clean[2][32];
    for (int c = 0; c < 2; ++c) {
        for (int i = 0; i < n; ++i) { cleanDelay.pushSample (c, io[c][i]); clean[c][i] = cleanDelay.popSample (c); }
        FloatVectorOperations::copy (up.getChannelPointer ((size_t) c), diff[c], (int) up.getNumSamples());
    }
    os->processSamplesDown (block);

    const float dcR = 1.f - (float) (MathConstants<double>::twoPi * 10.0 / fs);
    const float push = Decibels::decibelsToGain (dr + std::pow (a, 2.2f) * mix (3.f, 6.f));
    const float ceil = Decibels::decibelsToGain (p ("ceiling"));
    const bool limOn = a > 0.0001f || dr > 0.0001f;
    for (int i = 0; i < n; ++i) {
        float y[2];
        for (int c = 0; c < 2; ++c) {
            const float d = io[c][i];
            dc[c] = d - dcIn[c] + dcR * dc[c]; dcIn[c] = d;
            y[c] = (clean[c][i] + dc[c]) * push;
        }
        limiter.process (y[0], y[1], ceil, limOn);
        for (int c = 0; c < 2; ++c) {
            const float dry = dryDelay.popSample (c);
            io[c][i] = y[c] * og + bp * (dry - y[c] * og);
        }
    }
}

void AbovProcessor::toggleCompare() {
    auto now = apvts.copyState();
    if (other.isValid()) apvts.replaceState (other);
    other = now;
}
void AbovProcessor::getStateInformation (MemoryBlock& d) {
    if (auto xml = apvts.copyState().createXml()) copyXmlToBinary (*xml, d);
}
void AbovProcessor::setStateInformation (const void* d, int size) {
    if (auto xml = getXmlFromBinary (d, size))
        if (xml->hasTagName (apvts.state.getType())) apvts.replaceState (ValueTree::fromXml (*xml));
}
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AbovProcessor(); }
