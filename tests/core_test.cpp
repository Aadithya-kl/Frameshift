#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

#include "check.hpp"
#include "frameshift/config.hpp"
#include "frameshift/predictor.hpp"
#include "frameshift/simulator.hpp"
#include "frameshift/unit_cost.hpp"

using namespace frameshift;

namespace {
constexpr Nanos ms = 1'000'000;
PolicyConfig named(const char* name) { PolicyConfig c; c.name = name; return c; }
SimulationConfig steady(double render) { SimulationConfig c; c.render_ms = {render}; return c; }
double p99(const SimulationResult& r) { return quantile(r.response_ms, .99); }
}  // namespace

TEST("quantile interpolates and rejects empty input") {
    CHECK(quantile({4, 1, 3, 2}, .5) == 2.5);
    CHECK(quantile({7}, .99) == 7);
    CHECK(quantile({1, 2}, 1) == 2);
    CHECK_THROWS(quantile({}, .5));
    CHECK_THROWS(quantile({1}, 1.1));
}

TEST("rolling history is bounded") {
    Rolling r(3);
    for (int i = 0; i < 10; ++i) r.add(i);
    CHECK(r.size() == 3);
    CHECK(r.mean() == 8);
    CHECK_THROWS(Rolling(0));
}

TEST("tracker measures spans and intervals") {
    FrameTracker t;
    std::uint64_t n = 5;
    t.update(1 * ms, n, n);
    for (int i = 0; i < 10; ++i) {
        const Nanos start = (10 + 16 * i) * ms;
        t.update(start, n + 1, n);
        t.update(start + 4 * ms, n + 1, n + 1);
        ++n;
        t.update(start + 6 * ms, n, n);
    }
    CHECK(t.state().frames == 10);
    CHECK(t.state().period_ns == 16.0 * ms);
    CHECK(t.state().span_p95_ns == 4.0 * ms);
    CHECK(t.take_finished().size() == 10);
    CHECK(t.take_finished().empty());
}

