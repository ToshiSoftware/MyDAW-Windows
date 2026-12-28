// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The K-weighting of BS.1770 / EBU R128 (KWeightingBiquad in AudioAnalysis.swift):
// a high shelf and a high pass, one of each per channel, at any sample rate.
// Used by the AI's mix analysis and by the channel meter.

#pragma once

#include <cmath>

namespace mydaw
{
struct KWeightingBiquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    double process (double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    static KWeightingBiquad shelf (double sampleRate)
    {
        const double f0 = 1681.974450955533, gain = 3.999843853973347, q = 0.7071752369554196;
        const double k = std::tan (pi * f0 / sampleRate);
        const double vh = std::pow (10.0, gain / 20.0);
        const double vb = std::pow (vh, 0.4996667741545416);
        const double a0 = 1.0 + k / q + k * k;
        KWeightingBiquad b;
        b.b0 = (vh + vb * k / q + k * k) / a0;
        b.b1 = 2.0 * (k * k - vh) / a0;
        b.b2 = (vh - vb * k / q + k * k) / a0;
        b.a1 = 2.0 * (k * k - 1.0) / a0;
        b.a2 = (1.0 - k / q + k * k) / a0;
        return b;
    }

    static KWeightingBiquad highPass (double sampleRate)
    {
        const double f0 = 38.13547087602444, q = 0.5003270373238773;
        const double k = std::tan (pi * f0 / sampleRate);
        const double a0 = 1.0 + k / q + k * k;
        KWeightingBiquad b;
        b.b0 = 1.0 / a0;
        b.b1 = -2.0 / a0;
        b.b2 = 1.0 / a0;
        b.a1 = 2.0 * (k * k - 1.0) / a0;
        b.a2 = (1.0 - k / q + k * k) / a0;
        return b;
    }

private:
    static constexpr double pi = 3.14159265358979323846;
};
} // namespace mydaw
