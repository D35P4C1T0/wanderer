#pragma once
#include <algorithm>
#include <cmath>
#include <stdexcept>

// Keep explicit FMAs consistent and prevent implicit contraction across platforms.
namespace wanderer {
class Saturation {
  public:
    enum class Model { Bloom, Silk };

    Saturation(Model model, int sampleRate, float amount) : tuning(findRate(sampleRate)), model(model) {
        setAmount(amount);
    }

    void setAmount(float amount) {
        if (!(amount >= 0 && amount <= 1))
            throw std::invalid_argument("Amount must be in [0, 1]");
        bool bloom = model == Model::Bloom;
        firstMix = bloom ? amount * .3f * 1.25f : amount * .3;
        secondMix = bloom ? amount * .1f * 1.25f : amount * .1;
        auto &table = tuning.shelf[bloom ? 0 : 1];
        double step = double(amount) * 1000;
        int index = int(std::round(step));
        if (amount == index / 1000.f) {
            std::copy_n(table[index], 5, output);
            return;
        }
        // Interpolate between knob steps during ramps. Zero has a separate identity design.
        int k = std::clamp(int(step), 2, 998);
        double t = step - k;
        for (int i = 0; i < 5; ++i) {
            double a = table[k - 1][i], b = table[k][i], c = table[k + 1][i], d = table[k + 2][i];
            output[i] =
                b + t * ((c - a) * .5 + t * ((a - 2 * b + c) * .5 + (t - 1) * (d - 3 * c + 3 * b - a) / 6));
        }
    }

    void setBias(double shift) noexcept {
        if (!std::isfinite(shift) || shift == biasShift)
            return;
        biasShift = shift;
        correction = softClip(.2 + shift) - softClip(.2);
    }

    void reset() noexcept {
        mono = {};
        stereo = {};
        envelope = 0;
        held = 0;
        position = 0;
        length = 1024;
    }

    // Block length selects the filter evaluation order.
    void beginBlock(int samples) {
        if (samples < 1 || samples > 1024)
            throw std::invalid_argument("Invalid DSP block length");
        length = samples;
        position = 0;
    }

    double processMono(double x) noexcept {
        if (!std::isfinite(x)) x = 0;
        double y = process(mono, x, bias(x));
        if (++position == length)
            position = 0;
        return y;
    }

    void processStereo(double &left, double &right) noexcept {
        if (!std::isfinite(left)) left = 0;
        if (!std::isfinite(right)) right = 0;
        double offset = bias((left + right) * .5);
#if defined(__clang__)
        auto pair = process(stereo, Pair{left, right}, offset);
        left = pair[0];
        right = pair[1];
#else
        left = process(mono, left, offset);
        right = process(stereo, right, offset);
#endif
        if (++position == length)
            position = 0;
    }

