#include "frameshift/monitor.hpp"

#include <algorithm>

namespace frameshift {

namespace {
constexpr Nanos search_period = 250'000'000;
constexpr size_t frame_limit = 1 << 16;
}

ForegroundMonitor::ForegroundMonitor(const Adapter& adapter, Target target, Nanos period)
    : target_(std::move(target)), period_(period), counters_(adapter) {
    {
        std::lock_guard lock(mutex_);
        locate();
        sample();
    }
    thread_ = std::thread([this] { loop(); });
}

ForegroundMonitor::~ForegroundMonitor() {
    stop_ = true;
    thread_.join();
}

void ForegroundMonitor::locate() {
    std::uint32_t wanted = target_.pid;
    if (!target_.process.empty()) wanted = counters_.alive() ? pid_.load() : find_process(target_.process);
    else if (target_.follow_focus) wanted = focused_process();
    if (wanted == pid_ && (wanted == 0 || counters_.alive())) return;
    tracker_.invalidate();
    counters_.close();
    const auto access = wanted ? counters_.open(wanted) : QueueCounters::Access::gone;
    denied_ = access == QueueCounters::Access::denied;
    pid_ = access == QueueCounters::Access::ready ? wanted : 0;
}

void ForegroundMonitor::sample() {
    ++samples_;
    const Nanos now = clock_ns();
    if (!pid_) {
        // Nothing to protect. This differs from losing the counters of a live process.
        state_ = {};
        state_.valid = !denied_;
        state_.sampled_at = now;
        return;
    }
    const auto reading = counters_.read();
    if (!reading) {
        tracker_.invalidate();
        if (!counters_.alive()) pid_ = 0;
    } else {
        tracker_.update(now, reading->submitted, reading->completed);
        for (const FrameSpan& frame : tracker_.take_finished())
            if (frames_.size() < frame_limit) frames_.push_back(frame);
    }
    state_ = tracker_.state();
}

ForegroundState ForegroundMonitor::sample_now() {
    std::lock_guard lock(mutex_);
    sample();
    return state_;
}

std::vector<FrameSpan> ForegroundMonitor::take_frames() {
    std::lock_guard lock(mutex_);
    return std::exchange(frames_, {});
}

void ForegroundMonitor::loop() {
    Sleeper sleeper;
    Nanos searched = clock_ns();
    while (!stop_) {
        sleeper.sleep(period_);
        std::lock_guard lock(mutex_);
        if (const Nanos now = clock_ns(); now - searched > search_period) {
            searched = now;
            locate();
        }
        sample();
    }
}

}  // namespace frameshift
