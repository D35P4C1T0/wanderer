#include <juce_audio_processors/juce_audio_processors.h>
#include <iostream>
using namespace juce;
int main(int argc, char **argv) {
    ScopedJuceInitialiser_GUI gui;
    std::unique_ptr<AudioProcessor> p(createPluginFilter());
    auto set = [&](int i, float v) { p->getParameters()[i]->setValueNotifyingHost(v); };
    auto fill = [](AudioBuffer<float> &b, int t0 = 0) {
        for (int i = 0; i < b.getNumSamples(); ++i) {
            b.setSample(0, i, .5f * std::sin(.1f * (t0 + i)));
            if (b.getNumChannels() == 2)
                b.setSample(1, i, .35f * std::cos(.17f * (t0 + i)));
        }
    };
    MidiBuffer midi;
    if (argc == 2 && String(argv[1]) == "--bench") {
        constexpr int frames = 128, rate = 48000, blocks = 1500;
        p->setPlayConfigDetails(2, 2, rate, frames);
        p->prepareToPlay(rate, frames);
        AudioBuffer<float> src(2, frames), buf(2, frames);
        fill(src);
        for (int mode = 0; mode < 7; ++mode) {
            set(0, (mode % 6) / 5.f);
            set(7, mode == 6 ? 1.f : 0.f);
            p->reset();
            auto render = [&] { buf.makeCopyOf(src); p->processBlock(buf, midi); };
            for (int i = 0; i < 100; ++i)
                render();
            double start = Time::getMillisecondCounterHiRes();
            for (int i = 0; i < blocks; ++i)
                render();
            std::cout << mode << " " << (Time::getMillisecondCounterHiRes() - start) * 1000 / blocks
                      << " us/block " << buf.getRMSLevel(0, 0, frames) << " rms\n";
        }
        return 0;
    }
    for (int count : {1, 2}) {
        p->setPlayConfigDetails(count, count, 48000, 128);
        p->prepareToPlay(48000, 128);
        AudioBuffer<float> buf(count, 513), expected(count, 513);
        set(1, .7f);
        double last = 0;
        for (int style = 0; style < 6; ++style) {
            set(0, style / 5.f);
            p->reset();
            fill(buf);
            p->processBlock(buf, midi);
            double rms = buf.getRMSLevel(0, 0, 513);
            if (!std::isfinite(rms) || rms < .01 || std::abs(rms - last) < 1e-5)
                return 1;
            last = rms;
            set(3, 1);
            p->reset();
            buf.clear();
            p->processBlock(buf, midi);
            if (buf.getMagnitude(0, 513) > .005f)
                return 6;
            set(3, .5f);
        }
        set(0, 0);
        p->reset();
        buf.clear();
        buf.setSample(0, 0, std::numeric_limits<float>::quiet_NaN());
        buf.setSample(count - 1, 1, std::numeric_limits<float>::infinity());
        p->processBlock(buf, midi);
        for (int ch = 0; ch < count; ++ch)
            if (!std::isfinite(buf.getRMSLevel(ch, 0, 513)))
                return 8;
        set(0, 1);
        for (int mode = 0; mode < 2; ++mode) {
            set(5, (float)mode);
            set(7, (float)mode);
            p->reset();
            buf.clear();
            buf.setSample(0, 0, 1);
            p->processBlock(buf, midi);
            for (int i = 0; i < 513; ++i)
                if (buf.getSample(0, i) != (i == p->getLatencySamples() ? 1.f : 0.f))
                    return 2;
        }
        std::unique_ptr<AudioProcessor> target(createPluginFilter());
        target->setPlayConfigDetails(count, count, 48000, 128);
        target->prepareToPlay(48000, 128);
        auto checkTransition = [&](int style) {
            set(0, style / 5.f);
            for (int i = 0; i < p->getParameters().size(); ++i)
                target->getParameters()[i]->setValueNotifyingHost(p->getParameters()[i]->getValue());
            target->reset();
            for (int block = 0; block < 40; ++block) {
                fill(buf, block * 513);
                expected.makeCopyOf(buf);
                p->processBlock(buf, midi);
                target->processBlock(expected, midi);
                for (int ch = 0; ch < count; ++ch) {
                    if (!std::isfinite(buf.getRMSLevel(ch, 0, 513)))
                        return false;
                    if (block == 39) {
                        buf.addFrom(ch, 0, expected, ch, 0, 513, -1.f);
                        if (!(expected.getRMSLevel(ch, 0, 513) > .01f && buf.getMagnitude(ch, 0, 513) < 1e-6f))
                            return false;
                    }
                }
            }
            return true;
        };
        set(0, 0);
        buf.clear();
        p->processBlockBypassed(buf, midi);
        set(7, 0);
        for (int style : {0, 1, 3, 0, 5})
            if (!checkTransition(style))
                return 7;
        set(5, 0);
        set(6, .5f);
        for (int i = 0; i < 3; ++i) {
            buf.clear();
            buf.setSample(0, 0, 1);
            p->processBlock(buf, midi);
        }
        if (std::abs(buf.getSample(0, p->getLatencySamples()) - Decibels::decibelsToGain(-6.f)) > 1e-6f)
            return 9;
        set(5, 1);
        if (!checkTransition(5))
            return 10;
        set(6, 24.f / 36);
        p->setPlayConfigDetails(count, count, 44100, 128);
        p->prepareToPlay(44100, 128);
        set(0, .4f);
        set(1, 12.f / 42);
        set(2, 0);
        set(5, .5f);
        p->reset();
        AudioBuffer<float> hf(count, 2048);
        for (int ch = 0; ch < count; ++ch)
            for (int i = 0; i < 2048; ++i)
                hf.setSample(ch, i, .5f * std::sin(2.f * MathConstants<float>::pi * 18000.f * i / 44100.f));
        float inRms = hf.getRMSLevel(0, 1024, 1024);
        p->processBlock(hf, midi);
        if (std::abs(hf.getRMSLevel(0, 1024, 1024) / inRms - 1.f) > .02f)
            return 11;
        set(0, 1);
        set(1, .7f);
        set(2, .65f);
        set(5, 1);
        target->releaseResources();
        p->releaseResources();
    }
    MemoryBlock saved;
    p->getStateInformation(saved);
    set(0, 0);
    p->setStateInformation(saved.getData(), (int)saved.getSize());
    if (p->getParameters()[0]->getValue() != 1)
        return 3;
    set(0, 0);
    set(1, 12.f / 42);
    std::unique_ptr<AudioProcessorEditor> editor(p->createEditor());
    if (!editor)
        return 4;
    FileOutputStream file(File::getCurrentWorkingDirectory().getChildFile("editor.png"));
    file.setPosition(0);
    file.truncate();
    if (!PNGImageFormat().writeImageToStream(editor->createComponentSnapshot(editor->getLocalBounds()), file))
        return 5;
    std::cout << "Passed, latency " << p->getLatencySamples() << " samples\n";
}
