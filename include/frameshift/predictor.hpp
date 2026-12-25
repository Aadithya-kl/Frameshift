#pragma once

#include <memory>
#include <string>
#include <vector>

namespace frameshift {

// One-step-ahead forecasting of a scalar series.
class Predictor {
public:
    virtual ~Predictor() = default;
    virtual void observe(double value) = 0;
    virtual double predict() const = 0;  // 0 before the first observation
    virtual void reset() = 0;
};

// last, mean, ewma, holt, quantile, ar1, kalman. Throws on an unknown name.
std::unique_ptr<Predictor> make_predictor(const std::string& name);
const std::vector<std::string>& predictor_names();

}  // namespace frameshift