TEST("tracker merges bursts of one frame") {
    FrameTracker t;
    t.update(1 * ms, 0, 0);
    t.update(2 * ms, 1, 0);
    t.update(3 * ms, 1, 1);
    t.update(3 * ms + 100'000, 2, 1);  // resumes within the merge gap
    t.update(5 * ms, 2, 2);
    t.update(9 * ms, 2, 2);
    CHECK(t.state().frames == 1);
    CHECK(t.state().span_last_ns == 3.0 * ms);
}

TEST("tracker notices frames that fit between two samples") {
    FrameTracker t;
    t.update(1 * ms, 0, 0);
    t.update(5 * ms, 3, 3);
    t.update(9 * ms, 3, 3);
    CHECK(t.state().frames == 1);
}

TEST("tracker recovers from invalidation and counter reset") {
    FrameTracker t;
    t.update(1 * ms, 100, 99);
    t.invalidate();
    CHECK(!t.state().valid);
    t.update(2 * ms, 100, 100);
    CHECK(t.state().valid && t.state().frames == 0);
    t.update(3 * ms, 4, 4);
    CHECK(t.state().frames == 0);
}

TEST("predictors converge on a constant and stay finite") {
    for (const auto& name : predictor_names()) {
        auto p = make_predictor(name);
        CHECK(p->predict() == 0);
        for (int i = 0; i < 200; ++i) p->observe(5);
        CHECK(std::abs(p->predict() - 5) < 1e-6);
        for (int i = 0; i < 200; ++i) p->observe(i % 7);
        CHECK(std::isfinite(p->predict()) && p->predict() >= 0);
        p->reset();
        CHECK(p->predict() == 0);
    }
    CHECK_THROWS(make_predictor("oracle"));
}

TEST("policy configuration rejects bad values") {
    CHECK_THROWS(make_policy(named("magic")));
    const auto broken = [](auto change) { PolicyConfig c; change(c); return c; };
    CHECK_THROWS(broken([](auto& c) { c.target_fps = 0; }).validate());
    CHECK_THROWS(broken([](auto& c) { c.target_fps = NAN; }).validate());
    CHECK_THROWS(broken([](auto& c) { c.min_share = .9; c.max_share = .5; }).validate());
    CHECK_THROWS(broken([](auto& c) { c.max_units = 0; }).validate());
    CHECK_THROWS(broken([](auto& c) { c.predictor = "x"; }).validate());
    for (const auto& name : policy_names()) make_policy(named(name.c_str()));
}

TEST("policies are deterministic in simulation") {
    for (const auto& name : policy_names()) {
        const auto a = simulate(named(name.c_str()), steady(8)), b = simulate(named(name.c_str()), steady(8));
        CHECK(a.units == b.units);
        CHECK(a.response_ms == b.response_ms);
    }
}

TEST("token bucket honours its share") {
    auto c = named("bucket");
    c.duty = .25;
    // Waiting behind a frame must not be charged, or a loaded GPU would shrink the share.
    for (const double render : {.01, 2., 8.}) {
        const double share = simulate(c, steady(render)).inference_share;
        CHECK(share > .2 && share <= .26);
    }
}

TEST("unit cost keeps kinds apart when they run together") {
    UnitCost cost(2);
    CHECK(cost.estimate(0) == 0);
    cost.add(0, 1, 100);
    cost.add(1, 1, 300);
    for (int i = 0; i < 64; ++i) cost.add(0, 2, 800);  // both kinds slow down by the same factor
    CHECK(std::abs(cost.estimate(0) - 200) < 1);
    CHECK(std::abs(cost.estimate(1) - 600) < 1);
}

TEST("fixed interval honours its rate") {
    auto c = named("fixed");
    c.interval_ms = 5;
    CHECK(std::abs(simulate(c, steady(2)).units - 1000) < 30);
}

TEST("gap policies leave a capped foreground almost untouched") {
    for (const char* name : {"deadline", "hybrid"}) {
        const auto r = simulate(named(name), steady(8));
        CHECK(p99(r) < 8.5);
        CHECK(r.inference_share > .3);
    }
    CHECK(p99(simulate(named("unrestricted"), steady(8))) > 9);
}

TEST("hybrid progresses without gaps, deadline does not") {
    auto load = steady(12);
    load.assumed_unit_ms = .4;  // backends calibrate before they are scheduled
    load.fps_limit = 0;
    const auto hybrid = simulate(named("hybrid"), load);
    CHECK(hybrid.inference_share > .012);
    CHECK(hybrid.longest_stall_ms < 150);
    CHECK(simulate(named("deadline"), load).inference_share < hybrid.inference_share);
}

TEST("overload drives feedback policies to their floor") {
    for (const char* name : {"reactive", "pid"}) {
        const auto r = simulate(named(name), steady(16.5));
        CHECK(r.shares.back() < .1);
        CHECK(r.units > 0);
    }
}

TEST("feedback policies recover after a heavy phase") {
    for (const char* name : {"reactive", "pid"}) {
        SimulationConfig load = steady(4);
        load.render_ms.assign(240, 4.0);
        std::fill(load.render_ms.begin(), load.render_ms.begin() + 60, 18.0);
        load.seconds = 4;
        const auto r = simulate(named(name), load);
        CHECK(r.shares[58] < .15);
        CHECK(r.shares.back() > r.shares[58] + .1);
    }
}

TEST("feedback policies settle instead of oscillating") {
    for (const char* name : {"reactive", "pid"}) {
        auto load = steady(6);
        load.seconds = 20;
        const auto r = simulate(named(name), load);
        const std::vector<double> tail(r.shares.end() - 300, r.shares.end());
        CHECK(*std::max_element(tail.begin(), tail.end()) - *std::min_element(tail.begin(), tail.end()) < .35);
    }
}

TEST("lost telemetry falls back to the minimum share") {
    auto load = steady(4);
    load.telemetry = false;
    CHECK(simulate(named("deadline"), load).units == 0);
    for (const char* name : {"hybrid", "reactive", "pid", "predictive"}) {
        const double share = simulate(named(name), load).inference_share;
        CHECK(share > .005 && share < .06);
    }
}

TEST("a paused foreground frees the GPU") {
    auto load = steady(8);
    load.pause_from = 1;
    load.pause_until = 4;
    CHECK(simulate(named("hybrid"), load).inference_share > simulate(named("hybrid"), steady(8)).inference_share + .15);
}

TEST("hybrid recovers from a cost estimate taken under contention") {
    auto load = steady(12);
    load.assumed_unit_ms = 13;  // calibrated while queued behind frames
    CHECK(simulate(named("hybrid"), load).inference_share > .8 * simulate(named("hybrid"), steady(12)).inference_share);
}

TEST("units larger than any gap still run at the minimum share") {
    auto load = steady(8);
    load.unit_ms = 20;
    CHECK(simulate(named("hybrid"), load).units > 0);
}

TEST("fixed intervals start at actual submission, including after stalls") {
    auto config = named("fixed");
    config.interval_ms = 6;
    auto p = make_policy(config);
    Observation o{123456 * ms, {}, 0, 1};
    for (const Nanos delay : {5 * ms, 6 * ms, 100 * ms, 5 * ms}) {
        CHECK(p->decide(o).units == 1);
        o.now += ms;
        const auto early = p->decide(o);
        CHECK(early.units == 0 && early.wait == 5 * ms);
        o.now += delay;
    }
}

TEST("empty queues never consume a scheduling slot") {
    for (const auto& name : policy_names()) {
        auto p = make_policy(named(name.c_str()));
        Observation o{ms, {}, 0, 0};
        o.foreground.valid = true;
        for (int i = 0; i < 2; ++i) {
            const auto empty = p->decide(o);
            CHECK(empty.units == 0 && empty.wait > 0);
            o.now += 2 * ms;
        }
        o.units_available = 1;
        if (name == "fixed") CHECK(p->decide(o).units == 1);
    }
}

TEST("settings reject malformed input") {
    Settings s;
    s.set("target-fps", "120");
    CHECK(s.policy.target_fps == 120);
    for (const char* bad : {"", "abc", "12x", "nan", "inf", "1e999"}) CHECK_THROWS(s.set("target-fps", bad));
    CHECK_THROWS(s.set("max-units", "1.5"));
    CHECK_THROWS(s.set("pid", "-4"));
    CHECK_THROWS(s.set("json", "yes"));
    CHECK_THROWS(s.set("no-such-setting", "1"));
    s.set("policy", "nonsense");
    CHECK_THROWS(s.validate());
    s = {};
    s.set("loop", "true");
    CHECK_THROWS(s.validate());  // would never end
}

TEST("settings files report the offending line") {
    const char* path = "frameshift-settings-test.conf";
    std::ofstream(path) << "# comment\n\n policy = deadline \nprompt = a = b\n";
    Settings s;
    s.load(path);
    CHECK(s.policy.name == "deadline");
    CHECK(s.prompt == "a = b");
    std::ofstream(path) << "policy = pid\nduty = lots\n";
    std::string message;
    try { s.load(path); } catch (const std::invalid_argument& e) { message = e.what(); }
    std::remove(path);
    CHECK(message.find(":2:") != std::string::npos);
    CHECK_THROWS(s.load("no-such-file.conf"));
}

TEST("json strings are escaped") {
    CHECK(json_string("a\"b\\c\n\x01") == "\"a\\\"b\\\\c\\n\\u0001\"");
}

TEST("simulation rejects invalid clocks and non-progressing work") {
    const auto check = [](auto change) {
        auto c = steady(1);
        change(c);
        CHECK_THROWS(simulate(named("fixed"), c));
    };
    check([](auto& c) { c.seconds = NAN; });
    check([](auto& c) { c.seconds = 1e200; });
    check([](auto& c) { c.fps_limit = -1; });
    check([](auto& c) { c.fps_limit = 1e-100; });
    check([](auto& c) { c.poll_delay_ms = -1; });
    check([](auto& c) { c.assumed_unit_ms = INFINITY; });
    check([](auto& c) { c.pause_from = 3; c.pause_until = 1; });
    check([](auto& c) { c.render_ms.push_back(NAN); });
    check([](auto& c) { c.render_ms.push_back(0); });
    check([](auto& c) { c.unit_jitter = -0.1; });
    check([](auto& c) { c.unit_jitter = 1; });
    check([](auto& c) { c.unit_ms = 1e-8; });
}

TEST("simulation clips a batch and counts completed units only") {
    auto c = steady(1);
    c.unit_ms = 2;
    c.unit_jitter = 0;
    c.seconds = .006;
    const auto r = simulate(named("unrestricted"), c);
    CHECK(r.units == 2);
    CHECK(std::abs(r.inference_share - 5.0 / 6) < 1e-9);
    CHECK(r.response_ms.size() == 1);
    CHECK(r.longest_stall_ms == 3);

    c.seconds = .005;
    const auto exact = simulate(named("unrestricted"), c);
    CHECK(exact.units == 2);
    CHECK(std::abs(exact.inference_share - .8) < 1e-9);

    c.seconds = .0005;
    const auto short_run = simulate(named("unrestricted"), c);
    CHECK(short_run.units == 0 && short_run.inference_share == 0);
    CHECK(short_run.response_ms.empty());
    CHECK(short_run.longest_stall_ms == .5);
}

TEST("foreground keeps running during a wait past the simulation horizon") {
    auto config = named("fixed");
    config.interval_ms = 1000;
    auto c = steady(1);
    c.seconds = .1;
    const auto r = simulate(config, c);
    CHECK(r.units == 1);
    CHECK(r.response_ms.size() == 6);
}

TEST("a pause lasting the entire run admits no foreground frame") {
    auto c = steady(1e-6);
    c.seconds = c.pause_until = 25e-9;
    c.unit_ms = 1e-6;
    c.unit_jitter = 0;
    const auto r = simulate(named("fixed"), c);
    CHECK(r.response_ms.empty());
    CHECK(r.shares.empty());
    CHECK(r.units == 1);
}

int main() { return run_tests(); }
