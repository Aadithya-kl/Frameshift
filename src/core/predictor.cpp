#include "frameshift/predictor.hpp"

#include <algorithm>
#include <stdexcept>

#include "frameshift/stats.hpp"

namespace frameshift {
namespace {

class Last final : public Predictor {
    double value_ = 0;
    void observe(double v) override { value_ = v; }
    double predict() const override { return value_; }
    void reset() override { value_ = 0; }
};

class Window final : public Predictor {
public:
    Window(size_t n, double q) : values_(n), q_(q) {}  // q < 0 selects the mean

private:
    Rolling values_;
    double q_;
    void observe(double v) override { values_.add(v); }
    double predict() const override {
        if (values_.empty()) return 0;
        return q_ < 0 ? values_.mean() : values_.quantile(q_);
    }
    void reset() override { values_.clear(); }
};

// Exponential smoothing, with Holt's linear trend when beta > 0.
class Smoothing final : public Predictor {
public:
    Smoothing(double alpha, double beta) : alpha_(alpha), beta_(beta) {}

private:
    double alpha_, beta_, level_ = 0, trend_ = 0;
    bool seen_ = false;
    void observe(double v) override {
        if (!seen_) { level_ = v; seen_ = true; return; }
        const double before = level_;
        level_ = alpha_ * v + (1 - alpha_) * (level_ + trend_);
        trend_ = beta_ * (level_ - before) + (1 - beta_) * trend_;
    }
    double predict() const override { return std::max(0.0, level_ + trend_); }
    void reset() override { level_ = trend_ = 0; seen_ = false; }
};

// First-order autoregression fitted by exponentially weighted least squares.
class Autoregressive final : public Predictor {
    double last_ = 0, w_ = 0, x_ = 0, y_ = 0, xx_ = 0, xy_ = 0;
    bool seen_ = false;
    void observe(double v) override {
        if (seen_) {
            constexpr double keep = .95;
            w_ = keep * w_ + 1;
            x_ = keep * x_ + last_;
            y_ = keep * y_ + v;
            xx_ = keep * xx_ + last_ * last_;
            xy_ = keep * xy_ + last_ * v;
        }
        last_ = v;
        seen_ = true;
    }
    double predict() const override {
        const double spread = w_ * xx_ - x_ * x_;
        if (w_ < 3 || spread <= 1e-9 * w_ * xx_) return last_;
        const double slope = std::clamp((w_ * xy_ - x_ * y_) / spread, -1.0, 1.0);
        return std::max(0.0, (y_ - slope * x_) / w_ + slope * last_);
    }
    void reset() override { *this = {}; }
};

// Random-walk state with noise levels relative to the signal, estimated online.
class Kalman final : public Predictor {
    double value_ = 0, variance_ = 0, noise_ = 0;
    bool seen_ = false;
    void observe(double v) override {
        if (!seen_) { value_ = v; variance_ = noise_ = .01 * v * v; seen_ = true; return; }
        const double innovation = v - value_;
        noise_ = .95 * noise_ + .05 * innovation * innovation;
        variance_ += .1 * noise_;
        const double total = variance_ + noise_;
        const double gain = total > 0 ? variance_ / total : 1;
        value_ += gain * innovation;
        variance_ *= 1 - gain;
    }
    double predict() const override { return std::max(0.0, value_); }
    void reset() override { *this = {}; }
};

}  // namespace

const std::vector<std::string>& predictor_names() {
    static const std::vector<std::string> names{"last", "mean", "ewma", "holt", "quantile", "ar1", "kalman"};
    return names;
}

std::unique_ptr<Predictor> make_predictor(const std::string& name) {
    if (name == "last") return std::make_unique<Last>();
    if (name == "mean") return std::make_unique<Window>(16, -1);
    if (name == "ewma") return std::make_unique<Smoothing>(.3, 0);
    if (name == "holt") return std::make_unique<Smoothing>(.5, .2);
    if (name == "quantile") return std::make_unique<Window>(16, .9);
    if (name == "ar1") return std::make_unique<Autoregressive>();
    if (name == "kalman") return std::make_unique<Kalman>();
    throw std::invalid_argument("unknown predictor: " + name);
}

}  // namespace frameshift