  private:
    // Keep rounding points stable across platforms.
    static double softClip(double input) noexcept {
#ifdef __clang__
#pragma clang fp contract(off)
#endif
        double x = std::abs(input);
        if (x < 0x1p-28)
            return input;
        if (!(x <= 20))
            return std::copysign(1., input);
        if (x <= 1) {
            double q = x * x;
            double n, d;
            if (x < .9) {
                n = ((-.0002000476210719095 - q * 1.4207792637883471e-8) * q - .017601634900304468) * q -
                    .27403042465617977;
                d = ((q * .00020911402625291644 + .020156216602693764) * q + .3816414142883289) * q +
                    .8220912739685393;
            } else {
                n = ((-.00016559704390354995 - q * 1.154758789961434e-8) * q - .014617304728873168) * q -
                    .2277938706590883;
                d = ((q * .00017307605012622596 + .016735877546189656) * q + .3172045589772944) * q +
                    .6833816119772959;
            }
            return std::copysign(x + n * (q * x) / d, input);
        }
        static constexpr double powers[32][2] = {
            {1.0, 0.0},
            {1.0218971371650696, 1.1489047098156355e-08},
            {1.0442737340927124, 4.8334701437978214e-08},
            {1.0671404004096985, 2.671251318413961e-10},
            {1.090507686138153, 4.6527104583035135e-08},
            {1.1143867373466492, 5.249243366386938e-09},
            {1.1387885808944702, 5.386222143886008e-08},
            {1.1637248396873474, 1.9090230101704197e-08},
            {1.1892070770263672, 3.79763538792175e-08},
            {1.2152473330497742, 2.6930694708194645e-08},
            {1.2418577671051025, 4.4968381509531176e-08},
            {1.2690509557724, 1.419333320210669e-09},
            {1.2968395352363586, 1.9414651023355627e-08},
            {1.3252366185188293, 2.4640911948926412e-08},
            {1.354255497455597, 4.948129580446989e-08},
            {1.3839098811149597, 8.488722380757845e-10},
            {1.4142135381698608, 2.420323420895794e-08},
            {1.4451807737350464, 3.324200023331826e-08},
            {1.4768261313438416, 1.4595657758652532e-08},
            {1.5091643929481506, 3.464527210500039e-08},
            {1.5422108173370361, 8.07090469079979e-09},
            {1.5759808421134949, 2.994391613408395e-09},
            {1.610490322113037, 9.836217198804521e-09},
            {1.6457554697990417, 8.35492309647188e-09},
            {1.6817927956581116, 3.484931751379663e-08},
            {1.7186192870140076, 1.110847034726997e-08},
            {1.756252110004425, 5.0368874434284035e-08},
            {1.794709026813507, 4.818960010634958e-08},
            {1.8340080380439758, 4.8365366633408956e-08},
            {1.8741676211357117, 1.2974588231408124e-08},
            {1.9152065515518188, 9.845328446216361e-09},
            {1.9571440815925598, 4.2582840454565194e-08},
        };
        int k = int(2 * x * 46.16624130844683 + .5);
        auto pair = powers[k % 32];
        double hi = 2 * x - k * .021660849335603416, lo = -k * 5.689487495325456e-11;
        double r = hi + lo;
        double p = ((((r * .001388894908637772 + .008333367984342196) * r + .04166666666622608) * r +
                     .16666666666526087) *
                        r +
                    .5);
        double e = pair[0] + (((p * (r * r) + lo) + hi) * (pair[0] + pair[1]) + pair[1]);
        return std::copysign(1 - 2 / (std::ldexp(e, k / 32) + 1), input);
    }
    struct Coefficients {
        double b0, b1, b2, a1, a2;
        double h0, h1, h2, h3, k0, k1, k2, k3;
    };
    static double fused(double x, double y, double z) noexcept { return std::fma(x,y,z); }
#ifdef __clang__
    // Keep the two channels in separate SIMD lanes with the same rounding as mono.
    using Pair = double __attribute__((ext_vector_type(2)));
    static Pair fused(Pair x, Pair y, Pair z) noexcept { return __builtin_elementwise_fma(x,y,z); }
    static Pair softClip(Pair x) noexcept { return Pair{softClip(x[0]),softClip(x[1])}; }
#else
    using Pair = double;
#endif
    template<class T> struct State {
        T x1 = 0, x2 = 0, y1 = 0, y2 = 0, base1 = 0, base2 = 0, f0 = 0, f1 = 0, f2 = 0;
        T s1 = 0, s2 = 0;
        T tick(T x, const Coefficients &c, int i, int n, int sections) noexcept {
#ifdef __clang__
#pragma clang fp contract(off)
#endif
            T y;
            // Short blocks run a transposed biquad. Longer blocks expand feedback four lanes at a time.
            if (n <= 4 * sections) {
                y = fused(c.b0, x, s1);
                s1 = fused(-c.a1, y, fused(c.b1, x, s2));
                s2 = fused(-c.a2, y, c.b2 * x);
                return y;
            }
            if (i == 0) {
                y = fused(c.b0, x, s1);
            } else if (i == 1) {
                y = fused(c.b1, x1, fused(c.b0, x, fused(-c.a1, y1, s2)));
            } else {
                T f = i < 2 + ((n - 2) / 8) * 8 ? (x * c.b0 + x1 * c.b1) + x2 * c.b2
                                                     : (x2 * c.b2 + x1 * c.b1) + x * c.b0;
                if (i >= 2 + ((n - 2) / 4) * 4)
                    y = (f + y2 * c.k0) + y1 * c.h0;
                else
                    switch ((i - 2) % 4) {
                    case 0:
                        base1 = y1;
                        base2 = y2;
                        f0 = f;
                        y = (base1 * c.h0 + base2 * c.k0) + f;
                        break;
                    case 1:
                        f1 = f;
                        y = (base1 * c.h1 + base2 * c.k1) + (f + f0 * c.h0);
                        break;
                    case 2:
                        f2 = f;
                        y = (base1 * c.h2 + base2 * c.k2) + ((f1 * c.h0 + f0 * c.h1) + f);
                        break;
                    default:
                        y = (base1 * c.h3 + base2 * c.k3) + ((f1 * c.h1 + f0 * c.h2) + (f2 * c.h0 + f));
                    }
            }
            if (i == n - 1) {
                s1 = fused(x1, c.b2, x * c.b1);
                s1 = fused(-c.a2, y1, s1);
                s1 = fused(-c.a1, y, s1);
                s2 = fused(-c.a2, y, c.b2 * x);
            }
            x2 = x1;
            x1 = x;
            y2 = y1;
            y1 = y;
            return y;
        }
    };
    struct Rate {
        int hz;
        double attack, release;
        Coefficients filters[8];
        double shelf[2][1001][5];
    };
    static const Rate &findRate(int hz) {
        static constexpr Rate rates[] = {
#include "coefficients.inc"
        };
        for (const auto &rate : rates)
            if (rate.hz == hz)
                return rate;
        throw std::invalid_argument("Unsupported saturation processing rate");
    }

