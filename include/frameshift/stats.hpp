#pragma once

#include <cstddef>
#include <vector>

namespace frameshift {

// Linear interpolation between closest ranks (the NumPy default). Throws on an
// empty input: callers must represent "no data" themselves.
double quantile(std::vector<double> values, double q);

// Fixed-capacity history. Old samples are overwritten.
class Rolling {
public:
    explicit Rolling(size_t capacity);
    void add(double value);
    void clear();
    size_t size() const { return values_.size(); }
    bool empty() const { return values_.empty(); }
    double quantile(double q) const { return frameshift::quantile(values_, q); }
    double mean() const;

private:
    size_t capacity_, next_ = 0;
    std::vector<double> values_;
};

}  // namespace frameshift
