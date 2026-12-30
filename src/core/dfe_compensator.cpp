#include "hearGOD/dfe_compensator.h"
#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <iostream>
#include <numbers>
#include <numeric>

namespace hearGOD {

static constexpr float PI = std::numbers::pi_v<float>;

bool defaultDfeEnabledForSofa(std::string_view pathOrFilename) noexcept
{
    const size_t slash = pathOrFilename.find_last_of("/\\");
    const std::string_view name = (slash == std::string_view::npos)
        ? pathOrFilename : pathOrFilename.substr(slash + 1);

    auto containsCI = [](std::string_view hay, std::string_view needle) noexcept {
        if (needle.empty() || hay.size() < needle.size()) return false;
        for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
            bool match = true;
            for (size_t j = 0; j < needle.size(); ++j) {
                if (std::tolower(static_cast<unsigned char>(hay[i + j])) !=
                    std::tolower(static_cast<unsigned char>(needle[j]))) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
        return false;
    };

    if (containsCI(name, "dtf_") || containsCI(name, "sadie") || name.rfind("D1_", 0) == 0 ||
        containsCI(name, "_d1_"))
        return false;

    return true;
}

// ---- vDSP RAII helpers ---------------------------------------------------

struct FFTSetupGuard {
    vDSP_DFT_Setup setup;
    explicit FFTSetupGuard(int n)
        : setup(vDSP_DFT_zop_CreateSetup(nullptr, n, vDSP_DFT_FORWARD))
    {
        if (!setup) throw std::runtime_error("vDSP_DFT_zop_CreateSetup failed");
    }
    ~FFTSetupGuard() { vDSP_DFT_DestroySetup(setup); }
};

struct IFFTSetupGuard {
    vDSP_DFT_Setup setup;
    explicit IFFTSetupGuard(int n)
        : setup(vDSP_DFT_zop_CreateSetup(nullptr, n, vDSP_DFT_INVERSE))
    {
        if (!setup) throw std::runtime_error("vDSP_DFT_zop_CreateSetup failed");
    }
    ~IFFTSetupGuard() { vDSP_DFT_DestroySetup(setup); }
};

// Forward DFT: real input → complex output (interleaved re,im pairs)
static void dft(vDSP_DFT_Setup setup, const std::vector<float>& x,
                std::vector<float>& re, std::vector<float>& im, int n)
{
    re.assign(n, 0.0f);
    im.assign(n, 0.0f);
    // zero-pad input into re[]
    int len = std::min((int)x.size(), n);
    std::copy(x.begin(), x.begin() + len, re.begin());
    vDSP_DFT_Execute(setup, re.data(), im.data(), re.data(), im.data());
}

// Inverse DFT + scale by 1/n
static void idft(vDSP_DFT_Setup setup, const std::vector<float>& re,
                 const std::vector<float>& im,
                 std::vector<float>& outRe, std::vector<float>& outIm, int n)
{
    outRe = re; outIm = im;
    vDSP_DFT_Execute(setup, outRe.data(), outIm.data(), outRe.data(), outIm.data());
    float scale = 1.0f / n;
    vDSP_vsmul(outRe.data(), 1, &scale, outRe.data(), 1, n);
    vDSP_vsmul(outIm.data(), 1, &scale, outIm.data(), 1, n);
}

// ---- DFECompensator::compute ---------------------------------------------

void DFECompensator::compute(const std::vector<std::vector<float>>& hrirs,
                              int irLength, int fftSize, int sampleRate)
{
    invFilter_.clear();
    ready_ = false;
    if (hrirs.empty() || irLength <= 0) return;

    const int sr = (sampleRate > 1000) ? sampleRate : 48000;

    // For long BRIRs, estimate the diffuse-field spectrum from the early/direct window (~25 ms)
    // so late room reverb high-frequency absorption is not inverted.
    const int windowLen = (irLength > 1024)
        ? std::min(irLength, std::max(512, sr / 40))
        : irLength;

    if (fftSize <= 0) {
        fftSize = 1024;
        while (fftSize < 2 * windowLen) fftSize <<= 1;
    }

    FFTSetupGuard fwdSetup(fftSize);

    // Accumulate diffuse-field RMS power spectrum across all IRs
    std::vector<double> avgPow(fftSize, 0.0);
    int count = 0;

    std::vector<float> re, im;
    for (const auto& hrir : hrirs) {
        const int copyLen = std::min(static_cast<int>(hrir.size()), windowLen);
        std::vector<float> windowed(hrir.begin(), hrir.begin() + copyLen);
        dft(fwdSetup.setup, windowed, re, im, fftSize);
        for (int k = 0; k < fftSize; ++k)
            avgPow[k] += static_cast<double>(re[k]) * re[k]
                       + static_cast<double>(im[k]) * im[k];
        ++count;
    }
    if (count == 0) return;

    const int halfBins = fftSize / 2;
    std::vector<float> rmsMag(halfBins + 1, 0.0f);
    for (int k = 0; k <= halfBins; ++k)
        rmsMag[k] = static_cast<float>(std::sqrt(avgPow[k] / static_cast<double>(count)));

    // Smooth magnitude spectrum on log-frequency axis (1/4 octave above 500 Hz)
    std::vector<float> smoothMag = rmsMag;
    for (int k = 1; k <= halfBins; ++k) {
        const float fk = static_cast<float>(k) * static_cast<float>(sr) / static_cast<float>(fftSize);
        const float sigmaOct = (fk > 500.0f) ? 0.22f : 0.12f;
        const float invTwoSigSq = 0.5f / (sigmaOct * sigmaOct);
        const float logFk = std::log2(fk);
        double wSum = 0.0, vSum = 0.0;
        for (int j = 1; j <= halfBins; ++j) {
            const float fj = static_cast<float>(j) * static_cast<float>(sr) / static_cast<float>(fftSize);
            const float d = std::log2(fj) - logFk;
            if (std::abs(d) > 3.0f * sigmaOct) continue;
            const double w = std::exp(-static_cast<double>(d * d * invTwoSigSq));
            wSum += w;
            vSum += w * static_cast<double>(rmsMag[j]);
        }
        if (wSum > 0.0)
            smoothMag[k] = static_cast<float>(vSum / wSum);
    }

    // Reference to 300-1200 Hz midrange and check for pinna/ear-canal resonance (2.5-6 kHz)
    auto bandMeanDb = [&](float fLo, float fHi) -> float {
        double sum = 0.0;
        int cnt = 0;
        for (int k = 1; k <= halfBins; ++k) {
            const float fk = static_cast<float>(k) * static_cast<float>(sr) / static_cast<float>(fftSize);
            if (fk >= fLo && fk <= fHi) {
                sum += 20.0 * std::log10(std::max(static_cast<double>(smoothMag[k]), 1e-6));
                ++cnt;
            }
        }
        return (cnt > 0) ? static_cast<float>(sum / cnt) : 0.0f;
    };

    const float midDb = bandMeanDb(300.0f, 1200.0f);

    // Build regularized target-magnitude spectrum (before inversion) so minimumPhaseFromMagnitude
    // produces a bounded, smooth inverse filter without high-frequency notch spikes.
    const float midLin = std::pow(10.0f, midDb / 20.0f);
    std::vector<float> regMagSpec(fftSize, midLin);
    for (int k = 0; k <= halfBins; ++k) {
        const float fk = static_cast<float>(k) * static_cast<float>(sr) / static_cast<float>(fftSize);
        const float relDb = 20.0f * std::log10(std::max(smoothMag[k] / std::max(midLin, 1e-6f), 1e-4f));

        // Desired inverse gain = -relDb, clamped to prevent LF/HF notch explosion
        float maxBoostDb = 4.5f;
        if (fk < 250.0f) {
            maxBoostDb = 2.5f;
        } else if (fk > 7500.0f) {
            const float t = std::clamp((fk - 7500.0f) / 2500.0f, 0.0f, 1.0f);
            maxBoostDb = 4.5f - t * (4.5f - 2.0f);
        }
        const float clampedInvDb = std::clamp(-relDb, -18.0f, maxBoostDb);
        const float effMag = std::pow(10.0f, -clampedInvDb / 20.0f);
        regMagSpec[k] = effMag;
        if (k > 0 && k < halfBins)
            regMagSpec[fftSize - k] = effMag;
    }

    invFilter_ = minimumPhaseFromMagnitude(regMagSpec, fftSize);

    const int filterLen = std::min(irLength, fftSize);
    invFilter_.resize(filterLen);

    // Taper the last 16 samples smoothly when truncating
    const int fadeLen = std::min(16, filterLen / 4);
    for (int i = 0; i < fadeLen; ++i) {
        const float t = static_cast<float>(i + 1) / static_cast<float>(fadeLen + 1);
        const float win = 0.5f * (1.0f + std::cos(PI * t));
        invFilter_[filterLen - fadeLen + i] *= win;
    }

    ready_ = true;
    std::cout << "[DFE] Computed from " << count << " HRIRs, FFT=" << fftSize
              << ", filter length=" << filterLen << "\n";
}

// ---- DFECompensator::apply -----------------------------------------------

std::vector<float> DFECompensator::apply(const float* hrir, int irLength) const
{
    if (!ready_) return std::vector<float>(hrir, hrir + irLength);

    // Linear convolution length = irLength + invFilter_.size() - 1
    // We truncate back to irLength (discard tail — it's small, invFilter is short)
    int convLen = irLength + static_cast<int>(invFilter_.size()) - 1;
    int fftSize = 1;
    while (fftSize < convLen) fftSize <<= 1;

    FFTSetupGuard fwdSetup(fftSize);
    IFFTSetupGuard invSetup(fftSize);

    // FFT of HRIR
    std::vector<float> hVec(hrir, hrir + irLength);
    std::vector<float> hRe, hIm;
    dft(fwdSetup.setup, hVec, hRe, hIm, fftSize);

    // FFT of inverse filter
    std::vector<float> iRe, iIm;
    dft(fwdSetup.setup, invFilter_, iRe, iIm, fftSize);

    // Complex multiply
    std::vector<float> prodRe(fftSize), prodIm(fftSize);
    for (int k = 0; k < fftSize; ++k) {
        prodRe[k] = hRe[k]*iRe[k] - hIm[k]*iIm[k];
        prodIm[k] = hRe[k]*iIm[k] + hIm[k]*iRe[k];
    }

    // IFFT
    std::vector<float> outRe, outIm;
    idft(invSetup.setup, prodRe, prodIm, outRe, outIm, fftSize);

    // Truncate to irLength
    outRe.resize(irLength);

    // Preserve RMS level of original HRIR — DFE should only change spectral shape
    float rmsIn = 0.0f, rmsOut = 0.0f;
    for (int i = 0; i < irLength; ++i) rmsIn  += hrir[i]   * hrir[i];
    for (int i = 0; i < irLength; ++i) rmsOut += outRe[i]  * outRe[i];
    if (rmsOut > 1e-12f) {
        float scale = std::sqrt(rmsIn / rmsOut);
        for (auto& s : outRe) s *= scale;
    }

    return outRe;
}

// ---- Minimum-phase reconstruction via complex cepstrum -------------------

std::vector<float> DFECompensator::minimumPhaseFromMagnitude(
    const std::vector<float>& magSpectrum, int fftSize)
{
    // Inverse filter magnitude = 1/avgMag, regularized to avoid division by near-zero
    constexpr float kFloor = 1e-4f;
    std::vector<float> invMag(fftSize);
    for (int k = 0; k < fftSize; ++k)
        invMag[k] = 1.0f / std::max(magSpectrum[k], kFloor);

    // Log magnitude → cepstrum via IFFT
    IFFTSetupGuard invSetup(fftSize);
    FFTSetupGuard  fwdSetup(fftSize);

    std::vector<float> logMag(fftSize);
    for (int k = 0; k < fftSize; ++k)
        logMag[k] = std::log(invMag[k]);

    // IFFT of log magnitude (imaginary part = 0) → real cepstrum
    std::vector<float> cepRe, cepIm;
    idft(invSetup.setup, logMag, std::vector<float>(fftSize, 0.0f), cepRe, cepIm, fftSize);

    // Causal window: keep sample 0, double samples 1..N/2-1, zero samples N/2+1..N-1
    // This converts real cepstrum → minimum-phase cepstrum
    std::vector<float> winCep(fftSize, 0.0f);
    winCep[0] = cepRe[0];
    for (int n = 1; n < fftSize / 2; ++n)
        winCep[n] = 2.0f * cepRe[n];
    winCep[fftSize / 2] = cepRe[fftSize / 2];

    // FFT → exp → complex spectrum of minimum-phase inverse filter
    std::vector<float> specRe, specIm;
    dft(fwdSetup.setup, winCep, specRe, specIm, fftSize);

    // exp(complex) = exp(re) * (cos(im) + i*sin(im))
    std::vector<float> mpRe(fftSize), mpIm(fftSize);
    for (int k = 0; k < fftSize; ++k) {
        float mag = std::exp(specRe[k]);
        mpRe[k] = mag * std::cos(specIm[k]);
        mpIm[k] = mag * std::sin(specIm[k]);
    }

    // IFFT → time-domain minimum-phase inverse filter
    std::vector<float> outRe, outIm;
    idft(invSetup.setup, mpRe, mpIm, outRe, outIm, fftSize);

    return outRe;
}

} // namespace hearGOD
