#include <cmath>
#include <cstdio>

#include "session.hpp"

using namespace frameshift;

Adapter choose_adapter(const Settings& s) {
    for (const Adapter& a : list_adapters())
        if (a.name.find(s.adapter) != std::string::npos) return a;
    throw std::runtime_error("no graphics adapter matches '" + s.adapter + "'");
}

Target choose_target(const Settings& s) { return {s.pid, s.process, !s.pid && s.process.empty()}; }

std::string json_number(double value, bool known) {
    char text[40] = "null";
    if (known && std::isfinite(value)) std::snprintf(text, sizeof text, "%.4f", value);
    return text;
}

std::string json_quantile(const std::vector<double>& v, double q) {
    return v.empty() ? "null" : json_number(quantile(v, q));
}
