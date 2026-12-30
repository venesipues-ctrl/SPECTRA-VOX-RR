// SPECTRA VOX R.R. - DSP en C++ puro (sin JUCE), para poder probarlo aislado.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace sv {
constexpr double pi = 3.14159265358979323846;
enum class Type { LowShelf, Bell, HighShelf };
struct Band { float freq = 1000.f, gain = 0.f, q = 0.7f; };
struct Settings {
    Band band[4] { {80,0,.7f}, {320,0,1.4f}, {2800,0,1.2f}, {10000,0,.8f} };
    bool eqOn = true, dnOn = false, listen = false, bypass = false;
    float reduction = 70, threshold = -28, sensitivity = 65, attack = 5, release = 120;
};
inline Type typeOf(int i) { return i == 0 ? Type::LowShelf : i == 3 ? Type::HighShelf : Type::Bell; }

// Filtro de estado variable TPT (topologia de A. Simper)
struct Coef { double g, k, a1, a2, a3, m0, m1, m2; };
inline Coef design(Type t, double fs, double f, double dB, double q) {
    const double A = std::pow(10.0, dB / 40.0);
    Coef c{};
    c.g = std::tan(pi * std::min(f, 0.49 * fs) / fs);
    c.k = 1.0 / q;
    if (t == Type::Bell) { c.k = 1.0 / (q * A); c.m0 = 1; c.m1 = c.k * (A * A - 1); c.m2 = 0; }
    else if (t == Type::LowShelf) { c.g /= std::sqrt(A); c.m0 = 1; c.m1 = c.k * (A - 1); c.m2 = A * A - 1; }
    else { c.g *= std::sqrt(A); c.m0 = A * A; c.m1 = c.k * (1 - A) * A; c.m2 = 1 - A * A; }
    c.a1 = 1.0 / (1.0 + c.g * (c.g + c.k)); c.a2 = c.g * c.a1; c.a3 = c.g * c.a2;
    return c;
}
// Respuesta exacta en dB del mismo filtro que procesa el audio
inline double responseDb(const Coef& c, double fs, double f) {
    const std::complex<double> s(0.0, std::tan(pi * std::min(f, 0.499 * fs) / fs) / c.g);
    const auto h = c.m0 + (c.m1 * s + c.m2) / (s * s + c.k * s + 1.0);
    return 20.0 * std::log10(std::abs(h) + 1e-12);
}

class Denoiser {
public:
    void prepare(double sampleRate) {
        fs = sampleRate;
        N = fs < 64000 ? 2048 : fs < 128000 ? 4096 : 8192;
        hop = N / 8;                       // solapamiento 87,5 %
        win.resize(N); tw.resize(N / 2); z.resize(N);
        for (int i = 0; i < N; ++i) win[i] = (float) std::sqrt(0.5 - 0.5 * std::cos(2 * pi * i / N));
        for (int i = 0; i < N / 2; ++i) tw[i] = std::polar(1.f, (float) (-2 * pi * i / N));
        subLen = std::max(1, (int) (0.25 * fs / hop));
        reset();
    }
    void reset() {
        for (int c = 0; c < 2; ++c) { in[c].assign(N, 0.f); out[c].assign(N, 0.f); }
        const int B = N / 2 + 1;
        power.assign(B, 0.f); noise.assign(B, 0.f); cur.assign(B, 1e30f);
        for (auto& m : mins) m.assign(B, 1e30f);
        prevClean.assign(B, 0.f); gain.assign(B, 1.f); raw.assign(B, 1.f);
        pos = count = frames = subCount = subIndex = 0; primed = false; meterDb = 0;
    }
    int latency() const { return N; }
    float reductionDb() const { return meterDb; }

