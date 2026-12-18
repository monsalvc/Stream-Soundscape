#pragma once

#include "Engine/Dsp.h"
#include "WingProtocol.h"

namespace sr::wing
{
// The combined response of a WING bus EQ at a frequency, in dB: the low and high bands as
// shelves and the six middle bands as peaks. It's a picture of the settings for the screen; the
// console's own filters may differ slightly in shape.
inline double eqResponseDb (const MixEq& eq, double freq)
{
    if (! eq.on)
        return 0.0;
    constexpr double fs = 96000.0;
    double total = 0.0;
    for (int b = 0; b < numEqBands; ++b)
    {
        const auto& band = eq.bands[(size_t) b];
        if (std::abs (band.gain) < 0.01f)
            continue;
        const auto coeffs = b == 0 ? rbj::lowShelf (fs, band.freq, band.gain, band.q)
                          : b == numEqBands - 1 ? rbj::highShelf (fs, band.freq, band.gain, band.q)
                                                : rbj::peak (fs, band.freq, band.q, band.gain);
        total += magnitudeDb (coeffs, freq, fs);
    }
    return total;
}
} // namespace sr::wing
