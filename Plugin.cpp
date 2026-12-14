#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "Saturation.h"
#include <optional>

using namespace juce;
using wanderer::Saturation;
namespace {
const StringArray styles{"Bloom", "Silk", "Tape", "Valve", "Clip", "Fold"};
struct Control {
    const char *id, *name, *unit;
    float low, high, initial;
};
constexpr Control controls[]{{"drive", "Drive", " dB", -12, 30, 0}, {"amount", "Amount", "%", 0, 100, 65},
                             {"bias", "Bias", "%", -100, 100, 0},   {"tone", "Tone", " dB", -9, 9, 0},
                             {"mix", "Mix", "%", 0, 100, 100},      {"output", "Output", " dB", -24, 12, 0}};
using Tree = AudioProcessorValueTreeState;
Tree::ParameterLayout layout() {
    Tree::ParameterLayout result;
    result.add(std::make_unique<AudioParameterChoice>(ParameterID{"style", 1}, "Style", styles, 0));
    for (auto c : controls)
        result.add(std::make_unique<AudioParameterFloat>(
            ParameterID{c.id, 1}, c.name, NormalisableRange<float>(c.low, c.high, 0.1f), c.initial,
            AudioParameterFloatAttributes().withLabel(c.unit)));
    result.add(std::make_unique<AudioParameterBool>(ParameterID{"bypass", 1}, "Bypass", false));
    return result;
}

class Processor final : public AudioProcessor {
  public:
    Processor()
        : AudioProcessor(BusesProperties()
                             .withInput("Input", AudioChannelSet::stereo(), true)
                             .withOutput("Output", AudioChannelSet::stereo(), true)) {
        for (int i = 0; i < 6; ++i)
            params[i] = state.getRawParameterValue(controls[i].id);
    }
    Tree state{*this, nullptr, "Wanderer", layout()};
    std::atomic<float> peaks[2]{};
    const String getName() const override { return "Wanderer Saturation"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 1.5; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String &) override {}
    bool hasEditor() const override { return true; }
    AudioProcessorEditor *createEditor() override;
    AudioProcessorParameter *getBypassParameter() const override { return state.getParameter("bypass"); }
    bool isBusesLayoutSupported(const BusesLayout &b) const override {
        auto out = b.getMainOutputChannelSet();
        return out == b.getMainInputChannelSet() &&
               (out == AudioChannelSet::mono() || out == AudioChannelSet::stereo());
    }
    void getStateInformation(MemoryBlock &data) override {
        copyXmlToBinary(*state.copyState().createXml(), data);
    }
    void setStateInformation(const void *data, int bytes) override {
        if (auto xml = getXmlFromBinary(data, bytes); xml && xml->hasTagName("Wanderer"))
            state.replaceState(ValueTree::fromXml(*xml));
    }

    void prepareToPlay(double rate, int block) override {
        chunkSize = jmax(1, block);
        oversample.initProcessing((size_t)chunkSize);
        const int latency = roundToInt(oversample.getLatencyInSamples());
        setLatencySamples(latency);
        dry.setSize(2, chunkSize);
        dry2x.setSize(2, 2 * chunkSize);
        delay.setSize(2, latency);
        constexpr int rates[]{44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000};
        // Use the nearest filter table for non-standard host rates.
        int hz = *std::min_element(std::begin(rates), std::end(rates), [rate](int a, int b) {
            return std::abs(a - 2 * rate) < std::abs(b - 2 * rate);
        });
        bloom.emplace(Saturation::Model::Bloom, hz, 0);
        silk.emplace(Saturation::Model::Silk, hz, 0);
        pole = 1 - std::exp(-MathConstants<double>::pi * 900 / rate);
        dcPole = 1 - std::exp(-MathConstants<double>::pi * 8 / rate);
        for (int i = 0; i < 6; ++i) {
            smooth[i].reset(i < 5 ? 2 * rate : rate, .015);
            weight[i].reset(2 * rate, .02);
        }
        active.reset(rate, .01);
        reset();
    }
    void reset() override {
        if (!bloom)
            return;
        resetWet();
        delay.clear();
        cursor = 0;

        targets(bypass->load() > .5f);
        for (int i = 0; i < 6; ++i) {
            smooth[i].setCurrentAndTargetValue(smooth[i].getTargetValue());
            weight[i].setCurrentAndTargetValue(weight[i].getTargetValue());
        }
        active.setCurrentAndTargetValue(active.getTargetValue());
        wetSleeping = false;
    }
    void releaseResources() override {}
    void processBlock(AudioBuffer<float> &buffer, MidiBuffer &) override {
        render(buffer, bypass->load() > .5f);
    }
    void processBlockBypassed(AudioBuffer<float> &buffer, MidiBuffer &) override { render(buffer, true); }