    // Devuelve la voz procesada en x (retrasada N) y la entrada alineada en dry
    void process(float* x, float* dry, int channels, const Settings& s) {
        for (int c = 0; c < channels; ++c) {
            dry[c] = in[c][pos];           // entrada de hace N muestras
            in[c][pos] = x[c];
            x[c] = out[c][pos];
            out[c][pos] = 0.f;
        }
        pos = (pos + 1) & (N - 1);
        if (++count >= hop) { count = 0; frame(channels, s); }
    }
private:
    void fft(bool inverse) {
        for (int i = 1, j = 0; i < N; ++i) {
            int bit = N >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j |= bit;
            if (i < j) std::swap(z[i], z[j]);
        }
        for (int len = 2; len <= N; len <<= 1)
            for (int i = 0; i < N; i += len)
                for (int k = 0; k < len / 2; ++k) {
                    const auto w = inverse ? std::conj(tw[k * (N / len)]) : tw[k * (N / len)];
                    const auto a = z[i + k], b = z[i + k + len / 2];
                    const std::complex<float> v(b.real() * w.real() - b.imag() * w.imag(),
                                                b.real() * w.imag() + b.imag() * w.real());
                    z[i + k] = a + v; z[i + k + len / 2] = a - v;
                }
    }
    void frame(int channels, const Settings& s) {
        double energy = 0;
        for (int i = 0; i < N; ++i) {
            const int r = (pos + i) & (N - 1);
            const float l = in[0][r], rr = channels > 1 ? in[1][r] : 0.f;
            energy += (double) l * l + (double) rr * rr;
            z[i] = { l * win[i], rr * win[i] };   // estereo en una sola FFT
        }
        fft(false);
        const double levelDb = 10 * std::log10(energy / (N * channels) + 1e-20);
        const bool voice = levelDb > s.threshold;
        const int B = N / 2 + 1;
        const float hopMs = (float) (1000.0 * hop / fs);
        const float smooth = std::exp(-hopMs / 50.f);
        const bool learn = ++frames > 8 && !voice && levelDb > -110;
        const float beta = 1.6f * (0.5f + 2.f * s.sensitivity / 100.f);
        const float floorGain = std::pow(10.f, -30.f * (s.reduction / 100.f) * (voice ? 0.5f : 1.f) / 20.f);

        for (int k = 0; k < B; ++k) {
            const float pw = std::norm(z[k]) + std::norm(z[(N - k) & (N - 1)]);
            if (learn) {                    // minimos estadisticos, solo sin voz
                power[k] = primed ? smooth * power[k] + (1 - smooth) * pw : pw;
                cur[k] = std::min(cur[k], power[k]);
                float m = cur[k];
                for (auto& v : mins) m = std::min(m, v[k]);
                noise[k] = m;
            }
            const float n = noise[k] * beta + 1e-20f;
            const float post = pw / n;      // Wiener con decision dirigida
            const float prio = 0.98f * prevClean[k] / n + 0.02f * std::max(post - 1.f, 0.f);
            const float g = prio / (1.f + prio);
            prevClean[k] = g * g * pw;
            raw[k] = std::max(g, floorGain);
        }
        if (learn) {
            primed = true;
            if (++subCount >= subLen) {
                subCount = 0; mins[subIndex] = cur; subIndex = (subIndex + 1) % 8;
                std::fill(cur.begin(), cur.end(), 1e30f);
            }
        }
        const float up = std::exp(-hopMs / s.attack), down = std::exp(-hopMs / s.release);
        double before = 0, after = 0;
        for (int k = 0; k < B; ++k) {       // suavizado en frecuencia y en tiempo
            const float target = 0.25f * raw[std::max(k - 1, 0)] + 0.5f * raw[k] + 0.25f * raw[std::min(k + 1, B - 1)];
            const float a = target > gain[k] ? up : down;
            gain[k] = std::max(a * gain[k] + (1 - a) * target, floorGain);
            const float pw = std::norm(z[k]) + std::norm(z[(N - k) & (N - 1)]);
            before += pw; after += (double) pw * gain[k] * gain[k];
            z[k] *= gain[k];
            if (k > 0 && k < N / 2) z[N - k] *= gain[k];
        }
        meterDb = before > 1e-12 ? (float) (10 * std::log10(after / before + 1e-12)) : 0.f;
        fft(true);
        const float scale = 1.f / (4.f * N);  // suma de Hann con 8 solapes = 4
        for (int i = 0; i < N; ++i) {
            const int w = (pos + i) & (N - 1);
            out[0][w] += z[i].real() * win[i] * scale;
            if (channels > 1) out[1][w] += z[i].imag() * win[i] * scale;
        }
    }
    double fs = 48000; int N = 2048, hop = 256, pos = 0, count = 0, frames = 0, subLen = 1, subCount = 0, subIndex = 0;
    bool primed = false; float meterDb = 0;
    std::vector<float> win, in[2], out[2], power, noise, cur, mins[8], prevClean, gain, raw;
    std::vector<std::complex<float>> tw, z;
};

