#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

// Lookahead limiter (sample peak; not a certified true-peak limiter).
struct Limiter {
    static constexpr int N = 1024;
    float dl[2][N]{}, mv[N]{}, box[N]{}; int64_t mi[N]{}, n = 0; int head = 0, tail = 0, L = 64;
    double sum = 0; float env = 1, rel = 0;
    void prepare (double sr) {
        L = juce::jlimit (1, N - 2, (int) std::round (sr * 0.0015)); rel = 1.f - (float) std::exp (-1.0 / (0.08 * sr));
        for (auto& c : dl) std::fill (c, c + N, 0.f);
        std::fill (box, box + N, 1.f); sum = L; env = 1; n = 0; head = tail = 0;
    }
    float process (float& l, float& r, float ceiling, bool on) {
        const float pk = juce::jmax (std::abs (l), std::abs (r));
        const float t = (on && pk > ceiling) ? ceiling / pk : 1.f;
        while (head != tail && mv[(tail + N - 1) % N] >= t) tail = (tail + N - 1) % N;
        mv[tail] = t; mi[tail] = n; tail = (tail + 1) % N;
        while (mi[head] < n - L) head = (head + 1) % N;
        env = juce::jmin (mv[head], env + (1.f - env) * rel);
        const int p = (int) (n % L); sum += env - box[p]; box[p] = env;
        const int w = (int) (n % N), rd = (int) ((n + N - L) % N);
        dl[0][w] = l; dl[1][w] = r;
        const float g = juce::jmin (1.f, (float) (sum / L));
        l = dl[0][rd] * g; r = dl[1][rd] * g; ++n; return g;
    }
};

class AbovProcessor : public juce::AudioProcessor {
public:
    AbovProcessor();
    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "ABOV"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter ("bypass"); }
    void toggleCompare();

    juce::AudioProcessorValueTreeState apvts;
    std::atomic<float> inPk{0}, inRms{0}, outPk{0}, outRms{0}, gr[3]{};
private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    float p (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    void chunk (float* l, float* r, const float* sl, const float* sr, int n);
    double fs = 48000; int latency = 0;
    juce::SmoothedValue<float> amount, mode, inG, outG, drive, byp;
    juce::dsp::IIR::Filter<float> eq[3][2];
    float lp[2][2]{}, split[2][2]{}, env[3]{}, sideLp = 0, dc[2]{}, dcIn[2]{};
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> cleanDelay{4096}, dryDelay{4096};
    Limiter limiter;
    juce::ValueTree other;
};
