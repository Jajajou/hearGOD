#include "MultiChannelMeter.h"
#include <cmath>
#include <algorithm>

namespace hearGOD {

static constexpr uint32_t kBg       = 0xFF1A1D26;
static constexpr uint32_t kBorder   = 0xFF272B38;
static constexpr uint32_t kMuted    = 0xFF8A94A6;
static constexpr uint32_t kGreen    = 0xFF22C55E;
static constexpr uint32_t kAmber    = 0xFFF59E0B;
static constexpr uint32_t kRed      = 0xFFEF4444;
static constexpr uint32_t kLFE      = 0xFF8B5CF6;

MultiChannelMeter::MultiChannelMeter()
    : sectionFont_(juce::FontOptions{}.withHeight(11.5f).withStyle("Bold"))
    , meterFont_(juce::FontOptions{}.withHeight(11.5f))
{
    setOpaque(true);
}

void MultiChannelMeter::setActiveChannels(int n)
{
    const int clamped = std::clamp(n, 1, MAX_CHANNELS);
    if (clamped != numChannels_) {
        numChannels_ = clamped;
        staticBgDirty_ = true;
        repaint();
    }
}

void MultiChannelMeter::setChannelLayout(const ChannelMap& map, int n)
{
    channelMap_ = map;
    numChannels_ = std::clamp(n, 1, MAX_CHANNELS);
    staticBgDirty_ = true;
    repaint();
}

void MultiChannelMeter::setCompactStereoOnly(bool compact)
{
    if (compactStereoOnly_ != compact) {
        compactStereoOnly_ = compact;
        staticBgDirty_ = true;
        repaint();
    }
}

void MultiChannelMeter::setInputPeak(int ch, float linear)
{
    if (ch >= 0 && ch < MAX_CHANNELS)
        inputs_[static_cast<size_t>(ch)].peak.store(linear, std::memory_order_relaxed);
}

void MultiChannelMeter::setBinauralPeak(float l, float r)
{
    binauralL_.peak.store(l, std::memory_order_relaxed);
    binauralR_.peak.store(r, std::memory_order_relaxed);
}

void MultiChannelMeter::resized()
{
    staticBgDirty_ = true;
}

void MultiChannelMeter::tick()
{
    bool changed = false;
    if (!compactStereoOnly_) {
        for (int i = 0; i < numChannels_; ++i) {
            const auto idx = static_cast<size_t>(i);
            const float incoming = inputs_[idx].peak.load(std::memory_order_relaxed);
            changed |= updateMeterChannel(inputs_[idx].state, incoming,
                                          kDecayPerFrame, kHoldFrames);
        }
    }
    changed |= updateMeterChannel(binauralL_.state,
                                  binauralL_.peak.load(std::memory_order_relaxed),
                                  kDecayPerFrame, kHoldFrames);
    changed |= updateMeterChannel(binauralR_.state,
                                  binauralR_.peak.load(std::memory_order_relaxed),
                                  kDecayPerFrame, kHoldFrames);
    if (changed)
        repaint();
}

float MultiChannelMeter::linearToNorm(float linear) const noexcept
{
    if (linear <= 0.0f) return 0.0f;
    constexpr float kMinDb = -60.0f;
    const float db = 20.0f * std::log10(linear);
    return std::clamp((db - kMinDb) / -kMinDb, 0.0f, 1.0f);
}

juce::String MultiChannelMeter::dbText(float linear) const
{
    if (linear <= kMeterNoiseFloor) return "-inf";
    const float db = 20.0f * std::log10(linear);
    return juce::String(db, 1);
}

void MultiChannelMeter::rebuildGradientImages(int innerW, float scale)
{
    const int pxW = std::max(1, static_cast<int>(std::ceil(static_cast<float>(innerW) * scale)));
    inputGradImg_    = juce::Image(juce::Image::RGB, pxW, 1, false);
    binauralGradImg_ = juce::Image(juce::Image::RGB, pxW, 1, false);

    {
        juce::Graphics g(inputGradImg_);
        juce::ColourGradient grad(
            juce::Colour(kGreen), 0.0f, 0.0f,
            juce::Colour(kAmber), static_cast<float>(pxW), 0.0f, false);
        grad.addColour(0.75, juce::Colour(kAmber));
        g.setGradientFill(grad);
        g.fillRect(0, 0, pxW, 1);
    }
    {
        juce::Graphics g(binauralGradImg_);
        juce::ColourGradient grad(
            juce::Colour(kGreen), 0.0f, 0.0f,
            juce::Colour(kRed),   static_cast<float>(pxW), 0.0f, false);
        grad.addColour(0.75, juce::Colour(kRed));
        g.setGradientFill(grad);
        g.fillRect(0, 0, pxW, 1);
    }

    gradW_     = innerW;
    gradScale_ = scale;
}

void MultiChannelMeter::rebuildInfImage(float scale)
{
    const int pxW = std::max(1, static_cast<int>(std::ceil(kDbW * scale)));
    const int pxH = std::max(1, static_cast<int>(std::ceil(kBarH * scale)));
    infImg_ = juce::Image(juce::Image::RGB, pxW, pxH, false);
    {
        juce::Graphics g(infImg_);
        g.addTransform(juce::AffineTransform::scale(scale));
        g.fillAll(juce::Colour(kBg));
        g.setColour(juce::Colour(kMuted));
        g.setFont(meterFont_);
        g.drawText("-inf", 0, 0, static_cast<int>(kDbW), static_cast<int>(kBarH),
                   juce::Justification::centredLeft, false);
    }

    if (std::abs(dbCacheScale_ - scale) > 1e-4f) {
        for (auto& c : inputDbCache_) c.text.clear();
        binLDbCache_.text.clear();
        binRDbCache_.text.clear();
        dbCacheScale_ = scale;
    }
}

void MultiChannelMeter::rebuildStaticCache(int w, int h, float scale)
{
    const int pxW = std::max(1, static_cast<int>(std::ceil(static_cast<float>(w) * scale)));
    const int pxH = std::max(1, static_cast<int>(std::ceil(static_cast<float>(h) * scale)));
    staticBg_ = juce::Image(juce::Image::RGB, pxW, pxH, false);

    juce::Graphics g(staticBg_);
    g.addTransform(juce::AffineTransform::scale(scale));
    g.fillAll(juce::Colour(kBg));

    const float W    = static_cast<float>(w);
    const float barX = kTagW + 4.0f;
    const float barW = std::max(0.0f, W - barX - kDbW - 6.0f);

    auto drawSection = [&](const char* title, float& yPos) {
        g.setColour(juce::Colour(kMuted));
        g.setFont(sectionFont_);
        g.drawText(title, 0, static_cast<int>(yPos), w, 15,
                   juce::Justification::centredLeft, false);
        yPos += 17.0f;
    };

    auto drawBarFrame = [&](float yPos) {
        if (barW <= 0.0f) return;
        g.setColour(juce::Colour(0xFF101218));
        g.fillRect(barX, yPos, barW, kBarH);
        g.setColour(juce::Colour(kBorder));
        g.drawRect(barX, yPos, barW, kBarH, 1.0f);
    };

    float y = 2.0f;

    if (!compactStereoOnly_) {
        drawSection("INPUT CHANNELS", y);
        g.setFont(meterFont_);

        for (int i = 0; i < numChannels_; ++i) {
            const auto idx = static_cast<size_t>(i);
            const Channel ch = channelMap_[idx];
            const auto& info = speakerInfo(ch);
            const char* tag = (ch == Channel::INVALID) ? "?" : info.tag;

            g.setColour(info.isLFE ? juce::Colour(kLFE) : juce::Colour(kMuted));
            g.drawText(tag, 0, static_cast<int>(y),
                       static_cast<int>(kTagW), static_cast<int>(kBarH),
                       juce::Justification::centredRight, false);
            drawBarFrame(y);
            y += kBarH + kGap;
        }
        y += kSectionGap;
    }

    drawSection("HEADPHONE OUTPUT", y);
    g.setFont(meterFont_);

    for (const char* label : { "L", "R" }) {
        g.setColour(juce::Colour(kMuted));
        g.drawText(label, 0, static_cast<int>(y),
                   static_cast<int>(kTagW), static_cast<int>(kBarH),
                   juce::Justification::centredRight, false);
        drawBarFrame(y);
        y += kBarH + kGap;
    }

    const int innerW = std::max(0, static_cast<int>(barW) - 2);
    if (gradW_ != innerW || std::abs(gradScale_ - scale) > 1e-4f || inputGradImg_.isNull())
        rebuildGradientImages(innerW, scale);
    if (infImg_.isNull() || std::abs(dbCacheScale_ - scale) > 1e-4f)
        rebuildInfImage(scale);

    staticBgW_     = w;
    staticBgH_     = h;
    staticBgScale_ = scale;
    staticBgDirty_ = false;
}

void MultiChannelMeter::drawDynamicRow(juce::Graphics& g, float y,
                                       int barX, int barW,
                                       const Chan& ch, DbLabelCache& cache,
                                       bool isBinaural, float scale)
{
    const int innerX = barX + 1;
    const int innerY = static_cast<int>(y) + 1;
    const int innerW = barW - 2;
    const int innerH = static_cast<int>(kBarH) - 2;

    if (innerW > 0 && innerH > 0) {
        const float fillNorm = linearToNorm(ch.state.display);
        if (fillNorm > 0.0f) {
            const auto& gradImg = isBinaural ? binauralGradImg_ : inputGradImg_;
            const int fillW = std::clamp(
                static_cast<int>(std::round(fillNorm * static_cast<float>(innerW))),
                1, innerW);
            const int srcW = std::clamp(
                static_cast<int>(std::round(fillNorm * static_cast<float>(gradImg.getWidth()))),
                1, gradImg.getWidth());
            g.setOpacity(1.0f);
            g.drawImage(gradImg, innerX, innerY, fillW, innerH,
                        0, 0, srcW, 1);
        }

        if (ch.state.hold > 0.001f) {
            const float holdX = static_cast<float>(innerX) +
                                linearToNorm(ch.state.hold) * static_cast<float>(innerW);
            g.setColour(juce::Colours::white.withAlpha(0.75f));
            g.fillRect(holdX, static_cast<float>(innerY), 1.5f, static_cast<float>(innerH));
        }
    }

    const int dbX = barX + barW + 4;
    const int dbW = static_cast<int>(kDbW);
    const int dbH = static_cast<int>(kBarH);

    if (ch.state.display <= kMeterNoiseFloor) {
        g.setOpacity(1.0f);
        g.drawImage(infImg_, dbX, static_cast<int>(y), dbW, dbH,
                    0, 0, infImg_.getWidth(), infImg_.getHeight());
        return;
    }

    const juce::String text = dbText(ch.state.display);
    if (cache.img.isNull() || cache.text != text) {
        const int pxW = std::max(1, static_cast<int>(std::ceil(kDbW * scale)));
        const int pxH = std::max(1, static_cast<int>(std::ceil(kBarH * scale)));
        if (cache.img.isNull() || cache.img.getWidth() != pxW || cache.img.getHeight() != pxH)
            cache.img = juce::Image(juce::Image::RGB, pxW, pxH, false);

        juce::Graphics cg(cache.img);
        cg.addTransform(juce::AffineTransform::scale(scale));
        cg.fillAll(juce::Colour(kBg));
        cg.setColour(juce::Colour(kMuted));
        cg.setFont(meterFont_);
        cg.drawText(text, 0, 0, dbW, dbH, juce::Justification::centredLeft, false);
        cache.text = text;
    }

    g.setOpacity(1.0f);
    g.drawImage(cache.img, dbX, static_cast<int>(y), dbW, dbH,
                0, 0, cache.img.getWidth(), cache.img.getHeight());
}

void MultiChannelMeter::paint(juce::Graphics& g)
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;

    const float scale = std::max(1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (staticBgDirty_ || staticBg_.isNull() ||
        staticBgW_ != w || staticBgH_ != h || std::abs(staticBgScale_ - scale) > 1e-4f)
    {
        rebuildStaticCache(w, h, scale);
    }

    g.setOpacity(1.0f);
    g.drawImage(staticBg_, 0, 0, w, h,
                0, 0, staticBg_.getWidth(), staticBg_.getHeight());

    const int barX = static_cast<int>(kTagW + 4.0f);
    const int barW = std::max(0, w - barX - static_cast<int>(kDbW) - 6);

    float y = 2.0f + 17.0f;
    if (!compactStereoOnly_) {
        for (int i = 0; i < numChannels_; ++i) {
            const auto idx = static_cast<size_t>(i);
            drawDynamicRow(g, y, barX, barW, inputs_[idx], inputDbCache_[idx], false, scale);
            y += kBarH + kGap;
        }
        y += kSectionGap + 17.0f;
    }

    drawDynamicRow(g, y, barX, barW, binauralL_, binLDbCache_, true, scale);
    y += kBarH + kGap;
    drawDynamicRow(g, y, barX, barW, binauralR_, binRDbCache_, true, scale);
}

} // namespace hearGOD
