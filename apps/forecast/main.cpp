// Replays a series through every predictor, for benchmarks/predictors.py.
// Reads numbers from standard input. Writes a CSV with one column per predictor;
// each row holds the forecasts made before the value on that row was revealed.
#include <chrono>
#include <cstdio>
#include <iostream>
#include <vector>

#include "frameshift/predictor.hpp"

int main() {
    using namespace frameshift;
    std::vector<double> series;
    for (double value; std::cin >> value;) series.push_back(value);
    if (!std::cin.eof() || series.empty()) {
        std::fprintf(stderr, "fs_forecast: expected numbers on standard input\n");
        return 2;
    }
    std::vector<std::vector<double>> forecasts;
    for (const auto& name : predictor_names()) {
        const auto predictor = make_predictor(name);
        auto& column = forecasts.emplace_back();
        column.reserve(series.size());
        const auto begin = std::chrono::steady_clock::now();
        for (const double value : series) {
            column.push_back(predictor->predict());
            predictor->observe(value);
        }
        const std::chrono::duration<double, std::nano> time = std::chrono::steady_clock::now() - begin;
        std::fprintf(stderr, "%s %.1f\n", name.c_str(), time.count() / static_cast<double>(series.size()));  // ns per step
    }
    for (size_t i = 0; i < predictor_names().size(); ++i) std::printf("%s%s", i ? "," : "", predictor_names()[i].c_str());
    std::printf("\n");
    for (size_t row = 0; row < series.size(); ++row) {
        for (size_t i = 0; i < forecasts.size(); ++i) std::printf("%s%.6g", i ? "," : "", forecasts[i][row]);
        std::printf("\n");
    }
}
