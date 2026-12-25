#include "frameshift/simulator.hpp"

#include <algorithm>
#include <random>
#include <stdexcept>

#include "frameshift/unit_cost.hpp"

namespace frameshift {

SimulationResult simulate(const PolicyConfig& policy_config, const SimulationConfig& c) {
    if (c.render_ms.empty() || c.seconds <= 0 || c.unit_ms <= 0) throw std::invalid_argument("invalid simulation");
    const auto policy = make_policy(policy_config);
    std::mt19937 random(c.seed);
    const auto to_ns = [](double ms) { return static_cast<Nanos>(ms * 1e6); };
    const Nanos stop = to_ns(c.seconds * 1e3);
    const Nanos period = c.fps_limit > 0 ? to_ns(1e3 / c.fps_limit) : 0;
    const Nanos paused = to_ns(c.pause_from * 1e3), resumed = to_ns(c.pause_until * 1e3);

    SimulationResult result;
    FrameTracker tracker;
    UnitCost cost(1);
    if (c.assumed_unit_ms > 0) cost.add(0, 1, c.assumed_unit_ms * 1e6);
    size_t frame = 0;
    std::uint64_t submitted = 0;
    Nanos now = 1'000'000;
    Nanos frame_start = now, frame_end = 0, last_start = 0;  // the next or current frame
    bool rendering = false;
    Nanos last_unit = now;
    double busy = 0;

    // Advance the foreground to `t`. `gpu_free` is when a unit that is already
    // running releases the GPU: a frame that starts before then has to wait.
    const auto advance = [&](Nanos t, Nanos gpu_free) {
        for (;;) {
            if (!rendering) {
                if (frame_start >= paused && frame_start < resumed) frame_start = resumed;
                if (frame_start > t) return;
                const Nanos cost = to_ns(c.render_ms[frame++ % c.render_ms.size()]);
                frame_end = std::max(frame_start, gpu_free) + cost;
                rendering = true;
                ++submitted;
                if (last_start) result.interval_ms.push_back(static_cast<double>(frame_start - last_start) / 1e6);
                last_start = frame_start;
                result.shares.push_back(policy->share());
                if (c.telemetry) tracker.update(frame_start, submitted, submitted - 1);
            }
            if (frame_end > t) return;
            rendering = false;
            result.response_ms.push_back(static_cast<double>(frame_end - frame_start) / 1e6);
            if (c.telemetry) tracker.update(frame_end, submitted, submitted);
            // Uncapped applications still spend a little CPU time between frames.
            frame_start = period ? std::max(frame_start + period, frame_end) : frame_end + 400'000;
        }
    };

    while (now < stop) {
        advance(now, 0);
        if (c.telemetry) tracker.update(now, submitted, submitted - (rendering ? 1 : 0));
        Observation seen{now, tracker.state(), cost.estimate(0), 1 << 20};
        const Decision decision = policy->decide(seen);
        if (!decision.units) {
            now += std::max<Nanos>(decision.wait, to_ns(c.poll_delay_ms));
            continue;
        }
        const Nanos begin = now;
        const bool was_rendering = rendering;
        Nanos cursor = rendering ? frame_end : now;  // queue behind a frame that is already running
        for (int i = 0; i < decision.units; ++i) {
            const double noise = std::uniform_real_distribution<>(-c.unit_jitter, c.unit_jitter)(random);
            const Nanos length = to_ns(c.unit_ms * (1 + noise));
            busy += static_cast<double>(length);
            cursor += length;
        }
        advance(cursor, cursor);
        now = cursor;
        cost.add(0, decision.units, static_cast<double>(now - begin), was_rendering || rendering || last_start >= begin);
        result.units += decision.units;
        policy->completed(begin, now, decision.units);
        result.longest_stall_ms = std::max(result.longest_stall_ms, static_cast<double>(now - last_unit) / 1e6);
        last_unit = now;
        now += to_ns(c.poll_delay_ms);
    }
    result.longest_stall_ms = std::max(result.longest_stall_ms, static_cast<double>(stop - last_unit) / 1e6);
    result.inference_share = busy / static_cast<double>(stop);
    return result;
}

}  // namespace frameshift
