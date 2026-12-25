#pragma once

#include <cstdint>
#include <deque>

#include "frameshift/stats.hpp"

namespace frameshift {

using Nanos = std::int64_t;

// One foreground frame as seen from outside: the span during which the process
// had render packets queued or executing. Presentation is not observed.
struct FrameSpan {
    Nanos start = 0, end = 0;
};

struct ForegroundState {
    bool valid = false;         // counters are readable and recent
    bool active = false;        // foreground render work is queued or executing
    Nanos sampled_at = 0;
    Nanos frame_start = 0;      // start of the current or latest frame, 0 if none
    Nanos frame_end = 0;        // end of the latest finished frame, 0 if none
    double period_ns = 0;       // cautious (low) estimate of start-to-start time, 0 if unknown
    double interval_p95_ns = 0; // recent tail of start-to-start time, 0 if unknown
    double span_p95_ns = 0;     // recent tail of start-to-end time, 0 if unknown
    double span_last_ns = 0;
    std::uint64_t frames = 0;
};

// Turns cumulative submitted/completed packet counts into frames. Busy periods
// separated by less than merge_gap belong to the same frame. An application that
// never lets its queue drain yields one long span, so period stays unknown.
class FrameTracker {
public:
    explicit FrameTracker(Nanos merge_gap = 300'000, size_t history = 32);
    void update(Nanos now, std::uint64_t submitted, std::uint64_t completed);
    void invalidate();  // telemetry lost, or a different process: forget everything
    const ForegroundState& state() const { return state_; }
    std::deque<FrameSpan> take_finished();

private:
    void finish_pending();
    Nanos merge_gap_;
    Rolling intervals_, spans_;
    ForegroundState state_;
    bool pending_ = false;  // drained, but may still continue within merge_gap
    std::uint64_t last_submitted_ = 0;
    std::deque<FrameSpan> finished_;
};

}  // namespace frameshift
