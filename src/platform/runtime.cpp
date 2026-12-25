#include "frameshift/runtime.hpp"

#include <algorithm>

namespace frameshift {
namespace {

constexpr size_t history = 1 << 16;
constexpr Nanos tick_period = 200'000'000;
constexpr Nanos longest_wait = 20'000'000;

void keep(std::vector<double>& values, double value) {
    if (values.size() == history) values.erase(values.begin(), values.begin() + history / 2);
    values.push_back(value);
}

}  // namespace

RunMetrics Runtime::run(std::unique_ptr<Policy> policy, const RunLimits& limits, Controls& controls, const RunHooks& hooks) {
    RunMetrics m;
    records_.clear();
    Sleeper sleeper;
    auto* language = dynamic_cast<LanguageBackend*>(&backend_);
    const Nanos started = clock_ns();
    const double cpu_before = process_cpu_seconds();
    bool worked = false;  // since the last tick
    Nanos busy = 0, last_tick = started, last_frame = 0;
    Nanos asked = started, last_token = 0;  // of the current reply; 0: no token yet
    Decision decision;
    ForegroundState foreground;
    monitor_.take_frames();

    const auto refresh = [&](Nanos now) {
        m.seconds = static_cast<double>(now - started) / 1e9;
        m.gpu_share = static_cast<double>(busy) / static_cast<double>(std::max<Nanos>(1, now - started));
        m.cpu_share = (process_cpu_seconds() - cpu_before) / std::max(1e-9, m.seconds);
        for (const FrameSpan& f : monitor_.take_frames()) {
            ++m.frames;
            keep(m.frame_spans_ms, static_cast<double>(f.end - f.start) / 1e6);
            if (last_frame) keep(m.frame_intervals_ms, static_cast<double>(f.start - last_frame) / 1e6);
            last_frame = f.start;
        }
    };

    while (!controls.stop) {
        Nanos now = clock_ns();
        if (limits.seconds > 0 && static_cast<double>(now - started) >= limits.seconds * 1e9) break;
        const int available = backend_.units_available();
        // Also tick when a reply ends, so that viewers get its final numbers.
        if (hooks.tick && (now - last_tick >= tick_period || (!available && worked))) {
            last_tick = now;
            worked = false;
            refresh(now);
            if (auto next = hooks.tick(m, foreground, decision, policy->share())) policy = std::move(next);
        }
        if (!available) {
            if (!hooks.refill || !hooks.refill()) break;
            if (backend_.units_available()) {
                asked = clock_ns();
                last_token = 0;
            }
            continue;
        }
        if (controls.paused) {
            decision = {0, longest_wait, "paused"};
            sleeper.sleep(longest_wait);
            continue;
        }
        foreground = monitor_.sample_now();
        const int kind = backend_.next_kind();
        now = clock_ns();
        decision = policy->decide({now, foreground, cost_.estimate(kind), available});
        const int units = std::min(decision.units, available);
        if (units <= 0) {
            sleeper.sleep(std::clamp<Nanos>(decision.wait, 1000, longest_wait));
            continue;
        }
        const Nanos begin = clock_ns();
        backend_.run(units);
        const Nanos end = clock_ns();
        policy->completed(begin, end, units);
        const ForegroundState after = monitor_.sample_now();
        const bool contended = foreground.active || after.active || after.frame_start >= begin;
        cost_.add(kind, units, static_cast<double>(end - begin), contended);
        worked = true;
        busy += end - begin;
        m.units += units;
        if (limits.record_units && records_.size() < (1u << 22)) records_.push_back({begin, end, kind, units});
        if (GeneratedToken token; language && language->take_token(token)) {
            ++m.tokens;
            if (!last_token) m.first_token_ms = static_cast<double>(end - asked) / 1e6;
            else keep(m.token_gaps_ms, static_cast<double>(end - last_token) / 1e6);
            last_token = end;
            if (hooks.token) hooks.token(token);
        }
    }
    refresh(clock_ns());
    return m;
}

}  // namespace frameshift
