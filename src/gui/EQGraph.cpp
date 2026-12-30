#include "EQGraph.h"
#include "hearGOD/autoeq_optimizer.h"
#include <cmath>
#include <algorithm>
#include <Accelerate/Accelerate.h>

namespace hearGOD {

EQGraph::EQGraph()
    : labelFont_(juce::FontOptions{}.withHeight(11.5f))
    , emptyFont_(juce::FontOptions{}.withHeight(13.5f))
{
    setOpaque(true);
    initFFT();
}

void EQGraph::initFFT()
{
    fftSetup_ = vDSP_create_fftsetup(kFFTOrder, FFT_RADIX2);
    fftSplit_.realp = fftReal_.data();
    fftSplit_.imagp = fftImag_.data();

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
    const int writePos  = waveWrite_.load(std::memory_order_acquire);
    const int startIdx  = (writePos + kWaveRingSize - kFFTSize) & (kWaveRingSize - 1);
    const int firstPart = std::min(kFFTSize, kWaveRingSize - startIdx);
    std::copy_n(waveRing_.data() + startIdx, firstPart, fftBuf_.data());
    if (firstPart < kFFTSize)
        std::copy_n(waveRing_.data(), kFFTSize - firstPart, fftBuf_.data() + firstPart);

    vDSP_vmul(fftBuf_.data(), 1, fftWindow_.data(), 1, fftBuf_.data(), 1, kFFTSize);

    vDSP_ctoz(reinterpret_cast<DSPComplex*>(fftBuf_.data()),
              2, &fftSplit_, 1, kSpecBins);

    vDSP_fft_zrip(fftSetup_, &fftSplit_, 1, kFFTOrder, FFT_FORWARD);

    vDSP_zvmags(&fftSplit_, 1, specMagSq_.data(), 1, kSpecBins);

    float invRefSq = 1.0f / (static_cast<float>(kFFTSize) * static_cast<float>(kFFTSize));
    vDSP_vsmul(specMagSq_.data(), 1, &invRefSq, specMagSq_.data(), 1, kSpecBins);

    float minPower = 1e-18f;
    vDSP_vthr(specMagSq_.data(), 1, &minPower, specMagSq_.data(), 1, kSpecBins);

    float one = 1.0f;
    vDSP_vdbcon(specMagSq_.data(), 1, &one, specDbTmp_.data(), 1, kSpecBins, 0);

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

void EQGraph::setBandNorm(bool useBandAvg)
{
    if (useBandNorm_ != useBandAvg) {
        useBandNorm_      = useBandAvg;
        staticCacheDirty_ = true;
        repaint();
    }
}

void EQGraph::setNormFreq(float hz)
{
    if (useBandNorm_ || std::abs(normFreq_ - hz) > 1e-3f) {
        useBandNorm_      = false;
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

void EQGraph::ensureLuts(int width)
{
    if (width <= 0) return;

    if (lutWidth_ != width) {
        freqLut_        = buildFreqLut(width);
        lutWidth_       = width;
        specBinLut_     = buildSpecBinLut(freqLut_, eqSampleRate_, kSpecBins);
        specFracBinLut_ = buildSpecFracBinLut(freqLut_, eqSampleRate_, kSpecBins);
        lutSampleRate_  = eqSampleRate_;
    } else if (std::abs(lutSampleRate_ - eqSampleRate_) > 1e-1f) {
        specBinLut_     = buildSpecBinLut(freqLut_, eqSampleRate_, kSpecBins);
        specFracBinLut_ = buildSpecFracBinLut(freqLut_, eqSampleRate_, kSpecBins);
        lutSampleRate_  = eqSampleRate_;
    }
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

float EQGraph::yForDb(float db, float height, float dbRange) const noexcept
{
    return height * 0.5f - (db / dbRange) * (height * 0.5f);
}

std::vector<std::pair<float, float>> EQGraph::normalizedCopy(
    const std::vector<std::pair<float, float>>& pts, float extraOffsetDb) const
{
    if (pts.empty()) return {};
    const float ref = useBandNorm_
        ? computeBandMeanDb(pts, 300.0f, 3000.0f)
        : interpolateLogFreq(pts, normFreq_);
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

    const auto rawNorm    = normalizedCopy(rawFRRaw_, rawFROffset_);
    const auto targetNorm = normalizedCopy(targetRaw_);
    const auto resultNorm = (!rawNorm.empty() && hasPreset_ && !eqMag_.empty())
        ? buildAlignedResultCurve(rawNorm, freqLut_, eqMag_, useBandNorm_, normFreq_)
        : std::vector<std::pair<float, float>>{};

    // Choose symmetric dB span that fits all visible curves without clipping the top/bottom.
    float maxAbsDb = 15.0f;
    for (const auto& p : rawNorm)
        if (p.first >= 20.0f && p.first <= 20000.0f)
            maxAbsDb = std::max(maxAbsDb, std::abs(p.second));
    for (const auto& p : targetNorm)
        if (p.first >= 20.0f && p.first <= 20000.0f)
            maxAbsDb = std::max(maxAbsDb, std::abs(p.second));
    for (const auto& p : resultNorm)
        maxAbsDb = std::max(maxAbsDb, std::abs(p.second));
    if (rawNorm.empty()) {
        for (float v : eqMag_)
            maxAbsDb = std::max(maxAbsDb, std::abs(v));
    }

    const float kDbRange = (maxAbsDb <= 18.0f) ? 20.0f : (maxAbsDb <= 24.0f ? 26.0f : 32.0f);
    const float stepDb   = (kDbRange > 22.0f) ? 10.0f : 10.0f;

    g.fillAll(juce::Colour(kBg));

    // dB grid
    g.setColour(juce::Colour(kGrid));
    for (float db = -20.0f; db <= 20.0f; db += stepDb) {
        if (std::abs(db) < 0.1f || std::abs(db) >= kDbRange) continue;
        g.drawHorizontalLine(static_cast<int>(yForDb(db, H, kDbRange)), 0.0f, W);
    }
    for (float freq : { 20.0f, 50.0f, 100.0f, 200.0f, 500.0f,
                        1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f }) {
        const float t = std::log(freq / 20.0f) / std::log(1000.0f);
        g.drawVerticalLine(static_cast<int>(t * W), 0.0f, H);
    }

    // 0 dB line
    g.setColour(juce::Colour(kZeroDb));
    g.drawHorizontalLine(static_cast<int>(yForDb(0.0f, H, kDbRange)), 0.0f, W);

    // Freq labels
    g.setColour(juce::Colour(kText));
    g.setFont(labelFont_);
    for (auto [freq, label] : std::initializer_list<std::pair<float, const char*>>{
            {50.0f, "50"}, {100.0f, "100 Hz"}, {200.0f, "200"},
            {500.0f, "500"}, {1000.0f, "1 kHz"}, {5000.0f, "5k"}, {10000.0f, "10 kHz"}}) {
        const float t = std::log(freq / 20.0f) / std::log(1000.0f);
        g.drawText(label, static_cast<int>(t * W - 22), static_cast<int>(H - 18), 44, 15,
                   juce::Justification::centred);
    }

    // dB labels (right margin)
    for (float db : { -20.0f, -10.0f, 0.0f, 10.0f, 20.0f }) {
        if (std::abs(db) >= kDbRange) continue;
        const float y = yForDb(db, H, kDbRange);
        g.drawText((db > 0.0f ? "+" : "") + juce::String(static_cast<int>(db)) + " dB",
                   static_cast<int>(W - 52), static_cast<int>(y - 8), 44, 16,
                   juce::Justification::centredRight);
    }

    // Norm reference marker
    if (useBandNorm_) {
        const float xLo = (std::log(300.0f / 20.0f) / std::log(1000.0f)) * W;
        const float xHi = (std::log(3000.0f / 20.0f) / std::log(1000.0f)) * W;
        g.setColour(juce::Colour(kText).withAlpha(0.05f));
        g.fillRect(xLo, 0.0f, xHi - xLo, H);
    } else {
        const float t  = std::log(normFreq_ / 20.0f) / std::log(1000.0f);
        const float nx = t * W;
        g.setColour(juce::Colour(kText).withAlpha(0.3f));
        g.drawVerticalLine(static_cast<int>(nx), 0.0f, H);
    }

    // Target curve
    if (!targetNorm.empty()) {
        g.setColour(juce::Colour(kTarget).withAlpha(0.65f));
        g.strokePath(buildCurvePath(targetNorm, w, H, kDbRange), juce::PathStrokeType(1.8f));
    }

    // Raw FR + Result
    if (!rawNorm.empty()) {
        g.setColour(juce::Colour(kRawFR).withAlpha(0.85f));
        g.strokePath(buildCurvePath(rawNorm, w, H, kDbRange), juce::PathStrokeType(1.8f));

        if (!resultNorm.empty()) {
            juce::Path result;
            const size_t cols = std::min(resultNorm.size(), static_cast<size_t>(w));
            for (size_t x = 0; x < cols; ++x) {
                const float y = yForDb(resultNorm[x].second, H, kDbRange);
                if (x == 0) result.startNewSubPath(0.0f, y);
                else        result.lineTo(static_cast<float>(x), y);
            }
            juce::Path fill = result;
            fill.lineTo(W, yForDb(0.0f, H, kDbRange));
            fill.lineTo(0.0f, yForDb(0.0f, H, kDbRange));
            fill.closeSubPath();
            g.setColour(juce::Colour(kResult).withAlpha(0.14f));
            g.fillPath(fill);
            g.setColour(juce::Colour(kResult).withAlpha(0.95f));
            g.strokePath(result, juce::PathStrokeType(2.2f));
        }
    } else if (hasPreset_ && !eqMag_.empty()) {
        juce::Path curve;
        const int cols = std::min(static_cast<int>(eqMag_.size()), w);
        if (cols > 0) {
            curve.startNewSubPath(0.0f, yForDb(eqMag_[0], H, kDbRange));
            for (int x = 1; x < cols; ++x)
                curve.lineTo(static_cast<float>(x), yForDb(eqMag_[static_cast<size_t>(x)], H, kDbRange));
        }
        juce::Path fill = curve;
        fill.lineTo(W, yForDb(0.0f, H, kDbRange));
        fill.lineTo(0.0f, yForDb(0.0f, H, kDbRange));
        fill.closeSubPath();
        g.setColour(juce::Colour(kAccent).withAlpha(0.18f));
        g.fillPath(fill);
        g.setColour(juce::Colour(kAccent));
        g.strokePath(curve, juce::PathStrokeType(2.0f));
    } else {
        g.setColour(juce::Colour(kText));
        g.setFont(emptyFont_);
        g.drawText(juce::String::fromUTF8("No EQ loaded \xE2\x80\x94 select a profile or load Raw FR + Target"),
                   juce::Rectangle<float>(W, H).reduced(12.0f),
                   juce::Justification::centred);
    }

    // Legend
    {
        int lx = 10, ly = 8;
        const int sw = 14, gap = 10, th = 15, tw = 78;
        auto drawItem = [&](uint32_t col, float alpha, const juce::String& label) {
            g.setColour(juce::Colour(col).withAlpha(alpha));
            g.fillRect(static_cast<float>(lx), static_cast<float>(ly + 6),
                       static_cast<float>(sw), 2.5f);
            g.setColour(juce::Colour(kText));
            g.setFont(labelFont_);
            g.drawText(label, lx + sw + 5, ly, tw, th, juce::Justification::centredLeft);
            lx += sw + 5 + tw + gap;
        };

        if (!rawFRRaw_.empty()) {
            juce::String rawLabel = "Raw FR";
            if (std::abs(rawFROffset_) > 0.05f)
                rawLabel += " (" + juce::String(rawFROffset_, 1) + ")";
            drawItem(kRawFR, 0.85f, rawLabel);
            if (hasPreset_) drawItem(kResult, 0.95f, "Raw + EQ");
        } else if (hasPreset_) {
            drawItem(kAccent, 1.0f, "EQ filter");
        }
        if (!targetRaw_.empty()) drawItem(kTarget, 0.65f, "Target");

        g.setColour(juce::Colour(kText).withAlpha(0.7f));
        g.setFont(labelFont_);
        juce::String normStr = useBandNorm_
            ? "Align: 300-3k | Spec: -90..0 dBFS"
            : ("Align: " + (normFreq_ >= 1000.0f
                    ? (juce::String(normFreq_ / 1000.0f, 0) + " kHz")
                    : (juce::String(static_cast<int>(normFreq_)) + " Hz"))
               + " | Spec: -90..0 dBFS");
        g.drawText(normStr, static_cast<int>(W - 230), ly, 220, th,
                   juce::Justification::centredRight);
    }

    staticCacheW_     = w;
    staticCacheH_     = h;
    staticCacheScale_ = scale;
    staticCacheDirty_ = false;
}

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

    // Dynamic spectrum analyzer overlay — fractional bin interpolation (zero pow/log, zero sub-200 Hz staircase).
    if (specWasActive_ && w > 1 && static_cast<int>(specFracBinLut_.size()) >= w)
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
            const float fBin = specFracBinLut_[static_cast<size_t>(px)];
            if (fBin < 0.0f) break;

            const float db = std::clamp(
                sampleSpectrumDb(specSmooth_.data(), kSpecBins, fBin, kSpecFloor),
                kSpecFloor, kSpecCeil);
            const float py = H * (1.0f - (db - kSpecFloor) * kInvRange);
            spec.lineTo(static_cast<float>(px), py);
            lastPx = px;
        }
        spec.lineTo(static_cast<float>(lastPx), H);
        spec.closeSubPath();

        g.setColour(juce::Colour(kSpectrum).withAlpha(0.16f));
        g.fillPath(spec);
        g.setColour(juce::Colour(kSpectrum).withAlpha(0.70f));
        g.strokePath(spec, juce::PathStrokeType(1.6f));
    }
}

} // namespace hearGOD
