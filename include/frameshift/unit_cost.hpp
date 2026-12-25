#pragma once

#include <vector>

#include "frameshift/stats.hpp"

namespace frameshift {

// Running cost estimate per kind of work unit. Kinds repeat cyclically, as the
// layer groups of a transformer do. The estimate is a high quantile: a unit that
// runs long hurts a frame, one that runs short only wastes a little idle time.
class UnitCost {
public:
    explicit UnitCost(int kinds) : history_(static_cast<size_t>(kinds), Rolling(32)) {}
    double estimate(int kind) const {
        const Rolling& h = history_[static_cast<size_t>(kind) % history_.size()];
        return h.empty() ? 0 : h.quantile(.9);
    }
    // Units submitted together are timed as one span, which is divided in
    // proportion to what each kind was expected to take.
    void add(int first, int units, double nanoseconds) {
        std::vector<double> parts;
        double total = 0;
        for (int i = 0; i < units; ++i) {
            parts.push_back(estimate(first + i));
            total += parts.back();
        }
        for (int i = 0; i < units; ++i) {
            const double part = total > 0 ? parts[static_cast<size_t>(i)] / total : 1.0 / units;
            history_[static_cast<size_t>(first + i) % history_.size()].add(nanoseconds * part);
        }
    }

private:
    std::vector<Rolling> history_;
};

}  // namespace frameshift
