// Numerically verify: log-magnitude parabolic-peak bias for a 220 Hz tone in the
// engine's 2048-point Hann window (fs 48 kHz -> bin 9.3864). Replicates the exact
// estimator from Shaping.cpp refinePeaks: pb = 0.5(l0-l2)/(l0-2l1+l2) on log power.
#include "../Source/SpectralMath.h"   // (task 25) portable ss::kPiDouble (MSVC has no M_PI)
#include <cstdio>

int main()
{
    const int N = 2048, fs = 48000;
    const double binHz = (double) fs / N;
    const double f0 = 220.0;
    double hann[2048];
    for (int n = 0; n < N; ++n) hann[n] = 0.5 * (1.0 - cos (2 * ss::kPiDouble * n / N));

    const double f0s[] = { 220.0, 440.0, 110.0, 220.5 };
    for (double f0 : f0s)
    {
        for (int n0 = 0; n0 < 32; n0 += 3)   // several window phases (engine slides 32 smp/hop)
        {
            // DFT at bins 9,10,11 (for 220 Hz: peak bin 10; for 440: 18/19/20; do general)
            const double frac = f0 / binHz;
            const int kp = (int) (frac + 0.5);
            double pw[3];
            for (int b = -1; b <= 1; ++b)
            {
                const int k = kp + b;
                double re = 0, im = 0;
                for (int n = 0; n < N; ++n)
                {
                    const double s = sin (2 * ss::kPiDouble * f0 * (n + n0) / fs);
                    const double ph = 2 * ss::kPiDouble * k * n / N;
                    re += hann[n] * s * cos (ph);
                    im += hann[n] * s * sin (ph);
                }
                pw[b + 1] = re * re + im * im;
            }
            const double l0 = log (pw[0]), l1 = log (pw[1]), l2 = log (pw[2]);
            const double den = l0 - 2 * l1 + l2;
            const double pb = 0.5 * (l0 - l2) / den;
            const double est = (kp + pb) * binHz;
            if (n0 < 10)
                std::printf ("f0=%6.2f Hz  winphase=%2d  truebin=%.4f  est=%8.4f Hz  bias=%+.4f Hz (%+.3f%%)\n",
                             f0, n0, frac, est, est - f0, 100.0 * (est - f0) / f0);
        }
        std::printf ("\n");
    }
    return 0;
}