  private:
    std::atomic<float> *params[6]{};
    std::atomic<float> *style = state.getRawParameterValue("style");
    std::atomic<float> *bypass = state.getRawParameterValue("bypass");
    SmoothedValue<double> smooth[6], weight[6], active;
    std::optional<Saturation> bloom, silk;
    dsp::Oversampling<float> oversample{2, 1, dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true,
                                        true};
    AudioBuffer<float> delay, dry, dry2x;
    int chunkSize = 0, cursor = 0;
    double low[2]{}, dc[2]{}, pole = 0, dcPole = 0;
    float previousAmount = -1;
    bool wetSleeping = false;

    void resetWet() {
        oversample.reset();
        bloom->reset();
        silk->reset();
        low[0] = low[1] = dc[0] = dc[1] = 0;
        previousAmount = -1;
    }

    void targets(bool off) {
        const int selected = jlimit(0, 5, roundToInt(style->load()));
        // Start a freshly selected model with cleared history under the 20 ms fade.
        if (selected < 2 && weight[selected].getCurrentValue() == 0 && weight[selected].getTargetValue() == 0)
            (selected == 0 ? bloom : silk)->reset();
        for (int i = 0; i < 6; ++i) {
            double v = params[i]->load();
            if (i == 1)
                v = std::round(v * 10.) / 10.;
            smooth[i].setTargetValue(i == 0 || i == 3 || i == 5 ? Decibels::decibelsToGain(v) : v * .01);
            weight[i].setTargetValue(selected == i ? 1. : 0.);
        }
        active.setTargetValue(off ? 0. : 1.);
    }

    void colour(dsp::AudioBlock<float> block) {
        const bool stereo = block.getNumChannels() == 2;
        const bool runBloom = weight[0].getCurrentValue() > 0 || weight[0].getTargetValue() > 0;
        const bool runSilk = weight[1].getCurrentValue() > 0 || weight[1].getTargetValue() > 0;
        double lastBias = 1, tapeZero = 0, valveZero = 0, foldZero = 0;
        for (size_t i = 0; i < block.getNumSamples(); ++i) {
            if (i % 1024 == 0) {
                int n = (int)jmin(size_t(1024), block.getNumSamples() - i);
                if (runBloom)
                    bloom->beginBlock(n);
                if (runSilk)
                    silk->beginBlock(n);
            }
            const double drive = smooth[0].getNextValue();
            float amount = jlimit(0.f, 1.f, (float)smooth[1].getNextValue());
            const double bias = .45 * smooth[2].getNextValue(), tone = smooth[3].getNextValue();
            if ((runBloom || runSilk) && i % 16 == 0 && amount != previousAmount) {
                bloom->setAmount(amount);
                silk->setAmount(amount);
                previousAmount = amount;
            }
            double w[6];
            for (int j = 0; j < 6; ++j)
                w[j] = weight[j].getNextValue();
            if (bias != lastBias) {
                if (w[2])
                    tapeZero = std::tanh(bias);
                if (w[3])
                    valveZero = std::atan(1.6 * bias + .6);
                if (w[5])
                    foldZero = std::sin(bias);
                lastBias = bias;
            }
            double x[]{block.getSample(0, i) * drive, stereo ? block.getSample(1, i) * drive : 0.};
            double bloomSamples[]{x[0], x[1]}, silkSamples[]{x[0], x[1]};
            auto process = [&](Saturation &model, double *samples) {
                model.setBias(bias);
                if (stereo)
                    model.processStereo(samples[0], samples[1]);
                else
                    samples[0] = model.processMono(samples[0]);
            };
            if (runBloom)
                process(*bloom, bloomSamples);
            if (runSilk)
                process(*silk, silkSamples);
            for (size_t ch = 0; ch < block.getNumChannels(); ++ch) {
                double v = x[ch] + bias, shaped = 0;
                if (w[2])
                    shaped += w[2] * (std::tanh(v) - tapeZero);
                if (w[3])
                    shaped += w[3] * (std::atan(1.6 * v + .6) - valveZero) * .85;
                if (w[4])
                    shaped += w[4] * (jlimit(-.65, .65, v) - bias);
                if (w[5])
                    shaped += w[5] * (std::sin(v) - foldZero);
                double extra = (1 - w[0] - w[1]) * (1 - amount) * x[ch] + amount * shaped;
                dc[ch] += dcPole * (extra - dc[ch]);
                double y = (w[0] * bloomSamples[ch] + w[1] * silkSamples[ch] + extra - dc[ch]) / drive;
                low[ch] += pole * (y - low[ch]);
                block.setSample((int)ch, (int)i, (float)(low[ch] / tone + (y - low[ch]) * tone));
            }
        }
    }

