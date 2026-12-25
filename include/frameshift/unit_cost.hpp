#pragma once

#include <algorithm>
#include <vector>

#include "frameshift/stats.hpp"

namespace frameshift {

// Running cost estimate per kind of work unit. Kinds repeat cyclically, as the
// layer groups of a transformer do. The estimate is a high quantile: a unit that
// runs long hurts a frame, one that runs short only wastes a little idle time.
class UnitCost {
public:
    explicit UnitCost(int kinds) : history_(static_cast<size_t>(kinds), Rolling(32)), waiting_(static_cast<size_t>(kinds)) {}
    double estimate(int kind) const {
        const Rolling& h = history_[static_cast<size_t>(kind) % history_.size()];
        return h.empty() ? 0 : h.quantile(.9);
    }
    // Units submitted together are timed as one span, which is divided in
    // proportion to what each kind was expected to take. A contended span also
    // contains time spent waiting for the foreground, so it says nothing about
    // cost, unless it is shorter than the estimate: then the estimate was wrong.
    // Waiting only ever adds time, so if even the shortest of many contended
    // spans in a row exceeds the estimate, the work itself has become slower.
    void add(int first, int units, double nanoseconds, bool contended = false) {
        std::vector<double> parts;
        double total = 0;
        for (int i = 0; i < units; ++i) {
            parts.push_back(estimate(first + i));
            total += parts.back();
        }
        for (int i = 0; i < units; ++i) {
            const size_t kind = static_cast<size_t>(first + i) % history_.size();
            double value = nanoseconds * (total > 0 ? parts[static_cast<size_t>(i)] / total : 1.0 / units);
            Contended& w = waiting_[kind];
            if (contended && total > 0 && nanoseconds >= total) {
                w.shortest = w.count ? std::min(w.shortest, value) : value;
                if (++w.count < 32) continue;
                value = w.shortest;
            }
            if (contended) history_[kind].clear();
            history_[kind].add(value);
            w = {};
        }
    }

private:
    struct Contended { double shortest = 0; int count = 0; };
    std::vector<Rolling> history_;
    std::vector<Contended> waiting_;
};

}  // namespace frameshift
