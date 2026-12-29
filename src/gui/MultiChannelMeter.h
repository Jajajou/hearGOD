#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "hearGOD/meter_math.h"
#include "hearGOD/types.h"
#include <array>
#include <atomic>

namespace hearGOD {

// Output & optional 16-channel peak meter with retina-cached background and dB labels.
class MultiChannelMeter : public juce::Component
{
public:
    MultiChannelMeter();
    ~MultiChannelMeter() override = default;

    void setActiveChannels(int numChannels);
    void setChannelLayout(const ChannelMap& map, int numChannels);
    void setCompactStereoOnly(bool compact);
    bool isCompactStereoOnly() const noexcept { return compactStereoOnly_; }

    void setInputPeak(int channelIndex, float linear);
    void setBinauralPeak(float peakL, float peakR);

    void tick();

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    int        numChannels_       = 16;
    bool       compactStereoOnly_ = true;
    ChannelMap channelMap_        = defaultAtmos916Layout();

    struct Chan {
        std::atomic<float> peak{0.0f};
        MeterChannelState  state;
    };

    std::array<Chan, MAX_CHANNELS> inputs_;
    Chan binauralL_;
    Chan binauralR_;

    static constexpr int   kHoldFrames    = kMeterHoldFrames30Hz;
    static constexpr float kDecayPerFrame = kMeterDecay30Hz;
    static constexpr float kBarH          = 13.0f;
    static constexpr float kGap           = 3.0f;
    static constexpr float kTagW          = 30.0f;
    static constexpr float kDbW           = 42.0f;
    static constexpr float kSectionGap    = 10.0f;

    juce::Font sectionFont_;
    juce::Font meterFont_;

    juce::Image staticBg_;
    bool        staticBgDirty_ = true;
    int         staticBgW_     = 0;
    int         staticBgH_     = 0;
    float       staticBgScale_ = 1.0f;

    juce::Image inputGradImg_;
    juce::Image binauralGradImg_;
    int         gradW_     = 0;
    float       gradScale_ = 1.0f;

    struct DbLabelCache {
        juce::String text;
        juce::Image  img;
    };
    juce::Image                            infImg_;
    std::array<DbLabelCache, MAX_CHANNELS> inputDbCache_;
    DbLabelCache                           binLDbCache_;
    DbLabelCache                           binRDbCache_;
    float                                  dbCacheScale_ = 1.0f;

    void rebuildStaticCache(int w, int h, float scale);
    void rebuildGradientImages(int innerW, float scale);
    void rebuildInfImage(float scale);
    void drawDynamicRow(juce::Graphics& g, float y, int barX, int barW,
                        const Chan& ch, DbLabelCache& cache,
                        bool isBinaural, float scale);

    float linearToNorm(float linear) const noexcept;
    juce::String dbText(float linear) const;
};

} // namespace hearGOD
