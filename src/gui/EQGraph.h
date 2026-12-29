#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_graphics/juce_graphics.h>
#include "hearGOD/biquad_chain.h"
#include "hearGOD/eq_graph_lut.h"
#include "hearGOD/peq_parser.h"
#include "hearGOD/types.h"
#include <vector>
#include <array>
#include <atomic>
#include <Accelerate/Accelerate.h>

namespace hearGOD {

// Displays EQ filter response + optional raw FR and target curve + 8192-pt FFT spectrum.
// Default normalization aligns Raw FR and Target by their 300 Hz - 3 kHz log average.
class EQGraph : public juce::Component
{
public:
    EQGraph();
    ~EQGraph() override { if (fftSetup_) vDSP_destroy_fftsetup(fftSetup_); }

    void setPreset(const PEQPreset& preset, float sampleRate = 48000.0f);
    void clearPreset();

    void setRawFR(std::vector<std::pair<float, float>> points);
    void clearRawFR();

    void setTargetCurve(std::vector<std::pair<float, float>> points);
    void clearTargetCurve();

    // Normalization: default is 300 Hz - 3 kHz band average; setNormFreq switches to single-freq.
    void setBandNorm(bool useBandAvg);
    bool isBandNorm() const noexcept { return useBandNorm_; }

    void setNormFreq(float hz);
    float normFreq() const noexcept { return normFreq_; }

    void setRawFROffset(float db);
    float rawFROffset() const noexcept { return rawFROffset_; }

    // Audio-thread safe — lock-free ring buffer.
    void pushWaveformSamples(const float* mono, int n) noexcept;

    // Driven by MainComponent's unified 30 Hz timer.
    void updateSpectrumIfReady();
    void drainStaleSamples() noexcept;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    static constexpr uint32_t kBg      = 0xFF13151B;
    static constexpr uint32_t kGrid    = 0xFF222633;
    static constexpr uint32_t kAccent  = 0xFF8B5CF6;
    static constexpr uint32_t kZeroDb  = 0xFF3C4257;
    static constexpr uint32_t kText    = 0xFF94A3B8;
    static constexpr uint32_t kRawFR   = 0xFF22D3EE; // cyan
    static constexpr uint32_t kTarget  = 0xFFE2E8F0; // soft white
    static constexpr uint32_t kResult  = 0xFFA78BFA; // bright purple

    std::vector<float> eqMag_;
    float              eqSampleRate_ = 48000.0f;
    PEQPreset          eqPreset_;
    bool               hasPreset_    = false;
    int                cachedWidth_  = 0;

    std::vector<float> freqLut_;
    std::vector<int>   specBinLut_;
    std::vector<float> specFracBinLut_;
    int                lutWidth_      = 0;
    float              lutSampleRate_ = 0.0f;

    juce::Image staticCache_;
    bool        staticCacheDirty_ = true;
    int         staticCacheW_     = 0;
    int         staticCacheH_     = 0;
    float       staticCacheScale_ = 1.0f;

    juce::Font labelFont_;
    juce::Font emptyFont_;

    std::vector<std::pair<float, float>> rawFRRaw_;
    std::vector<std::pair<float, float>> targetRaw_;

    bool  useBandNorm_ = true;
    float normFreq_    = 1000.0f;
    float rawFROffset_ = 0.0f;

    void ensureLuts(int width);
    void recomputeMagnitudes(int width);
    void rebuildStaticCache(int w, int h, float scale);

    std::vector<std::pair<float, float>> normalizedCopy(
        const std::vector<std::pair<float, float>>& pts,
        float extraOffsetDb = 0.0f) const;

    // 8192-point FFT (~5.86 Hz bin spacing at 48 kHz) eliminates sub-200 Hz staircase.
    static constexpr int kFFTOrder     = 13;
    static constexpr int kFFTSize      = 1 << kFFTOrder;
    static constexpr int kSpecBins     = kFFTSize / 2;
    static constexpr int kWaveRingSize = kFFTSize * 4;
    static constexpr uint32_t kSpectrum = 0x4DFFB3FF;

    std::array<float, kWaveRingSize> waveRing_{};
    std::atomic<int>  waveWrite_{0};
    std::atomic<bool> waveReady_{false};

    std::array<float, kFFTSize>   fftWindow_{};
    std::array<float, kFFTSize>   fftBuf_{};
    DSPSplitComplex               fftSplit_{};
    std::array<float, kSpecBins>  fftReal_{};
    std::array<float, kSpecBins>  fftImag_{};
    std::array<float, kSpecBins>  specMagSq_{};
    std::array<float, kSpecBins>  specDbTmp_{};
    std::array<float, kSpecBins>  specSmooth_{};
    FFTSetup                      fftSetup_{};
    bool                          specWasActive_ = false;

    void initFFT();
    bool runSpectrum();

    float yForDb(float db, float height, float dbRange = 20.0f) const noexcept;

    juce::Path buildCurvePath(
        const std::vector<std::pair<float, float>>& pts,
        int width, float H, float dbRange) const;
};

} // namespace hearGOD