    void render(AudioBuffer<float> &buffer, bool off) {
        ScopedNoDenormals noDenormals;
        if (!bloom)
            return;
        targets(off);
        const bool bypassed = off && !active.isSmoothing();
        const bool dryOnly = bypassed || (smooth[4].getCurrentValue() == 0 && !smooth[4].isSmoothing());
        if (wetSleeping && !dryOnly)
            resetWet();
        wetSleeping = dryOnly;
        const int channels = buffer.getNumChannels();
        if (channels < 1 || channels > 2)
            return;
        float in = 0, out = 0;
        for (int start = 0; start < buffer.getNumSamples(); start += chunkSize) {
            int n = jmin(chunkSize, buffer.getNumSamples() - start);
            auto part = dsp::AudioBlock<float>(buffer).getSubBlock((size_t)start, (size_t)n);
            for (int i = 0; i < n; ++i) {
                for (int ch = 0; ch < channels; ++ch) {
                    float v = part.getSample(ch, i);
                    if (!std::isfinite(v)) {
                        v = 0;
                        part.setSample(ch, i, v);
                    }
                    in = jmax(in, std::abs(v));
                    dry.setSample(ch, i, delay.getSample(ch, cursor));
                    delay.setSample(ch, cursor, v);
                }
                if (++cursor == delay.getNumSamples())
                    cursor = 0;
            }
            if (dryOnly) {
                for (int j = 0; j < 5; ++j)
                    smooth[j].skip(2 * n);
                for (auto &blend : weight)
                    blend.skip(2 * n);
                if (bypassed) {
                    smooth[5].skip(n);
                    for (int ch = 0; ch < channels; ++ch) {
                        buffer.copyFrom(ch, start, dry, ch, 0, n);
                        out = jmax(out, dry.getMagnitude(ch, 0, n));
                    }
                    continue;
                }
            } else {
                auto up = oversample.processSamplesUp(part).getSubsetChannelBlock(0, (size_t)channels);
                const bool blendDry = smooth[4].getCurrentValue() < 1 || smooth[4].isSmoothing();
                if (blendDry)
                    for (int ch = 0; ch < channels; ++ch)
                        dry2x.copyFrom(ch, 0, up.getChannelPointer((size_t)ch), 2 * n);
                colour(up);
                if (blendDry) {
                    // Blend inside 2x so dry and wet share the minimum-phase IIR oversampler without comb filtering.
                    for (int i = 0; i < 2 * n; ++i) {
                        double mix = smooth[4].getNextValue();
                        for (int ch = 0; ch < channels; ++ch) {
                            double d = dry2x.getSample(ch, i);
                            up.setSample(ch, i, (float)(d + mix * (up.getSample(ch, i) - d)));
                        }
                    }
                } else {
                    smooth[4].skip(2 * n);
                }
                oversample.processSamplesDown(part);
            }
            for (int i = 0; i < n; ++i) {
                double gain = smooth[5].getNextValue(), on = active.getNextValue();
                for (int ch = 0; ch < channels; ++ch) {
                    double d = dry.getSample(ch, i);
                    double y = gain * (dryOnly ? d : (double)part.getSample(ch, i));
                    float result = (float)(d + on * (y - d));
                    part.setSample(ch, i, result);
                    out = jmax(out, std::abs(result));
                }
            }
        }
        peaks[0].store(jmax(peaks[0].load(), in));
        peaks[1].store(jmax(peaks[1].load(), out));
    }
};
#include "Editor.h"
} // namespace
AudioProcessor *JUCE_CALLTYPE createPluginFilter() {
    return new Processor;
}
