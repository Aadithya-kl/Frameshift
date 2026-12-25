#pragma once

#include <memory>
#include <string>
#include <vector>

#include "frameshift/tracker.hpp"

namespace frameshift {

struct PolicyConfig {
    std::string name = "hybrid";
    double target_fps = 60;
    double interval_ms = 4;        // fixed: time between unit starts
    double duty = .3;              // bucket: GPU time share; start value for feedback policies
    double min_share = .02;        // progress guarantee of hybrid and the feedback policies
    double max_share = .95;        // ceiling of the feedback policies
    double margin_ms = .5;         // deadline, hybrid: guard time before the expected frame
    double burst_ms = 2;           // bucket depth
    int max_units = 4;             // most units submitted between two looks at the foreground
    std::string predictor = "ewma";  // predictive

    void validate() const;  // throws std::invalid_argument naming the bad field
};

struct Observation {
    Nanos now = 0;
    ForegroundState foreground;
    double unit_ns = 0;      // cautious estimate for the next unit
    int units_available = 0; // units left before the backend needs the host
};

struct Decision {
    int units = 0;       // 0: do not submit
    Nanos wait = 0;      // suggested time before asking again when units == 0
    const char* reason = "";
};

// Policies are single-threaded and deterministic: time only enters through
// Observation::now, so the simulator and the runtime execute the same code.
class Policy {
public:
    virtual ~Policy() = default;
    virtual Decision decide(const Observation& seen) = 0;
    virtual void completed(Nanos begin, Nanos end, int units) { (void)begin; (void)end; (void)units; }
    virtual double share() const { return -1; }  // current GPU share target, -1 if the policy has none
};

std::unique_ptr<Policy> make_policy(const PolicyConfig& config);
const std::vector<std::string>& policy_names();

}  // namespace frameshift
