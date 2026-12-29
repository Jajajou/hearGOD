#include "hearGOD/biquad_chain.h"
#include "hearGOD/types.h"
#include <cstring>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace hearGOD {

static constexpr double PI = std::numbers::pi_v<double>;

BiquadCoeff makeBiquad(FilterType type, float freqHz, float gainDb,
                       float Q, float sampleRate)
{
    double A  = std::pow(10.0, static_cast<double>(gainDb) / 40.0);  // sqrt(10^(dB/20))
    double w0 = 2.0 * PI * static_cast<double>(freqHz) / static_cast<double>(sampleRate);
    double cw = std::cos(w0);
    double sw = std::sin(w0);
    double alpha = sw / (2.0 * static_cast<double>(Q));

    BiquadCoeff c{};

    switch (type) {
    case FilterType::PEAK: {
        double alphaA = alpha * A;
        double alphaOA = alpha / A;
        double a0inv = 1.0 / (1.0 + alphaOA);
        c.b0 = static_cast<float>((1.0 + alphaA)  * a0inv);
        c.b1 = static_cast<float>((-2.0 * cw)     * a0inv);
        c.b2 = static_cast<float>((1.0 - alphaA)  * a0inv);
        c.a1 = static_cast<float>((-2.0 * cw)     * a0inv);
        c.a2 = static_cast<float>((1.0 - alphaOA) * a0inv);
        break;
    }
    case FilterType::LOWSHELF: {
        // Use Q directly via alpha = sin(w0)/(2Q) to match Equalizer APO / AutoEQ
        double sqA = std::sqrt(A);
        double a0inv = 1.0 / ( (A+1.0) + (A-1.0)*cw + 2.0*sqA*alpha );
        c.b0 = static_cast<float>(A * ( (A+1.0) - (A-1.0)*cw + 2.0*sqA*alpha ) * a0inv);
        c.b1 = static_cast<float>(2.0*A * ( (A-1.0) - (A+1.0)*cw )             * a0inv);
        c.b2 = static_cast<float>(A * ( (A+1.0) - (A-1.0)*cw - 2.0*sqA*alpha ) * a0inv);
        c.a1 = static_cast<float>(-2.0 * ( (A-1.0) + (A+1.0)*cw )              * a0inv);
        c.a2 = static_cast<float>((      (A+1.0) + (A-1.0)*cw - 2.0*sqA*alpha ) * a0inv);
        break;
    }
    case FilterType::HIGHSHELF: {
        // Use Q directly via alpha = sin(w0)/(2Q) to match Equalizer APO / AutoEQ
        double sqA = std::sqrt(A);
        double a0inv = 1.0 / ( (A+1.0) - (A-1.0)*cw + 2.0*sqA*alpha );
        c.b0 = static_cast<float>(A * ( (A+1.0) + (A-1.0)*cw + 2.0*sqA*alpha ) * a0inv);
        c.b1 = static_cast<float>(-2.0*A * ( (A-1.0) + (A+1.0)*cw )            * a0inv);
        c.b2 = static_cast<float>(A * ( (A+1.0) + (A-1.0)*cw - 2.0*sqA*alpha ) * a0inv);
        c.a1 = static_cast<float>(2.0 * ( (A-1.0) - (A+1.0)*cw )               * a0inv);
        c.a2 = static_cast<float>((      (A+1.0) - (A-1.0)*cw - 2.0*sqA*alpha ) * a0inv);
        break;
    }
    case FilterType::LOWPASS: {
        double a0inv = 1.0 / (1.0 + alpha);
        c.b0 = static_cast<float>((1.0 - cw) / 2.0 * a0inv);
        c.b1 = static_cast<float>((1.0 - cw)       * a0inv);
        c.b2 = static_cast<float>((1.0 - cw) / 2.0 * a0inv);
        c.a1 = static_cast<float>(-2.0 * cw        * a0inv);
        c.a2 = static_cast<float>((1.0 - alpha)    * a0inv);
        break;
    }
    case FilterType::HIGHPASS: {
        double a0inv = 1.0 / (1.0 + alpha);
        c.b0 = static_cast<float>( (1.0 + cw) / 2.0 * a0inv);
        c.b1 = static_cast<float>(-(1.0 + cw)       * a0inv);
        c.b2 = static_cast<float>( (1.0 + cw) / 2.0 * a0inv);
        c.a1 = static_cast<float>(-2.0 * cw         * a0inv);
        c.a2 = static_cast<float>((1.0 - alpha)     * a0inv);
        break;
    }
    }

    return c;
}

void BiquadChain::setFilters(const std::vector<BiquadCoeff>& coeffs)
{
    coeffs_ = coeffs;
    rebuildSetup();
}

void BiquadChain::setPreamp(float db)
{
    preampLinear_ = std::pow(10.0f, db / 20.0f);
}

void BiquadChain::rebuildSetup()
{
    if (setup_) {
        vDSP_biquadm_DestroySetup(setup_);
        setup_ = nullptr;
    }
    if (coeffs_.empty()) return;

    int M = static_cast<int>(coeffs_.size());

    // vDSP_biquadm layout: M sections × N channels × 5 coeffs, section-major channel-minor.
    // [sec0_ch0×5, sec0_ch1×5, sec1_ch0×5, sec1_ch1×5, ...]
    vdspCoeffs_.resize(M * 2 * 5);
    for (int i = 0; i < M; ++i) {
        for (int ch = 0; ch < 2; ++ch) {
            int base = (i * 2 + ch) * 5;
            vdspCoeffs_[base + 0] = coeffs_[i].b0;
            vdspCoeffs_[base + 1] = coeffs_[i].b1;
            vdspCoeffs_[base + 2] = coeffs_[i].b2;
            vdspCoeffs_[base + 3] = coeffs_[i].a1;
            vdspCoeffs_[base + 4] = coeffs_[i].a2;
        }
    }

    setup_ = vDSP_biquadm_CreateSetup(vdspCoeffs_.data(), M, 2);
}

void BiquadChain::processStereoInterleaved(float* data, int numFrames)
{
    if (!data || numFrames <= 0) return;

    if (!setup_ || coeffs_.empty()) {
        if (preampLinear_ != 1.0f) {
            vDSP_vsmul(data, 1, &preampLinear_, data, 1, static_cast<vDSP_Length>(numFrames) * 2);
        }
        return;
    }

    // Stack buffers — no heap in RT path. Chunk by MAX_BUFFER_FRAMES so large blocks never overflow.
    float L[MAX_BUFFER_FRAMES], R[MAX_BUFFER_FRAMES];
    const float* in[2]  = { L, R };
    float*       out[2] = { L, R };

    for (int offset = 0; offset < numFrames; offset += MAX_BUFFER_FRAMES) {
        const int chunk = std::min(numFrames - offset, MAX_BUFFER_FRAMES);
        float* slice = data + 2 * offset;

        for (int i = 0; i < chunk; ++i) {
            L[i] = slice[2 * i];
            R[i] = slice[2 * i + 1];
        }

        vDSP_biquadm(setup_, in, 1, out, 1, chunk);

        if (preampLinear_ != 1.0f) {
            vDSP_vsmul(L, 1, &preampLinear_, L, 1, chunk);
            vDSP_vsmul(R, 1, &preampLinear_, R, 1, chunk);
        }

        for (int i = 0; i < chunk; ++i) {
            slice[2 * i]     = L[i];
            slice[2 * i + 1] = R[i];
        }
    }
}

BiquadChain::~BiquadChain()
{
    if (setup_) vDSP_biquadm_DestroySetup(setup_);
}

} // namespace hearGOD
