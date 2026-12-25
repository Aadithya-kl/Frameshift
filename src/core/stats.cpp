#include "frameshift/stats.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace frameshift {

double quantile(std::vector<double> values, double q) {
    if (values.empty()) throw std::invalid_argument("quantile of an empty sample");
    if (!(q >= 0 && q <= 1)) throw std::invalid_argument("quantile outside [0, 1]");
    const double rank = q * static_cast<double>(values.size() - 1);
    const auto low = static_cast<size_t>(rank);
    const auto at = values.begin() + static_cast<std::ptrdiff_t>(low);
    std::nth_element(values.begin(), at, values.end());
    if (low + 1 == values.size()) return *at;
    const double next = *std::min_element(at + 1, values.end());
    return *at + (rank - static_cast<double>(low)) * (next - *at);
}

Rolling::Rolling(size_t capacity) : capacity_(capacity) {
    if (!capacity) throw std::invalid_argument("history capacity must be positive");
    values_.reserve(capacity);
}

void Rolling::add(double value) {
    if (values_.size() < capacity_) values_.push_back(value);
    else values_[next_] = value;
    next_ = (next_ + 1) % capacity_;
}

void Rolling::clear() {
    values_.clear();
    next_ = 0;
}

double Rolling::mean() const {
    if (values_.empty()) throw std::invalid_argument("mean of an empty sample");
    return std::accumulate(values_.begin(), values_.end(), 0.0) / static_cast<double>(values_.size());
}

}  // namespace frameshift
