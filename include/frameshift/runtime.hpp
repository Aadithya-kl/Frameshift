#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "frameshift/backend.hpp"
#include "frameshift/monitor.hpp"
#include "frameshift/policy.hpp"

namespace frameshift {

struct UnitRecord {
    Nanos begin, end;
    int first_kind, units;
};

struct RunMetrics {
    double seconds = 0;
    long units = 0, tokens = 0, frames = 0;
    double gpu_share = 0;        // time with a unit outstanding / wall time
    double cpu_share = 0;        // of one logical processor, whole process
    double first_token_ms = 0;   // of the latest reply, 0 until a token exists
    std::vector<double> token_gaps_ms;    // within replies; bounded, newest kept
    std::vector<double> frame_intervals_ms, frame_spans_ms;  // observed from outside, bounded
};

// Everything another thread may ask of a running scheduler.
struct Controls {
    std::atomic<bool> stop{false}, paused{false};
};

struct RunHooks {
    // Called when the backend has no work left. Return true after giving it more, or
    // after waiting a moment for some to arrive; return false to end the run.
    std::function<bool()> refill;
    std::function<void(const GeneratedToken&)> token;
    // Called a few times per second from the scheduling thread. May return a new
    // policy, which replaces the current one between two units.
    std::function<std::unique_ptr<Policy>(const RunMetrics&, const ForegroundState&, const Decision&, double share)> tick;
};

struct RunLimits {
    double seconds = 0;       // 0: until the backend has no work left
    bool record_units = false;
};

// Runs one backend under one policy on the calling thread.
class Runtime {
public:
    Runtime(Backend& backend, ForegroundMonitor& monitor, UnitCost& cost)
        : backend_(backend), monitor_(monitor), cost_(cost) {}
    RunMetrics run(std::unique_ptr<Policy> policy, const RunLimits& limits, Controls& controls, const RunHooks& hooks);
    const std::vector<UnitRecord>& records() const { return records_; }

private:
    Backend& backend_;
    ForegroundMonitor& monitor_;
    UnitCost& cost_;
    std::vector<UnitRecord> records_;
};

}  // namespace frameshift
