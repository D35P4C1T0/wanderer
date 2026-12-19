#pragma once
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace wanderer {
class Saturation {
  public:
    enum class Model { Bloom, Silk };

    Saturation(Model model, int sampleRate, float amount)
        : tuning(findRate(sampleRate)), model(model),
          attack(1 - std::exp(-1. / (.001 * tuning.hz))),
          release(1 - std::exp(-1. / (.2 * tuning.hz))) {
        setAmount(amount);
    }

    void setAmount(float amount) {
        if (!(amount >= 0 && amount <= 1))
            throw std::invalid_argument("Amount must be in [0, 1]");
        bool bloom = model == Model::Bloom;
        firstMix = amount * (bloom ? .375 : .3);
        secondMix = amount * (bloom ? .125 : .1);
        if (amount == 0) {
            output[0] = 1;
            std::fill_n(output + 1, 4, 0.);
            return;
        }
        const auto &poly = tuning.shelf[bloom ? 0 : 1];
        for (int i = 0; i < 5; ++i) {
            double v = 0;
            for (int k = 4; k >= 0; --k)
                v = v * amount + poly[i][k];
            output[i] = v;
        }
    }

    void setBias(double shift) noexcept {
        if (!std::isfinite(shift) || shift == biasShift)
            return;
        biasShift = shift;
        correction = std::tanh(.2 + shift) - std::tanh(.2);
    }

    void reset() noexcept {
        channels[0] = channels[1] = {};
        envelope = 0;
        held = 0;
    }

    double processMono(double x) noexcept {
        if (!std::isfinite(x))
            x = 0;
        return process(channels[0], x, bias(x));
    }

    void processStereo(double &left, double &right) noexcept {
        if (!std::isfinite(left))
            left = 0;
        if (!std::isfinite(right))
            right = 0;
        double offset = bias((left + right) * .5);
        left = process(channels[0], left, offset);
        right = process(channels[1], right, offset);
    }

  private:
    struct Biquad {
        double s1 = 0, s2 = 0;
        double tick(double x, const double (&c)[5]) noexcept {
            double y = c[0] * x + s1;
            s1 = c[1] * x - c[3] * y + s2;
            s2 = c[2] * x - c[4] * y;
            return y;
        }
    };
    struct Channel {
        Biquad stages[8];
        double s1 = 0, s2 = 0;
    };
    struct Rate {
        int hz;
        double filters[8][5];
        double shelf[2][5][5];
    };

    static const Rate &findRate(int hz) noexcept {
        static constexpr Rate rates[] = {
#include "coefficients.inc"
        };
        return *std::min_element(std::begin(rates), std::end(rates),
                                 [hz](const Rate &a, const Rate &b) { return std::abs(a.hz - hz) < std::abs(b.hz - hz); });
    }

    double bias(double x) noexcept {
        double level = std::abs(x);
        if (level > envelope) {
            envelope += attack * (level - envelope);
            held = 0;
        } else if (held < tuning.hz / 100) {
            ++held;
        } else {
            envelope += release * (level - envelope);
        }
        return .2 + .2 * envelope;
    }

    double process(Channel &ch, double x, double offset) noexcept {
        auto f = [&](int i, double v) { return ch.stages[i].tick(v, tuning.filters[i]); };
        double v = f(0, x);
        double wet = (std::tanh(v + offset + biasShift) - .2 - correction) * 1.1558786781580868;
        v = f(4, f(3, f(2, f(1, v + firstMix * (wet - v)))));
        double t = 2 * v;
        double shape = std::abs(v) > .2041241452319315 ? v - std::copysign(.13608276348795434, v) : t * t * t;
        wet = std::tanh(.952 * v + .048 * shape) * 1.145877517669027;
        v = f(7, f(6, f(5, v + secondMix * (wet - v))));
        double u = v * (output[0] * output[0]);
        double y = u + ch.s1;
        ch.s1 = output[3] * y + u * output[1] + ch.s2;
        ch.s2 = output[4] * y + u * output[2];
        return y;
    }

    const Rate &tuning;
    Model model;
    double attack, release, firstMix, secondMix, envelope = 0, biasShift = 0, correction = 0;
    int held = 0;
    double output[5]{};
    Channel channels[2];
};
} // namespace wanderer