    double bias(double x) noexcept {
#ifdef __clang__
#pragma clang fp contract(off)
#endif
        double level = std::abs(x);
        if (level > envelope) {
            envelope += tuning.attack * (level - envelope);
            held = 0;
        } else if (held < tuning.hz / 100) {
            ++held;
        } else {
            envelope += tuning.release * (level - envelope);
        }
        return .2 + .2 * envelope;
    }

    static double bend(double v) noexcept {
        double t = 2 * v;
        return std::abs(v) > .2041241452319315 ? v - std::copysign(.13608276348795434, v) : t * t * t;
    }
#ifdef __clang__
    static Pair bend(Pair v) noexcept { return Pair{bend(v[0]),bend(v[1])}; }
#endif
    template<class T> struct Channel {
        State<T> stages[8];
        T s1 = 0, s2 = 0;
    };
    template<class T> T process(Channel<T> &channel, T x, double offset) noexcept {
#ifdef __clang__
#pragma clang fp contract(off)
#endif
        auto filter = [&](int i, T v) {
            return channel.stages[i].tick(v, tuning.filters[i], position, length, i == 0 ? 1 : i < 5 ? 2 : 3);
        };
        T v = filter(0, x);
        T wet = (softClip(v + offset + biasShift) - .2 - correction) * 1.1558786781580868;
        v = filter(2, filter(1, fused(firstMix, wet - v, v)));
        v = filter(4, filter(3, v));
        T shape = bend(v);
        wet = softClip(.952 * v + .048 * shape) * 1.145877517669027;
        v = filter(6, filter(5, fused(secondMix, wet - v, v)));
        v = filter(7, v);
        T u = v * (output[0] * output[0]);
        T y = u + channel.s1;
        channel.s1 = (output[3] * y + u * output[1]) + channel.s2;
        channel.s2 = output[4] * y + u * output[2];
        return y;
    }

    const Rate &tuning;
    Model model;
    double firstMix, secondMix, envelope = 0;
    double biasShift = 0, correction = 0;
    int held = 0;
    int position = 0, length = 1024;
    double output[5];
    Channel<double> mono;
    Channel<Pair> stereo;
};
} // namespace wanderer
