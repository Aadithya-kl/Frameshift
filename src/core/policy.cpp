#include "frameshift/policy.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "frameshift/predictor.hpp"

namespace frameshift {
namespace {

constexpr Nanos poll = 250'000;
constexpr Nanos control_window = 100'000'000;

int fit(double budget, const Observation& seen, int limit) {
    if (seen.unit_ns <= 0) return budget > 0 ? 1 : 0;  // nothing measured yet: probe with one unit
    const double count = std::floor(budget / seen.unit_ns);
    return static_cast<int>(std::clamp(count, 0.0, static_cast<double>(std::min(limit, seen.units_available))));
}

// What a finished submission is charged. The wall time also contains any wait for
// the foreground, which used no GPU time of ours, so the cost estimate caps it.
double charge(Nanos begin, Nanos end, int units, double unit_ns) {
    const double wall = static_cast<double>(end - begin);
    return unit_ns > 0 ? std::min(wall, units * unit_ns) : wall;
}

// GPU time credit.
class Bucket {
public:
    Bucket(double rate, double depth) : rate_(rate), depth_(depth) {}
    void rate(double r) { rate_ = r; }
    double rate() const { return rate_; }
    double credit(Nanos now) {
        if (last_) credit_ = std::min(depth_, credit_ + rate_ * static_cast<double>(now - last_));
        last_ = now;
        return credit_;
    }
    void spend(double amount) { credit_ -= amount; }
    // Deep enough for one unit, or a large unit could never run.
    void hold(double amount) { depth_ = std::max(depth_, amount); }
    Nanos until(double amount) const {
        if (rate_ <= 0) return control_window;
        return static_cast<Nanos>(std::clamp((amount - credit_) / rate_, 50'000.0, 20'000'000.0));
    }

private:
    double rate_, depth_, credit_ = 0;
    Nanos last_ = 0;
};

class Unrestricted final : public Policy {
public:
    explicit Unrestricted(const PolicyConfig& c) : limit_(c.max_units) {}
    Decision decide(const Observation& seen) override {
        if (seen.units_available <= 0) return {0, poll, "queue empty"};
        return {std::min(limit_, seen.units_available), 0, "unrestricted"};
    }

private:
    int limit_;
};

class Fixed final : public Policy {
public:
    explicit Fixed(const PolicyConfig& c) : interval_(static_cast<Nanos>(c.interval_ms * 1e6)) {}
    Decision decide(const Observation& seen) override {
        if (seen.units_available <= 0) return {0, poll, "queue empty"};
        if (seen.now < next_) return {0, next_ - seen.now, "interval"};
        // Missed slots expire. Catching up would submit back-to-back work after a stall.
        next_ = seen.now + interval_;
        return {1, 0, "interval"};
    }

private:
    Nanos interval_, next_ = 0;
};

class Budgeted : public Policy {
public:
    explicit Budgeted(const PolicyConfig& c) : config_(c), bucket_(c.duty, c.burst_ms * 1e6) {}
    Decision decide(const Observation& seen) override {
        if (seen.units_available <= 0) return {0, poll, "queue empty"};
        adapt(seen);
        unit_ns_ = seen.unit_ns;
        bucket_.hold(seen.unit_ns);
        const int units = fit(bucket_.credit(seen.now), seen, config_.max_units);
        if (units) return {units, 0, "budget"};
        return {0, bucket_.until(std::max(seen.unit_ns, 1.0)), "budget spent"};
    }
    void completed(Nanos begin, Nanos end, int units) override { bucket_.spend(charge(begin, end, units, unit_ns_)); }
    double share() const override { return bucket_.rate(); }

protected:
    virtual void adapt(const Observation&) {}
    void set_share(double share) { bucket_.rate(std::clamp(share, config_.min_share, config_.max_share)); }
    // True once per control window in which new frames arrived.
    bool window_elapsed(const Observation& seen) {
        if (seen.now - window_ < control_window) return false;
        window_ = seen.now;
        if (!seen.foreground.valid) { set_share(config_.min_share); return false; }
        if (!seen.foreground.frame_start) { set_share(config_.max_share); return false; }  // nothing to protect
        if (seen.foreground.frames == frames_) {
            // A queue that never drains hides frame boundaries. That is saturation,
            // so back off instead of holding a share chosen for a lighter load.
            if (seen.foreground.active) set_share(share() * .6);
            return false;
        }
        frames_ = seen.foreground.frames;
        return true;
    }
    PolicyConfig config_;

private:
    Bucket bucket_;
    double unit_ns_ = 0;
    Nanos window_ = 0;
    std::uint64_t frames_ = 0;
};

// Additive increase, multiplicative decrease on the tail of the frame interval.
// Frame limiters and our own sampling move single intervals by up to a
// millisecond, so the share holds still inside a band above the target period.
class Reactive final : public Budgeted {
    using Budgeted::Budgeted;
    void adapt(const Observation& seen) override {
        if (!window_elapsed(seen)) return;
        const double excess_ms = seen.foreground.interval_p95_ns / 1e6 - 1e3 / config_.target_fps;
        if (excess_ms > 1.5) set_share(share() * .6);
        else if (excess_ms < 1.0) set_share(share() + .02);
    }
};

// Regulates the frame's GPU span to 85% of the frame period. Unlike the interval,
// the span reveals contention before a frame limiter starts to miss.
class Pid final : public Budgeted {
    using Budgeted::Budgeted;
    double integral_ = 0, last_ = 0;
    bool started_ = false;
    void adapt(const Observation& seen) override {
        if (!window_elapsed(seen)) return;
        const double error = .85 - seen.foreground.span_p95_ns * config_.target_fps / 1e9;
        const double slope = started_ ? error - last_ : 0;
        last_ = error;
        started_ = true;
        const double proportional = config_.duty + .3 * error + .05 * slope;
        const double next = integral_ + .05 * error;
        // Anti-windup: stop integrating while the output is saturated in the same direction.
        const bool stuck = error > 0 ? proportional + next > config_.max_share : proportional + next < config_.min_share;
        if (!stuck) integral_ = next;
        set_share(proportional + integral_);
    }
};

// Feed-forward: hands out the share the foreground is forecast to leave idle.
class Predictive final : public Budgeted {
public:
    explicit Predictive(const PolicyConfig& c) : Budgeted(c), predictor_(make_predictor(c.predictor)) {}

private:
    std::unique_ptr<Predictor> predictor_;
    std::uint64_t seen_ = 0;
    void adapt(const Observation& seen) override {
        const ForegroundState& f = seen.foreground;
        if (!f.valid) { predictor_->reset(); set_share(config_.min_share); return; }
        if (!f.frame_start) { set_share(config_.max_share); return; }
        const double period = 1e9 / config_.target_fps;
        if (f.active && static_cast<double>(seen.now - f.frame_start) > 2 * period) {
            set_share(config_.min_share);  // saturated: no frame boundaries to learn from
            return;
        }
        if (f.frames == seen_) return;
        seen_ = f.frames;
        predictor_->observe(f.span_last_ns);
        set_share(1 - (predictor_->predict() + config_.margin_ms * 1e6) / period);
    }
};

// Runs units only in the idle gap between two foreground frames, and only when
// they are expected to finish before the next frame is due.
class Gap : public Policy {
public:
    explicit Gap(const PolicyConfig& c) : config_(c), margin_(c.margin_ms * 1e6) {}

    Decision decide(const Observation& seen) override {
        if (seen.units_available <= 0) return {0, poll, "queue empty"};
        const ForegroundState& f = seen.foreground;
        if (!f.valid) return {0, 5'000'000, "no telemetry"};
        if (f.active) return {0, poll, "frame in flight"};
        if (!f.frame_start) return {1, 0, "foreground idle"};
        const double due = static_cast<double>(f.frame_start) + f.period_ns;
        const double left = due - static_cast<double>(seen.now);
        if (f.period_ns > 0 && left > -.5 * f.period_ns) {
            const int units = fit(left - margin_, seen, config_.max_units);
            if (units) return {units, 0, "gap"};
            return {0, poll, "frame due"};
        }
        // No frame for half a period past its due time: paused, minimised or loading.
        // One unit at a time bounds the delay when it resumes.
        return {1, 0, "foreground idle"};
    }

protected:
    PolicyConfig config_;
    double margin_;
};

// Gap plus the two things it lacks: a guard time that learns from collisions,
// and a minimum share so that a foreground without gaps cannot starve inference.
class Hybrid final : public Gap {
public:
    explicit Hybrid(const PolicyConfig& c) : Gap(c), reserve_(c.min_share, c.burst_ms * 1e6) {}

    Decision decide(const Observation& seen) override {
        if (seen.units_available <= 0) return {0, poll, "queue empty"};
        const ForegroundState& f = seen.foreground;
        if (begin_ && f.valid && f.frame_start != judged_ && f.frame_start) {
            // A frame that began while a unit was running had to wait for it.
            const bool collided = f.frame_start >= begin_ && f.frame_start <= end_ + 100'000;
            const double limit = .5 * std::max(f.period_ns, 1e6);
            margin_ = collided ? std::min(limit, margin_ + .25e6)
                               : std::max(config_.margin_ms * 1e6, margin_ - .005e6);
            judged_ = f.frame_start;
        }
        unit_ns_ = seen.unit_ns;
        reserve_.hold(seen.unit_ns);
        const double credit = reserve_.credit(seen.now);
        Decision d = Gap::decide(seen);
        if (!d.units && credit >= std::max(seen.unit_ns, 1.0)) return {1, 0, "minimum share"};
        return d;
    }
    // Gap work also counts towards the minimum share.
    void completed(Nanos begin, Nanos end, int units) override {
        begin_ = begin;
        end_ = end;
        reserve_.spend(std::min(charge(begin, end, units, unit_ns_), std::max(0.0, reserve_.credit(end))));
    }
    double share() const override { return config_.min_share; }

private:
    Bucket reserve_;
    double unit_ns_ = 0;
    Nanos begin_ = 0, end_ = 0, judged_ = 0;
};

}  // namespace

const std::vector<std::string>& policy_names() {
    static const std::vector<std::string> names{"unrestricted", "fixed", "bucket", "reactive",
                                                "pid", "predictive", "deadline", "hybrid"};
    return names;
}

void PolicyConfig::validate() const {
    const auto& names = policy_names();
    if (std::find(names.begin(), names.end(), name) == names.end())
        throw std::invalid_argument("unknown policy: " + name);
    const auto within = [](double v, double low, double high, const char* field) {
        if (!(v >= low && v <= high))
            throw std::invalid_argument(std::string(field) + " must be between " + std::to_string(low) + " and " +
                                        std::to_string(high));
    };
    within(target_fps, 1, 1000, "target_fps");
    within(interval_ms, .05, 10000, "interval_ms");
    within(min_share, 0, 1, "min_share");
    within(max_share, .001, 1, "max_share");
    if (min_share > max_share) throw std::invalid_argument("min_share exceeds max_share");
    within(duty, .001, 1, "duty");
    within(margin_ms, 0, 100, "margin_ms");
    within(burst_ms, .1, 100, "burst_ms");
    within(max_units, 1, 1024, "max_units");
    make_predictor(predictor);
}

std::unique_ptr<Policy> make_policy(const PolicyConfig& c) {
    c.validate();
    if (c.name == "unrestricted") return std::make_unique<Unrestricted>(c);
    if (c.name == "fixed") return std::make_unique<Fixed>(c);
    if (c.name == "bucket") return std::make_unique<Budgeted>(c);
    if (c.name == "reactive") return std::make_unique<Reactive>(c);
    if (c.name == "pid") return std::make_unique<Pid>(c);
    if (c.name == "predictive") return std::make_unique<Predictive>(c);
    if (c.name == "deadline") return std::make_unique<Gap>(c);
    return std::make_unique<Hybrid>(c);
}

}  // namespace frameshift
