#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

#include <juce_core/juce_core.h>

// Loudness meter following ITU-R BS.1770 / EBU R128: K-weighting, momentary (400 ms),
// short-term (3 s) and gated integrated loudness. Real-time safe (no allocations).
class LoudnessMeter
{
public:
    // K-weighting stage 1 (high shelf) and stage 2 (high-pass) for any sample rate
    static void shelfCoefficients (double fs, double& b0, double& b1, double& b2, double& a1, double& a2)
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (3.14159265358979323846 * f0 / fs);
        const double Vh = std::pow (10.0, G / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        b0 = (Vh + Vb * K / Q + K * K) / a0;
        b1 = 2.0 * (K * K - Vh) / a0;
        b2 = (Vh - Vb * K / Q + K * K) / a0;
        a1 = 2.0 * (K * K - 1.0) / a0;
        a2 = (1.0 - K / Q + K * K) / a0;
    }

    static void highPassCoefficients (double fs, double& b0, double& b1, double& b2, double& a1, double& a2)
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (3.14159265358979323846 * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        b0 = 1.0;
        b1 = -2.0;
        b2 = 1.0;
        a1 = 2.0 * (K * K - 1.0) / a0;
        a2 = (1.0 - K / Q + K * K) / a0;
    }

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        subBlockLen = (int) std::lround (newSampleRate * 0.1);

        for (auto& ch : filters)
        {
            shelfCoefficients (newSampleRate, ch[0].b0, ch[0].b1, ch[0].b2, ch[0].a1, ch[0].a2);
            highPassCoefficients (newSampleRate, ch[1].b0, ch[1].b1, ch[1].b2, ch[1].a1, ch[1].a2);
        }

        reset();
    }

    void reset()
    {
        for (auto& ch : filters)
            for (auto& f : ch)
                f.z1 = f.z2 = 0.0;

        subSumSq.fill (0.0);
        subCount = 0;
        ring.fill (0.0);
        ringCount = 0;
        ringPos = 0;
        histCount.fill (0);
        histSum.fill (0.0);
        relativeGate = -120.0;
        momentary.store (-120.0f);
        shortTerm.store (-120.0f);
        integrated.store (-120.0f);
    }

    // r == nullptr: mono signal (only l is measured)
    void process (const float* l, const float* r, int n)
    {
        stereo = r != nullptr;

        for (int i = 0; i < n; ++i)
        {
            for (int ch = 0; ch < (stereo ? 2 : 1); ++ch)
            {
                double x = (double) (ch == 0 ? l[i] : r[i]);
                x = filters[(size_t) ch][0].process (x);
                x = filters[(size_t) ch][1].process (x);
                subSumSq[(size_t) ch] += x * x;
            }

            if (++subCount >= subBlockLen)
                finishSubBlock();
        }
    }

    float getMomentary() const noexcept { return momentary.load(); }
    float getShortTerm() const noexcept { return shortTerm.load(); }
    float getIntegrated() const noexcept { return integrated.load(); }
    double getRelativeGate() const noexcept { return relativeGate; } // LUFS; -120 if nothing measured yet

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

        double process (double x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    static constexpr int ringSize = 30;     // 30 sub-blocks of 100 ms = 3 s
    static constexpr int numBins = 1800;    // gating histogram: -70 .. +20 LUFS in 0.05 LU steps

    static double toLufs (double z) { return -0.691 + 10.0 * std::log10 (z > 1.0e-12 ? z : 1.0e-12); }

    void finishSubBlock()
    {
        const double z = (subSumSq[0] + (stereo ? subSumSq[1] : 0.0)) / (double) subCount;
        subSumSq.fill (0.0);
        subCount = 0;

        ring[(size_t) ringPos] = z;
        ringPos = (ringPos + 1) % ringSize;
        ringCount = ringCount < ringSize ? ringCount + 1 : ringSize;

        auto meanOfLast = [this] (int count)
        {
            double s = 0.0;
            for (int k = 1; k <= count; ++k)
                s += ring[(size_t) ((ringPos - k + ringSize * 2) % ringSize)];
            return s / (double) count;
        };

        if (ringCount >= 4)
        {
            const double zm = meanOfLast (4);
            momentary.store ((float) toLufs (zm));

            const double loud = toLufs (zm);
            if (loud >= -70.0)
            {
                const int bin = juce::jlimit (0, numBins - 1, (int) ((loud + 70.0) / 0.05));
                ++histCount[(size_t) bin];
                histSum[(size_t) bin] += zm;
            }

            integrated.store (computeIntegrated());
        }

        if (ringCount >= ringSize)
            shortTerm.store ((float) toLufs (meanOfLast (ringSize)));
    }

    float computeIntegrated()
    {
        double s = 0.0;
        long long n = 0;
        for (int b = 0; b < numBins; ++b)
        {
            s += histSum[(size_t) b];
            n += histCount[(size_t) b];
        }

        if (n == 0)
        {
            relativeGate = -120.0;
            return -120.0f;
        }

        relativeGate = toLufs (s / (double) n) - 10.0;

        const int startBin = juce::jmax (0, (int) std::ceil ((relativeGate + 70.0) / 0.05 - 0.5));
        double s2 = 0.0;
        long long n2 = 0;
        for (int b = startBin; b < numBins; ++b)
        {
            s2 += histSum[(size_t) b];
            n2 += histCount[(size_t) b];
        }

        return n2 > 0 ? (float) toLufs (s2 / (double) n2) : -120.0f;
    }

    double sampleRate = 48000.0;
    int subBlockLen = 4800, subCount = 0, ringCount = 0, ringPos = 0;
    bool stereo = true;
    std::array<std::array<Biquad, 2>, 2> filters {};
    std::array<double, 2> subSumSq {};
    std::array<double, ringSize> ring {};
    std::array<long long, numBins> histCount {};
    std::array<double, numBins> histSum {};
    double relativeGate = -120.0;
    std::atomic<float> momentary { -120.0f }, shortTerm { -120.0f }, integrated { -120.0f };
};
