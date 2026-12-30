#include "../Source/Dsp.h"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <random>
using namespace sv;
static int failures = 0;
static void check(bool ok, const char* what, double fs, int ch, double value) {
    std::printf("%s  %-28s fs=%.0f ch=%d valor=%.3f\n", ok ? "OK   " : "FALLA", what, fs, ch, value);
    if (!ok) ++failures;
}
using Sig = std::vector<float>;
static Sig run(const Sig& in, double fs, int ch, const Settings& s, int& lat) {
    Engine e; e.prepare(fs, s); lat = e.latency();
    Sig l = in, r = in; float* d[2] { l.data(), r.data() };
    for (size_t p = 0; p < in.size(); p += 480) {
        float* b[2] { d[0] + p, d[1] + p };
        e.process(b, ch, (int) std::min<size_t>(480, in.size() - p), s);
    }
    return l;
}
static double db(const Sig& x, size_t a, size_t b) {
    double e = 0; for (size_t i = a; i < b; ++i) e += (double) x[i] * x[i];
    return 10 * std::log10(e / (b - a) + 1e-20);
}
static double toneAmp(const Sig& x, size_t a, size_t b, double f, double fs) {
    std::complex<double> s = 0;
    for (size_t i = a; i < b; ++i) s += (double) x[i] * std::polar(1.0, -2 * pi * f * i / fs);
    return 2 * std::abs(s) / (b - a);
}
int main() {
    std::mt19937 rng(1); std::normal_distribution<float> nd(0.f, 0.00316f);   // ruido a -50 dBFS
    for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0 })
        for (int ch = 1; ch <= 2; ++ch) {
            const size_t n = (size_t) (8 * fs), sec = (size_t) fs;
            Sig noise(n); for (auto& v : noise) v = nd(rng);
            int lat = 0;
            Settings s;                                   // valores iniciales: transparente
            auto y = run(noise, fs, ch, s, lat);
            double err = 0; for (size_t i = lat; i < n; ++i) err = std::max(err, (double) std::abs(y[i] - noise[i - lat]));
            check(err < 1e-6, "transparente al abrir", fs, ch, err);
            s.dnOn = true; s.reduction = 0;
            y = run(noise, fs, ch, s, lat);
            err = 0; for (size_t i = 2 * sec; i < n; ++i) err = std::max(err, (double) std::abs(y[i] - noise[i - lat]));
            check(err < 1e-5, "reconstruccion STFT", fs, ch, err);
            s.reduction = 100;
            y = run(noise, fs, ch, s, lat);
            const double att = db(noise, 4 * sec, n) - db(y, 4 * sec, n);
            check(att >= 12, "reduccion de ruido (dB)", fs, ch, att);
            s.listen = true;
            const auto removed = run(noise, fs, ch, s, lat);
            err = 0; for (size_t i = 4 * sec; i < n; ++i) err = std::max(err, (double) std::abs(removed[i] + y[i] - noise[i - lat]));
            check(err < 1e-5, "Noise Listen = eliminado", fs, ch, err);
            s.listen = false;
            Sig voice = noise;                            // 4 s de ruido y 4 s de nota sostenida
            for (size_t i = 4 * sec; i < n; ++i) voice[i] += 0.25f * (float) std::sin(2 * pi * 440 * i / fs);
            y = run(voice, fs, ch, s, lat);
            const double loss = 20 * std::log10(toneAmp(y, 7 * sec, n, 440, fs) / 0.25);
            check(std::abs(loss) < 0.5, "nota sostenida (dB)", fs, ch, loss);
            s.bypass = true; s.band[1].gain = -6;
            y = run(voice, fs, ch, s, lat);
            err = 0; for (size_t i = lat; i < n; ++i) err = std::max(err, (double) std::abs(y[i] - voice[i - lat]));
            check(err < 1e-6, "Bypass global", fs, ch, err);
            Settings eq; eq.band[0] = {80, 3, .7f}; eq.band[1] = {320, -4, 1.4f}; eq.band[2] = {2800, 2.5f, 1.2f}; eq.band[3] = {10000, 4, .8f};
            double worst = 0;
            for (double f : { 40.0, 320.0, 2800.0, 12000.0 }) {
                Sig t(sec * 2); for (size_t i = 0; i < t.size(); ++i) t[i] = 0.1f * (float) std::sin(2 * pi * f * i / fs);
                y = run(t, fs, ch, eq, lat);
                double expected = 0;
                for (int b = 0; b < 4; ++b) expected += responseDb(design(typeOf(b), fs, eq.band[b].freq, eq.band[b].gain, eq.band[b].q), fs, f);
                worst = std::max(worst, std::abs(20 * std::log10(toneAmp(y, sec, 2 * sec, f, fs) / 0.1) - expected));
            }
            check(worst < 0.1, "EQ coincide con la curva", fs, ch, worst);
        }
    std::printf("Fallas: %d\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
