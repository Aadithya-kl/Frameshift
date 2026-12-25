#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "frameshift/platform.hpp"

namespace frameshift {

struct Target {
    std::uint32_t pid = 0;      // exact process, or
    std::string process;        // executable name, or
    bool follow_focus = false;  // whichever application has the focused window
};

// Owns a sampling thread. The thread and the callers of sample_now() share the
// tracker under one mutex; every other member is immutable after construction.
class ForegroundMonitor {
public:
    ForegroundMonitor(const Adapter& adapter, Target target, Nanos period = 500'000);
    ~ForegroundMonitor();
    ForegroundMonitor(const ForegroundMonitor&) = delete;
    ForegroundMonitor& operator=(const ForegroundMonitor&) = delete;

    ForegroundState sample_now();       // fresh reading, a few microseconds
    std::vector<FrameSpan> take_frames();  // finished frames since the last call
    std::uint32_t pid() const { return pid_.load(); }
    // True when Windows refuses to let us observe the target. Policies then see
    // invalid telemetry and fall back to their minimum share.
    bool denied() const { return denied_.load(); }
    std::uint64_t samples() const { return samples_.load(); }

private:
    void loop();
    void locate();   // finds or re-finds the target process; caller holds the mutex
    void sample();   // caller holds the mutex
    Target target_;
    Nanos period_;
    std::mutex mutex_;
    QueueCounters counters_;
    FrameTracker tracker_;
    ForegroundState state_;
    std::vector<FrameSpan> frames_;
    std::atomic<std::uint32_t> pid_{0};
    std::atomic<std::uint64_t> samples_{0};
    std::atomic<bool> stop_{false}, denied_{false};
    std::thread thread_;
};

}  // namespace frameshift