// Cadena: Denoiser -> EQ -> Bypass global
class Engine {
public:
    void prepare(double sampleRate, const Settings& s) {
        fs = sampleRate; dn.prepare(fs);
        for (int b = 0; b < 4; ++b) {
            sm[b] = s.band[b]; co[b] = design(typeOf(b), fs, sm[b].freq, sm[b].gain, sm[b].q);
            for (int c = 0; c < 2; ++c) z1[b][c] = z2[b][c] = 0;
        }
        eqMix = s.eqOn; dnMix = s.dnOn; listenMix = s.listen; bypMix = s.bypass; tick = 0;
    }
    int latency() const { return dn.latency(); }
    float reductionDb() const { return dn.reductionDb(); }

    void process(float* const* data, int channels, int samples, const Settings& s) {
        const float step = (float) (1.0 / (0.02 * fs));            // fundidos de 20 ms
        const float a = (float) std::exp(-32.0 / (0.02 * fs));
        auto ramp = [step](float& v, bool on) { v = on ? std::min(1.f, v + step) : std::max(0.f, v - step); };
        for (int i = 0; i < samples; ++i) {
            if (tick == 0)
                for (int b = 0; b < 4; ++b) {
                    auto& v = sm[b]; const auto& t = s.band[b];
                    v.freq = t.freq * std::pow(v.freq / t.freq, a);
                    v.gain = t.gain + a * (v.gain - t.gain);
                    v.q = t.q + a * (v.q - t.q);
                    if (std::abs(v.gain - t.gain) < 1e-4f) v.gain = t.gain;
                    co[b] = design(typeOf(b), fs, v.freq, v.gain, v.q);
                }
            tick = (tick + 1) & 31;
            ramp(eqMix, s.eqOn); ramp(dnMix, s.dnOn); ramp(listenMix, s.listen && s.dnOn); ramp(bypMix, s.bypass);
            float x[2] {}, dry[2] {};
            for (int c = 0; c < channels; ++c) x[c] = data[c][i];
            dn.process(x, dry, channels, s);
            for (int c = 0; c < channels; ++c) {
                const float cleaned = dry[c] + dnMix * (x[c] - dry[c]);
                double y = cleaned;
                for (int b = 0; b < 4; ++b) {
                    const auto& k = co[b];
                    const double v3 = y - z2[b][c];
                    const double v1 = k.a1 * z1[b][c] + k.a2 * v3;
                    const double v2 = z2[b][c] + k.a2 * z1[b][c] + k.a3 * v3;
                    z1[b][c] = 2 * v1 - z1[b][c]; z2[b][c] = 2 * v2 - z2[b][c];
                    y = k.m0 * y + k.m1 * v1 + k.m2 * v2;
                }
                float wet = cleaned + eqMix * ((float) y - cleaned);
                wet += listenMix * ((dry[c] - x[c]) - wet);        // Noise Listen: lo eliminado
                data[c][i] = wet + bypMix * (dry[c] - wet);
            }
        }
    }
private:
    double fs = 48000, z1[4][2] {}, z2[4][2] {};
    Band sm[4]; Coef co[4] {}; Denoiser dn; int tick = 0;
    float eqMix = 1, dnMix = 0, listenMix = 0, bypMix = 0;
};
}
