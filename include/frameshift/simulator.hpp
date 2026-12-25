#pragma once

#include <vector>

#include "frameshift/policy.hpp"

namespace frameshift {

// Deterministic model used to test policy logic without a GPU. The GPU serves
// one job at a time without preemption, which is simpler than Windows really is:
// simulated numbers show whether a policy behaves, not how fast hardware will be.
struct SimulationConfig {
    std::vector<double> render_ms;  // GPU cost of successive frames, repeated as needed
    double fps_limit = 60;          // 0: the next frame starts when the last one ends
    double seconds = 5;
    double unit_ms = .4;
    double unit_jitter = .1;        // uniform, relative
    double assumed_unit_ms = 0;     // initial cost estimate, 0: none
    double poll_delay_ms = .05;
    unsigned seed = 1;
    bool telemetry = true;
    double pause_from = 0, pause_until = 0;  // seconds without foreground frames
};

struct SimulationResult {
    std::vector<double> response_ms;  // frame start to completion
    std::vector<double> interval_ms;
    double inference_share = 0;       // GPU time spent on units / wall time
    double longest_stall_ms = 0;      // longest time without a completed unit
    long units = 0;
    std::vector<double> shares;       // policy share target at each frame
};

SimulationResult simulate(const PolicyConfig& policy, const SimulationConfig& config);

}  // namespace frameshift
