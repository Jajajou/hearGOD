#include "hearGOD/nuols_engine.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <numbers>

namespace hearGOD {

static constexpr float PI = std::numbers::pi_v<float>;

static float dbToLinear(float db) { return std::pow(10.0f, db / 20.0f); }

NUOLSEngine::NUOLSEngine(int partitionSize, int numPartitions, int sampleRate)
    : partitionSize_(partitionSize)
    , numPartitions_(numPartitions)
    , sampleRate_(sampleRate)
    , lfeDelaySamples_(static_cast<int>(std::round(172.0f * sampleRate / 48000.0f)))
{
    tempL_.resize(partitionSize_, 0.0f);
    tempR_.resize(partitionSize_, 0.0f);
    lfeDelayBuf_.assign(lfeDelaySamples_, 0.0f);

    zeroIn_.assign(partitionSize_, 0.0f);
    fifoOut_.assign(static_cast<size_t>(partitionSize_) * 2, 0.0f);
    fifoOutTemp_.assign(static_cast<size_t>(partitionSize_) * 2, 0.0f);
    for (size_t i = 0; i < fdls_.size(); ++i) {
        fifoIn_[i].assign(partitionSize_, 0.0f);
        fifoInPtrs_[i] = fifoIn_[i].data();
        chunkInPtrs_[i] = zeroIn_.data();
    }

    for (int i = 0; i < static_cast<int>(fdls_.size()); ++i) {
        fdls_[i].left  = std::make_unique<FDL>(partitionSize_, numPartitions_);
        fdls_[i].right = std::make_unique<FDL>(partitionSize_, numPartitions_);
    }

    setChannelMap(defaultAtmos916Layout());
    initLfeLpf();
}

void NUOLSEngine::setChannelMap(const ChannelMap& map) noexcept
{
    for (int i = 0; i < MAX_CHANNELS; ++i)
        channelMap_[i].store(static_cast<uint8_t>(map[i]), std::memory_order_relaxed);
}

ChannelMap NUOLSEngine::channelMap() const noexcept
{
    ChannelMap out;
    for (int i = 0; i < MAX_CHANNELS; ++i)
        out[i] = static_cast<Channel>(channelMap_[i].load(std::memory_order_relaxed));
    return out;
}

void NUOLSEngine::initLfeLpf()
{
    // 4th-order Butterworth LPF @ 125Hz / 48kHz
    // Bilinear transform, two cascaded biquads
    // Pole angles: (2k+1)*pi/(2*4), k=0,1 for upper two poles
    // Q values: 1/(2*cos(pole_angle)) → Q1=0.54120, Q2=1.30656
    float fc = 125.0f;
    float fs = static_cast<float>(sampleRate_);
    float w0 = 2.0f * PI * fc / fs;
    float cw = std::cos(w0);
    float sw = std::sin(w0);

    auto makeLp = [&](float Q) -> Biquad2 {
        float alpha = sw / (2.0f * Q);
        float a0inv = 1.0f / (1.0f + alpha);
        Biquad2 bq;
        bq.b0 = (1.0f - cw) / 2.0f * a0inv;
        bq.b1 = (1.0f - cw)         * a0inv;
        bq.b2 = (1.0f - cw) / 2.0f * a0inv;
        bq.a1 = -2.0f * cw          * a0inv;
        bq.a2 = (1.0f - alpha)      * a0inv;
        return bq;
    };

    lfeBq1_ = makeLp(0.54120f);
    lfeBq2_ = makeLp(1.30656f);
}

void NUOLSEngine::setLfeGainDb(float db)
{
    lfeGainLinear_.store(dbToLinear(db), std::memory_order_relaxed);
}

void NUOLSEngine::setMasterGainDb(float db)
{
    masterGainLinear_.store(dbToLinear(db), std::memory_order_relaxed);
}

void NUOLSEngine::resetBuffers() noexcept
{
    for (auto& buf : fifoIn_)
        std::fill(buf.begin(), buf.end(), 0.0f);
    std::fill(fifoOut_.begin(), fifoOut_.end(), 0.0f);
    fifoInCount_  = 0;
    fifoOutRead_  = 0;
    fifoOutCount_ = 0;
    fifoPrimed_   = false;
}

void NUOLSEngine::loadHRIR(Channel ch, const float* hrirL, const float* hrirR, int hrirLength)
{
    int idx = static_cast<int>(ch);
    if (idx < 0 || idx >= static_cast<int>(fdls_.size())) return;
    fdls_[idx].left->loadHRIR(hrirL, hrirLength);
    fdls_[idx].right->loadHRIR(hrirR, hrirLength);
}

bool NUOLSEngine::loadHRIRPending(Channel ch, const float* hrirL, const float* hrirR, int hrirLength)
{
    int idx = static_cast<int>(ch);
    if (idx < 0 || idx >= static_cast<int>(fdls_.size())) return false;
    auto& pair = fdls_[idx];
    if (!pair.left || !pair.right) return false;
    if (pair.left->isCrossfading() || pair.right->isCrossfading()) return false;
    bool okL = pair.left->loadHRIRPending(hrirL, hrirLength);
    bool okR = pair.right->loadHRIRPending(hrirR, hrirLength);
    return okL && okR;
}

bool NUOLSEngine::isCrossfading() const
{
    for (const auto& pair : fdls_) {
        if (pair.left && pair.left->isCrossfading()) return true;
        if (pair.right && pair.right->isCrossfading()) return true;
    }
    return false;
}

bool NUOLSEngine::isReady() const
{
    int fl = static_cast<int>(Channel::FL);
    int fr = static_cast<int>(Channel::FR);
    return fdls_[fl].left->isLoaded()  && fdls_[fl].right->isLoaded()
        && fdls_[fr].left->isLoaded()  && fdls_[fr].right->isLoaded();
}

void NUOLSEngine::process(const float* const* in, float* out, int numChannels)
{
    std::memset(out, 0, 2 * static_cast<size_t>(partitionSize_) * sizeof(float));

    const float lfeGain    = lfeGainLinear_.load(std::memory_order_relaxed);
    const float masterGain = masterGainLinear_.load(std::memory_order_relaxed);
    const int chLimit      = std::min(numChannels, static_cast<int>(fdls_.size()));

    for (int slot = 0; slot < chLimit; ++slot) {
        const float* chIn = (in && in[slot]) ? in[slot] : zeroIn_.data();
        Channel channel = static_cast<Channel>(channelMap_[slot].load(std::memory_order_relaxed));
        if (channel == Channel::INVALID) continue;

        if (channel == Channel::LFE) {
            for (int f = 0; f < partitionSize_; ++f) {
                // LPF then write into delay line; read delayed sample for output
                float filtered = lfeBq2_.tick(lfeBq1_.tick(chIn[f]));
                lfeDelayBuf_[lfeDelayWrite_] = filtered;
                lfeDelayWrite_ = (lfeDelayWrite_ + 1) % lfeDelaySamples_;
                float s = lfeDelayBuf_[lfeDelayWrite_] * lfeGain;
                out[2 * f]     += s;
                out[2 * f + 1] += s;
            }
            continue;
        }

        const int chIdx = static_cast<int>(channel);
        if (chIdx < 0 || chIdx >= static_cast<int>(fdls_.size())) continue;
        auto& pair = fdls_[chIdx];
        if (!pair.left->isLoaded()) continue;

        pair.left->process(chIn, tempL_.data());
        pair.right->process(chIn, tempR_.data());

        for (int f = 0; f < partitionSize_; ++f) {
            out[2 * f]     += tempL_[f];
            out[2 * f + 1] += tempR_[f];
        }
    }

    if (masterGain != 1.0f) {
        for (int i = 0; i < 2 * partitionSize_; ++i)
            out[i] *= masterGain;
    }
}

void NUOLSEngine::processFrames(const float* const* in, float* out, int numChannels, int numFrames)
{
    if (!out || numFrames <= 0) return;

    const int chLimit = std::min(std::max(numChannels, 0), static_cast<int>(fdls_.size()));

    // Zero-latency path when FIFO is unprimed and numFrames is a multiple of partitionSize_.
    if (!fifoPrimed_ && (numFrames % partitionSize_ == 0)) {
        for (int offset = 0; offset < numFrames; offset += partitionSize_) {
            for (int c = 0; c < chLimit; ++c)
                chunkInPtrs_[c] = (in && in[c]) ? (in[c] + offset) : zeroIn_.data();
            process(chunkInPtrs_.data(), out + 2 * offset, chLimit);
        }
        return;
    }

    // Prime 1-partition output buffer once so arbitrary block sizes never insert zero gaps.
    if (!fifoPrimed_) {
        std::fill(fifoOut_.begin(), fifoOut_.end(), 0.0f);
        fifoOutRead_  = 0;
        fifoOutCount_ = partitionSize_;
        fifoInCount_  = 0;
        fifoPrimed_   = true;
    }

    int inPos  = 0;
    int outPos = 0;

    while (inPos < numFrames || outPos < numFrames) {
        const int availOut = std::min(fifoOutCount_, numFrames - outPos);
        if (availOut > 0) {
            const int firstPart = std::min(availOut, partitionSize_ - fifoOutRead_);
            std::memcpy(out + 2 * outPos,
                        fifoOut_.data() + 2 * fifoOutRead_,
                        static_cast<size_t>(firstPart) * 2 * sizeof(float));
            const int secondPart = availOut - firstPart;
            if (secondPart > 0) {
                std::memcpy(out + 2 * (outPos + firstPart),
                            fifoOut_.data(),
                            static_cast<size_t>(secondPart) * 2 * sizeof(float));
            }
            fifoOutRead_   = (fifoOutRead_ + availOut) % partitionSize_;
            fifoOutCount_ -= availOut;
            outPos        += availOut;
        }

        const int remIn = numFrames - inPos;
        if (remIn > 0) {
            const int take = std::min(remIn, partitionSize_ - fifoInCount_);
            for (int c = 0; c < chLimit; ++c) {
                if (in && in[c]) {
                    std::memcpy(fifoIn_[c].data() + fifoInCount_,
                                in[c] + inPos,
                                static_cast<size_t>(take) * sizeof(float));
                } else {
                    std::memset(fifoIn_[c].data() + fifoInCount_,
                                0,
                                static_cast<size_t>(take) * sizeof(float));
                }
            }
            fifoInCount_ += take;
            inPos        += take;

            if (fifoInCount_ == partitionSize_) {
                process(fifoInPtrs_.data(), fifoOutTemp_.data(), chLimit);
                const int writePos  = (fifoOutRead_ + fifoOutCount_) % partitionSize_;
                const int firstPart = std::min(partitionSize_, partitionSize_ - writePos);
                std::memcpy(fifoOut_.data() + 2 * writePos,
                            fifoOutTemp_.data(),
                            static_cast<size_t>(firstPart) * 2 * sizeof(float));
                const int secondPart = partitionSize_ - firstPart;
                if (secondPart > 0) {
                    std::memcpy(fifoOut_.data(),
                                fifoOutTemp_.data() + 2 * firstPart,
                                static_cast<size_t>(secondPart) * 2 * sizeof(float));
                }
                fifoOutCount_ += partitionSize_;
                fifoInCount_   = 0;
            }
        }
    }
}

} // namespace hearGOD
