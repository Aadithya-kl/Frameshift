#include "frameshift/tracker.hpp"

#include <utility>

namespace frameshift {

FrameTracker::FrameTracker(Nanos merge_gap, size_t history)
    : merge_gap_(merge_gap), intervals_(history), spans_(history) {}

void FrameTracker::invalidate() {
    intervals_.clear();
    spans_.clear();
    state_ = {};
    pending_ = false;
    last_submitted_ = 0;
}

void FrameTracker::finish_pending() {
    pending_ = false;
    ++state_.frames;
    state_.span_last_ns = static_cast<double>(state_.frame_end - state_.frame_start);
    spans_.add(state_.span_last_ns);
    state_.span_p95_ns = spans_.quantile(.95);
    if (finished_.size() == 4096) finished_.pop_front();
    finished_.push_back({state_.frame_start, state_.frame_end});
}

void FrameTracker::update(Nanos now, std::uint64_t submitted, std::uint64_t completed) {
    if (state_.valid && submitted < last_submitted_) invalidate();  // counter reset
    const bool first = !state_.valid;
    const bool busy = submitted != completed;
    // Work that was both submitted and finished since the last sample is still a frame.
    const bool unseen = !first && !busy && !state_.active && submitted != last_submitted_;
    state_.valid = true;
    const Nanos previous = state_.sampled_at;
    state_.sampled_at = now;
    last_submitted_ = submitted;
    if (first) {
        state_.active = busy;
        if (busy) state_.frame_start = now;
        return;
    }
    if (pending_ && now - state_.frame_end > merge_gap_ && !unseen && !busy) finish_pending();
    if ((busy && !state_.active) || unseen) {
        const Nanos start = unseen ? previous : now;
        if (pending_ && start - state_.frame_end <= merge_gap_) {
            pending_ = false;  // the same frame continues
        } else {
            if (pending_) finish_pending();
            if (state_.frame_start) {
                intervals_.add(static_cast<double>(start - state_.frame_start));
                state_.period_ns = intervals_.quantile(.1);
                state_.interval_p95_ns = intervals_.quantile(.95);
            }
            state_.frame_start = start;
        }
    }
    if ((!busy && state_.active) || unseen) {
        state_.frame_end = now;
        pending_ = true;
    }
    state_.active = busy;
}

std::deque<FrameSpan> FrameTracker::take_finished() { return std::exchange(finished_, {}); }

}  // namespace frameshift
