#include "EQGraph.h"
#include <cmath>
#include <algorithm>
#include <Accelerate/Accelerate.h>

namespace hearGOD {

EQGraph::EQGraph()
    : labelFont_(juce::FontOptions{}.withHeight(10.0f))
    , emptyFont_(juce::FontOptions{}.withHeight(12.0f))
{
    setOpaque(true);
    initFFT();
}

void EQGraph::initFFT()
{
    fftSetup_ = vDSP_create_fftsetup(kFFTOrder, FFT_RADIX2);
    fftSplit_.realp = fftReal_.data();
    fftSplit_.imagp = fftImag_.data();

    // Pre-compute Hann window
    for (int i = 0; i < kFFTSize; ++i) {
        const auto idx = static_cast<size_t>(i);
        const float phase = 2.0f * static_cast<float>(M_PI) * static_cast<float>(i)
                          / static_cast<float>(kFFTSize - 1);
        fftWindow_[idx] = 0.5f * (1.0f - std::cos(phase));
    }

    specSmooth_.fill(-120.0f);
}

void EQGraph::updateSpectrumIfReady()
{
    if (waveReady_.exchange(false, std::memory_order_acq_rel)) {
        if (runSpectrum())
            repaint();
    }
}

void EQGraph::drainStaleSamples() noexcept
{
    waveReady_.store(false, std::memory_order_relaxed);
}

bool EQGraph::runSpectrum()
{
    // Snapshot newest kFFTSize samples from ring (GUI thread, no lock needed —
    // worst case we read a partially-written frame, acceptable for a visualizer).
    const int writePos  = waveWrite_.load(std::memory_order_acquire);
    const int startIdx  = (writePos + kWaveRingSize - kFFTSize) & (kWaveRingSize - 1);
    const int firstPart = std::min(kFFTSize, kWaveRingSize - startIdx);
    std::copy_n(waveRing_.data() + startIdx, firstPart, fftBuf_.data());
    if (firstPart < kFFTSize)
        std::copy_n(waveRing_.data(), kFFTSize - firstPart, fftBuf_.data() + firstPart);

    vDSP_vmul(fftBuf_.data(), 1, fftWindow_.data(), 1, fftBuf_.data(), 1, kFFTSize);

    // Pack real into split-complex (imaginary = 0 -> interleaved pairs trick)
    vDSP_ctoz(reinterpret_cast<DSPComplex*>(fftBuf_.data()),
               2, &fftSplit_, 1, kSpecBins);

    vDSP_fft_zrip(fftSetup_, &fftSplit_, 1, kFFTOrder, FFT_FORWARD);

    // Squared magnitude -> normalized power -> dB (floored at -180 dB to avoid -inf)
    vDSP_zvmags(&fftSplit_, 1, specMagSq_.data(), 1, kSpecBins);

    float invRefSq = 1.0f / (static_cast<float>(kFFTSize) * static_cast<float>(kFFTSize));
    vDSP_vsmul(specMagSq_.data(), 1, &invRefSq, specMagSq_.data(), 1, kSpecBins);

    float minPower = 1e-18f;
    vDSP_vthr(specMagSq_.data(), 1, &minPower, specMagSq_.data(), 1, kSpecBins);

    float one = 1.0f;
    vDSP_vdbcon(specMagSq_.data(), 1, &one, specDbTmp_.data(), 1, kSpecBins, 0);

    // Leaky-integrator smooth (alpha = 0.25 new, 0.75 old) for bins 1..kSpecBins-1
    float alpha = 0.25f;
    float beta  = 0.75f;
    vDSP_vsmul(specSmooth_.data() + 1, 1, &beta, specSmooth_.data() + 1, 1, kSpecBins - 1);
    vDSP_vsma(specDbTmp_.data() + 1, 1, &alpha,
              specSmooth_.data() + 1, 1, specSmooth_.data() + 1, 1, kSpecBins - 1);

    constexpr float kSpecFloor = -90.0f;
    const bool isActive     = spectrumHasVisibleEnergy(specSmooth_.data(), kSpecBins, kSpecFloor);
    const bool needsRepaint = isActive || specWasActive_;
    specWasActive_ = isActive;
    return needsRepaint;
}

// --------------------------------------------------------------------------
// Public API
// --------------------------------------------------------------------------

void EQGraph::setPreset(const PEQPreset& preset, float sampleRate)
{
    eqPreset_         = preset;
    eqSampleRate_     = sampleRate;
    hasPreset_        = true;
    staticCacheDirty_ = true;
    const int w = getWidth() > 0 ? getWidth() : 512;
    ensureLuts(w);
    recomputeMagnitudes(w);
    repaint();
}

void EQGraph::clearPreset()
{
    hasPreset_        = false;
    eqMag_.clear();
    staticCacheDirty_ = true;
    repaint();
}

void EQGraph::setRawFR(std::vector<std::pair<float, float>> points)
{
    std::sort(points.begin(), points.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    rawFRRaw_         = std::move(points);
    staticCacheDirty_ = true;
    repaint();
}

void EQGraph::clearRawFR()
{
    rawFRRaw_.clear();
    staticCacheDirty_ = true;
    repaint();
}

void EQGraph::setTargetCurve(std::vector<std::pair<float, float>> points)
{
    std::sort(points.begin(), points.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    targetRaw_        = std::move(points);
    staticCacheDirty_ = true;
    repaint();
}

void EQGraph::clearTargetCurve()
{
    targetRaw_.clear();
    staticCacheDirty_ = true;
    repaint();
}

void EQGraph::pushWaveformSamples(const float* mono, int n) noexcept
{
    int write = waveWrite_.load(std::memory_order_relaxed);
    for (int i = 0; i < n; ++i) {
        waveRing_[write & (kWaveRingSize - 1)] = mono[i];
        ++write;
    }
    waveWrite_.store(write, std::memory_order_release);
    waveReady_.store(true, std::memory_order_release);
}

void EQGraph::setNormFreq(float hz)
{
    if (std::abs(normFreq_ - hz) > 1e-3f) {
        normFreq_         = hz;
        staticCacheDirty_ = true;
        repaint();
    }
}

void EQGraph::setRawFROffset(float db)
{
    if (std::abs(rawFROffset_ - db) > 1e-4f) {
        rawFROffset_      = db;
        staticCacheDirty_ = true;
        repaint();
    }
}

void EQGraph::resized()
{
    const int w = getWidth();
    if (w > 0) {
        ensureLuts(w);
        if (hasPreset_ && cachedWidth_ != w)
            recomputeMagnitudes(w);
    }
    staticCacheDirty_ = true;
}

// --------------------------------------------------------------------------
// LUT & Magnitude computation
// --------------------------------------------------------------------------

void EQGraph::ensureLuts(int width)
{
    if (width <= 0) return;

    if (lutWidth_ != width) {
        freqLut_       = buildFreqLut(width);
        lutWidth_      = width;
        specBinLut_    = buildSpecBinLut(freqLut_, eqSampleRate_, kSpecBins);
        lutSampleRate_ = eqSampleRate_;
    } else if (std::abs(lutSampleRate_ - eqSampleRate_) > 1e-1f) {
        specBinLut_    = buildSpecBinLut(freqLut_, eqSampleRate_, kSpecBins);
        lutSampleRate_ = eqSampleRate_;
    }
}

static float biquadMagnitudeDb(const BiquadCoeff& c, float freqHz, float sr) noexcept
{
    const float w    = 2.0f * juce::MathConstants<float>::pi * freqHz / sr;
    const float cosw = std::cos(w), cos2w = std::cos(2.0f * w);
    const float sinw = std::sin(w), sin2w = std::sin(2.0f * w);
    const float nR   = c.b0 + c.b1 * cosw + c.b2 * cos2w;
    const float nI   = -(c.b1 * sinw + c.b2 * sin2w);
    const float dR   = 1.0f + c.a1 * cosw + c.a2 * cos2w;
    const float dI   = -(c.a1 * sinw + c.a2 * sin2w);
    const float d    = dR * dR + dI * dI;
    if (d < 1e-12f) return 0.0f;
    return 10.0f * std::log10((nR * nR + nI * nI) / d);
}

void EQGraph::recomputeMagnitudes(int width)
{
    if (!hasPreset_ || width <= 0) { eqMag_.clear(); return; }
    ensureLuts(width);
    eqMag_.resize(static_cast<size_t>(width));
    cachedWidth_ = width;
    const auto coeffs = buildCoeffs(eqPreset_, eqSampleRate_);
    for (int x = 0; x < width; ++x) {
        const float freq = freqLut_[static_cast<size_t>(x)];
        float db = eqPreset_.preampDb;
        for (const auto& c : coeffs)
            db += biquadMagnitudeDb(c, freq, eqSampleRate_);
        eqMag_[static_cast<size_t>(x)] = db;
    }
}

// --------------------------------------------------------------------------
// Helpers
// --------------------------------------------------------------------------

float EQGraph::yForDb(float db, float height, float dbRange) const noexcept
{
    return height * 0.5f - (db / dbRange) * (height * 0.5f);
}

std::vector<std::pair<float, float>> EQGraph::normalizedCopy(
    const std::vector<std::pair<float, float>>& pts, float extraOffsetDb) const
{
    if (pts.empty()) return {};
    const float ref = interpolateLogFreq(pts, normFreq_);
    auto out = pts;
    for (auto& p : out) p.second = p.second - ref + extraOffsetDb;
    return out;
}

juce::Path EQGraph::buildCurvePath(
    const std::vector<std::pair<float, float>>& pts,
    int width, float H, float dbRange) const
{
    juce::Path path;
    const int cols = std::min(width, static_cast<int>(freqLut_.size()));
    bool started = false;
    for (int x = 0; x < cols; ++x) {
        const float db = interpolateLogFreq(pts, freqLut_[static_cast<size_t>(x)]);
        const float y  = yForDb(db, H, dbRange);
        if (!started) { path.startNewSubPath(static_cast<float>(x), y); started = true; }
        else          { path.lineTo(static_cast<float>(x), y); }
    }
    return path;
}

// --------------------------------------------------------------------------
// Static background + curve cache
// --------------------------------------------------------------------------

void EQGraph::rebuildStaticCache(int w, int h, float scale)
{
    ensureLuts(w);
    if (hasPreset_ && cachedWidth_ != w)
        recomputeMagnitudes(w);

    const int pxW = std::max(1, static_cast<int>(std::ceil(static_cast<float>(w) * scale)));
    const int pxH = std::max(1, static_cast<int>(std::ceil(static_cast<float>(h) * scale)));
    staticCache_ = juce::Image(juce::Image::RGB, pxW, pxH, false);

    juce::Graphics g(staticCache_);
    g.addTransform(juce::AffineTransform::scale(scale));

    const float W = static_cast<float>(w);
    const float H = static_cast<float>(h);
    constexpr float kDbRange = 20.0f;

    g.fillAll(juce::Colour(kBg));

    // dB grid
    g.setColour(juce::Colour(kGrid));
    for (float db : { -20.0f, -10.0f, 10.0f, 20.0f })
        g.drawHorizontalLine(static_cast<int>(yForDb(db, H)), 0.0f, W);
    for (float freq : { 20.0f, 50.0f, 100.0f, 200.0f, 500.0f,
                        1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f }) {
        const float t = std::log(freq / 20.0f) / std::log(1000.0f);
        g.drawVerticalLine(static_cast<int>(t * W), 0.0f, H);
    }

    // 0 dB line (brighter)
    g.setColour(juce::Colour(kZeroDb));
    g.drawHorizontalLine(static_cast<int>(yForDb(0.0f, H)), 0.0f, W);

    // Freq labels
    g.setColour(juce::Colour(kText));
    g.setFont(labelFont_);
    for (auto [freq, label] : std::initializer_list<std::pair<float, const char*>>{
            {100.0f, "100"}, {1000.0f, "1k"}, {10000.0f, "10k"}}) {
        const float t = std::log(freq / 20.0f) / std::log(1000.0f);
        g.drawText(label, static_cast<int>(t * W - 12), static_cast<int>(H - 14), 24, 12,
                   juce::Justification::centred);
    }

    // dB labels (right margin)
    for (float db : { -20.0f, -10.0f, 0.0f, 10.0f, 20.0f }) {
        const float y = yForDb(db, H);
        g.drawText(juce::String(static_cast<int>(db)), static_cast<int>(W - 36),
                   static_cast<int>(y - 6), 28, 12, juce::Justification::centredRight);
    }

    // Norm reference line (subtle vertical at normFreq_)
    {
        const float t  = std::log(normFreq_ / 20.0f) / std::log(1000.0f);
        const float nx = t * W;
        g.setColour(juce::Colour(kText).withAlpha(0.3f));
        g.drawVerticalLine(static_cast<int>(nx), 0.0f, H);
    }

    // ---- Prepare normalized copies ----
    const auto rawNorm    = normalizedCopy(rawFRRaw_, rawFROffset_);
    const auto targetNorm = normalizedCopy(targetRaw_);

    // ---- Target curve (white, behind everything) ----
    if (!targetNorm.empty()) {
        g.setColour(juce::Colour(kTarget).withAlpha(0.55f));
        g.strokePath(buildCurvePath(targetNorm, w, H, kDbRange), juce::PathStrokeType(1.5f));
    }

    // ---- Raw FR (cyan) ----
    if (!rawNorm.empty()) {
        g.setColour(juce::Colour(kRawFR).withAlpha(0.75f));
        g.strokePath(buildCurvePath(rawNorm, w, H, kDbRange), juce::PathStrokeType(1.5f));

        // Raw + EQ result
        if (hasPreset_ && !eqMag_.empty()) {
            juce::Path result;
            bool started = false;
            const int cols = std::min({ static_cast<int>(eqMag_.size()),
                                        w,
                                        static_cast<int>(freqLut_.size()) });
            for (int x = 0; x < cols; ++x) {
                const float db = interpolateLogFreq(rawNorm, freqLut_[static_cast<size_t>(x)])
                               + eqMag_[static_cast<size_t>(x)];
                const float y  = yForDb(db, H, kDbRange);
                if (!started) { result.startNewSubPath(static_cast<float>(x), y); started = true; }
                else          { result.lineTo(static_cast<float>(x), y); }
            }
            juce::Path fill = result;
            fill.lineTo(W, yForDb(0.0f, H));
            fill.lineTo(0.0f, yForDb(0.0f, H));
            fill.closeSubPath();
            g.setColour(juce::Colour(kResult).withAlpha(0.12f));
            g.fillPath(fill);
            g.setColour(juce::Colour(kResult).withAlpha(0.9f));
            g.strokePath(result, juce::PathStrokeType(1.8f));
        }
    } else if (hasPreset_ && !eqMag_.empty()) {
        // No raw FR — plain EQ filter display
        juce::Path curve;
        const int cols = std::min(static_cast<int>(eqMag_.size()), w);
        if (cols > 0) {
            curve.startNewSubPath(0.0f, yForDb(eqMag_[0], H));
            for (int x = 1; x < cols; ++x)
                curve.lineTo(static_cast<float>(x), yForDb(eqMag_[static_cast<size_t>(x)], H));
        }
        juce::Path fill = curve;
        fill.lineTo(W, yForDb(0.0f, H));
        fill.lineTo(0.0f, yForDb(0.0f, H));
        fill.closeSubPath();
        g.setColour(juce::Colour(kAccent).withAlpha(0.15f));
        g.fillPath(fill);
        g.setColour(juce::Colour(kAccent));
        g.strokePath(curve, juce::PathStrokeType(1.5f));
    } else {
        g.setColour(juce::Colour(kText));
        g.setFont(emptyFont_);
        g.drawText("No EQ loaded", juce::Rectangle<float>(W, H).reduced(8.0f),
                   juce::Justification::centred);
    }

    // ---- Legend ----
    {
        int lx = 8, ly = 6;
        const int sw = 14, gap = 8, th = 12, tw = 72;
        auto drawItem = [&](uint32_t col, float alpha, const char* label) {
            g.setColour(juce::Colour(col).withAlpha(alpha));
            g.fillRect(static_cast<float>(lx), static_cast<float>(ly + 5),
                       static_cast<float>(sw), 2.0f);
            g.setColour(juce::Colour(kText));
            g.setFont(labelFont_);
            g.drawText(label, lx + sw + 4, ly, tw, th, juce::Justification::centredLeft);
            lx += sw + 4 + tw + gap;
        };

        if (!rawFRRaw_.empty()) {
            juce::String rawLabel = "Raw FR";
            if (rawFROffset_ != 0.0f)
                rawLabel += " (" + juce::String(rawFROffset_, 1) + " dB)";
            drawItem(kRawFR, 0.75f, rawLabel.toRawUTF8());
            if (hasPreset_) drawItem(kResult, 0.9f, "Raw + EQ");
        } else if (hasPreset_) {
            drawItem(kAccent, 1.0f, "EQ filter");
        }
        if (!targetRaw_.empty()) drawItem(kTarget, 0.55f, "Target");

        // Norm Hz indicator (top-right)
        g.setColour(juce::Colour(kText).withAlpha(0.6f));
        g.setFont(labelFont_);
        juce::String normStr = "Norm: ";
        normStr += normFreq_ >= 1000.0f
            ? (juce::String(normFreq_ / 1000.0f, 0) + " kHz")
            : (juce::String(static_cast<int>(normFreq_)) + " Hz");
        g.drawText(normStr, static_cast<int>(W - 80), ly, 72, th,
                   juce::Justification::centredRight);
    }

    staticCacheW_     = w;
    staticCacheH_     = h;
    staticCacheScale_ = scale;
    staticCacheDirty_ = false;
}

// --------------------------------------------------------------------------
// Paint
// --------------------------------------------------------------------------

void EQGraph::paint(juce::Graphics& g)
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;

    const float scale = std::max(1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (staticCacheDirty_ || staticCache_.isNull() ||
        staticCacheW_ != w || staticCacheH_ != h || std::abs(staticCacheScale_ - scale) > 1e-4f)
    {
        rebuildStaticCache(w, h, scale);
    }

    g.setOpacity(1.0f);
    g.drawImage(staticCache_, 0, 0, w, h,
                0, 0, staticCache_.getWidth(), staticCache_.getHeight());

    // Dynamic spectrum analyzer overlay — uses precomputed specBinLut_ (zero pow/log).
    if (specWasActive_ && w > 1 && static_cast<int>(specBinLut_.size()) >= w)
    {
        constexpr float kSpecFloor = -90.0f;
        constexpr float kSpecCeil  =   0.0f;
        constexpr float kInvRange  = 1.0f / (kSpecCeil - kSpecFloor);
        const float H = static_cast<float>(h);

        juce::Path spec;
        spec.startNewSubPath(0.0f, H);
        int lastPx = 0;

        for (int px = 0; px < w; ++px)
        {
            const int bin = specBinLut_[static_cast<size_t>(px)];
            if (bin < 0) break;

            const float db = std::clamp(specSmooth_[static_cast<size_t>(bin)],
                                        kSpecFloor, kSpecCeil);
            const float py = H * (1.0f - (db - kSpecFloor) * kInvRange);
            spec.lineTo(static_cast<float>(px), py);
            lastPx = px;
        }
        spec.lineTo(static_cast<float>(lastPx), H);
        spec.closeSubPath();

        g.setColour(juce::Colour(kSpectrum).withAlpha(0.18f));
        g.fillPath(spec);
        g.setColour(juce::Colour(kSpectrum).withAlpha(0.70f));
        g.strokePath(spec, juce::PathStrokeType(1.5f));
    }
}

} // namespace hearGOD
