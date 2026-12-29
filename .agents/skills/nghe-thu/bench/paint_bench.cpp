// Median time of one paint, in ms, at the size of the 1100x680 window on a Retina screen.
#include <juce_gui_extra/juce_gui_extra.h>
#include "EQGraph.h"
#include "MultiChannelMeter.h"
#include "hearGOD/peq_parser.h"
#include <algorithm>
#include <cstdio>
#include <vector>
using namespace hearGOD;

static double medianPaintMs(juce::Component& c)
{
    juce::Image img(juce::Image::ARGB, c.getWidth() * 2, c.getHeight() * 2, true);
    std::vector<double> ms;
    for (int i = 0; i < 220; ++i) {
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        {
            juce::Graphics g(img);
            g.addTransform(juce::AffineTransform::scale(2.0f));
            c.paintEntireComponent(g, true);
        }
        if (i >= 20) ms.push_back(juce::Time::getMillisecondCounterHiRes() - t0);
    }
    std::nth_element(ms.begin(), ms.begin() + (long) ms.size() / 2, ms.end());
    return ms[ms.size() / 2];
}

static void letTimersRun(EQGraph& graph)
{
    juce::Random r(1);
    std::vector<float> noise(256);
    for (int i = 0; i < 20; ++i) {
        for (int k = 0; k < 20; ++k) {
            for (auto& s : noise) s = r.nextFloat() * 0.4f - 0.2f;
            graph.pushWaveformSamples(noise.data(), (int) noise.size());
        }
        juce::MessageManager::getInstance()->runDispatchLoopUntil(40);
    }
}

int main(int argc, char** argv)
{
    if (argc < 2) { std::puts("usage: paint_bench <eq.txt>"); return 2; }
    juce::ScopedJuceInitialiser_GUI init;

    std::vector<std::pair<float, float>> curve;  // as dense as a real measurement file
    for (int i = 0; i < 480; ++i) {
        const float x = (float) i / 479.0f;
        curve.emplace_back(20.0f * std::pow(1000.0f, x), 6.0f * std::sin(x * 9.0f));
    }

    EQGraph graph;
    graph.setSize(684, 528);
    letTimersRun(graph);
    std::printf("graph, spectrum only      %.2f ms\n", medianPaintMs(graph));
    if (auto eq = parsePEQ(argv[1], 48000.0f)) graph.setPreset(*eq, 48000.0f);
    std::printf("graph, + EQ curve         %.2f ms\n", medianPaintMs(graph));
    graph.setRawFR(curve);
    graph.setTargetCurve(curve);
    std::printf("graph, + Raw FR, Target   %.2f ms\n", medianPaintMs(graph));

    MultiChannelMeter meter;
    meter.setSize(148, 556);
    meter.setActiveChannels(16);
    for (int c = 0; c < 16; ++c) meter.setInputPeak(c, 0.02f * (float) (c + 1));
    meter.setBinauralPeak(0.3f, 0.3f);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(100);
    std::printf("meter, 16 channels        %.2f ms\n", medianPaintMs(meter));
    return 0;
}
