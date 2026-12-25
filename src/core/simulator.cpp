#include "frameshift/simulator.hpp"

#include <algorithm>
#include <random>
#include <stdexcept>
#include <string>

#include "frameshift/unit_cost.hpp"

namespace frameshift {

SimulationResult simulate(const PolicyConfig& policy_config, const SimulationConfig& c) {
    // Validate before converting to nanoseconds or constructing the jitter distribution.
    const auto range = [](double value, double low, double high, const char* name) {
        if (!(value >= low && value <= high))
            throw std::invalid_argument(std::string("invalid simulation ") + name);
    };
    range(c.seconds, 1e-9, 3600, "duration (must be 1 ns to 3600 s)");
    if (c.fps_limit != 0) range(c.fps_limit, 1.0 / 3600, 1e9, "fps limit");
    range(c.pause_from, 0, 3600, "pause start");
    range(c.pause_until, c.pause_from, 3600, "pause end");
    range(c.poll_delay_ms, 0, 3.6e6, "poll delay");
    range(c.assumed_unit_ms, 0, 3.6e6, "initial unit estimate");
    range(c.unit_ms, 1e-6, 3.6e6, "unit duration");
    range(c.unit_jitter, 0, 1, "unit jitter");
    if (c.unit_ms * (1 - c.unit_jitter) < 1e-6)
        throw std::invalid_argument("simulation jitter permits units shorter than 1 ns");
    if (c.render_ms.empty()) throw std::invalid_argument("empty simulation trace");
    for (double ms : c.render_ms) range(ms, 1e-6, 3.6e6, "frame duration");
    const auto policy = make_policy(policy_config);
    std::mt19937 random(c.seed);
    const auto to_ns = [](double ms) { return static_cast<Nanos>(ms * 1e6); };
    constexpr Nanos start = 1;  // zero is the tracker sentinel for a missing timestamp
    const auto timestamp = [](double seconds) { return start + static_cast<Nanos>(seconds * 1e9); };
    const Nanos stop = timestamp(c.seconds);
    const Nanos period = c.fps_limit > 0 ? to_ns(1e3 / c.fps_limit) : 0;
    const Nanos paused = timestamp(c.pause_from), resumed = timestamp(c.pause_until);

    SimulationResult result;
    FrameTracker tracker;
    UnitCost cost(1);
    if (c.assumed_unit_ms > 0) cost.add(0, 1, c.assumed_unit_ms * 1e6);
    size_t frame = 0;
    std::uint64_t submitted = 0;
    Nanos now = start;
    Nanos frame_start = now, frame_end = 0, last_start = 0;  // the next or current frame
    bool rendering = false;
    Nanos last_unit = now;
    Nanos busy = 0;
    // Bound both retained frame history and CPU work for extreme configurations.
    int events = 0;
    const auto tick = [&] {
        if (++events > 10'000'000) throw std::invalid_argument("simulation event limit exceeded");
    };

    // Advance the foreground to `t`. `gpu_free` is when a unit that is already
    // running releases the GPU: a frame that starts before then has to wait.
    const auto advance = [&](Nanos t, Nanos gpu_free) {
        for (;;) {
            if (!rendering) {
                if (frame_start >= paused && frame_start < resumed) frame_start = resumed;
                if (frame_start > t || frame_start >= stop) return;
                if (frame >= 1'000'000) throw std::invalid_argument("simulation frame limit exceeded");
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
        tick();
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
            if (cursor >= stop) break;
            tick();
            const double noise = std::uniform_real_distribution<>(-c.unit_jitter, c.unit_jitter)(random);
            const Nanos length = to_ns(c.unit_ms * (1 + noise));
            busy += std::min(length, stop - cursor);
            cursor += length;
            if (cursor > stop) break;
            ++result.units;
            result.longest_stall_ms = std::max(result.longest_stall_ms, static_cast<double>(cursor - last_unit) / 1e6);
            last_unit = cursor;
        }
        advance(std::min(cursor, stop), cursor);
        if (cursor >= stop) break;
        now = cursor;
        cost.add(0, decision.units, static_cast<double>(now - begin), was_rendering || rendering || last_start >= begin);
        policy->completed(begin, now, decision.units);
        now += to_ns(c.poll_delay_ms);
    }
    advance(stop, 0);  // a policy wait may have skipped the last foreground frames
    result.longest_stall_ms = std::max(result.longest_stall_ms, static_cast<double>(stop - last_unit) / 1e6);
    result.inference_share = static_cast<double>(busy) / static_cast<double>(stop - start);
    return result;
}

}  // namespace frameshift
