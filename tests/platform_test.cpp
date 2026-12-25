// Windows only, no GPU needed: the backend is a fake that just takes time.
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <thread>

#include "check.hpp"
#include "frameshift/channel.hpp"
#include "frameshift/runtime.hpp"

using namespace frameshift;

namespace {

class FakeModel final : public LanguageBackend {
public:
    int units_left = 0, segment = 0, ran = 0, fail_after = -1;
    bool ready = false;
    int kinds() const override { return 4; }
    int next_kind() const override { return segment; }
    int units_available() const override { return std::min(units_left, 4 - segment); }
    void run(int units) override {
        if (fail_after >= 0 && ran >= fail_after) throw std::runtime_error("device lost");
        Sleeper().sleep(200'000);
        ran += units;
        units_left -= units;
        segment = (segment + units) % 4;
        if (!segment) ready = true;
    }
    void calibrate(UnitCost&) override {}
    std::string describe() const override { return "fake"; }
    void begin(const std::string&, int tokens, bool) override { units_left = 4 * tokens; }
    void cancel() override { units_left = 0; }
    int prompt_tokens() const override { return 1; }
    bool take_token(GeneratedToken& t) override {
        if (!ready) return false;
        ready = false;
        t = {"x", 1};
        return true;
    }
};

std::optional<Adapter> any_adapter() {
    for (const Adapter& a : list_adapters()) {
        try { QueueCounters c(a); return a; } catch (const std::exception&) {}
    }
    return std::nullopt;
}

struct Fixture {
    FakeModel model;
    UnitCost cost{4};
    Controls controls;
    ForegroundMonitor monitor;
    explicit Fixture(const Adapter& a) : monitor(a, Target{0, "no-such-process.exe", false}) {}
    RunMetrics run(const char* policy, RunLimits limits, const RunHooks& hooks = {}) {
        PolicyConfig c;
        c.name = policy;
        return Runtime(model, monitor, cost).run(make_policy(c), limits, controls, hooks);
    }
};

// Hosted runners have no hardware adapter with queue counters.
#define NEED_ADAPTER(name) \
    const auto name = any_adapter(); \
    if (!name) { std::printf("      skipped: no graphics adapter with queue counters\n"); return; }

}  // namespace

TEST("clock and sleeper agree") {
    Sleeper sleeper;
    const Nanos begin = clock_ns();
    for (int i = 0; i < 20; ++i) sleeper.sleep(1'000'000);
    const Nanos taken = clock_ns() - begin;
    CHECK(taken >= 19'000'000 && taken < 400'000'000);
}

TEST("processes are found by name") {
    const std::string self = process_name(GetCurrentProcessId());
    CHECK(!self.empty());
    const auto found = find_processes(self);
    CHECK(std::find(found.begin(), found.end(), GetCurrentProcessId()) != found.end());
    CHECK(find_processes("no-such-process.exe").empty());
    CHECK(process_name(0xFFFFFFFC).empty());
}

TEST("counters tell a missing process from one without GPU work") {
    NEED_ADAPTER(adapter);
    QueueCounters counters(*adapter);
    CHECK(!counters.read());
    CHECK(counters.open(0xFFFFFFFC) == QueueCounters::Access::gone);
    CHECK(!counters.alive());
}

TEST("runtime finishes all work and reports every token") {
    NEED_ADAPTER(adapter);
    Fixture f(*adapter);
    f.model.begin("", 10, false);
    int heard = 0;
    RunHooks hooks;
    hooks.token = [&](const GeneratedToken&) { ++heard; };
    const auto m = f.run("hybrid", {0, true}, hooks);
    CHECK(m.tokens == 10 && heard == 10);
    CHECK(m.units == 40 && f.model.ran == 40);
    CHECK(m.token_gaps_ms.size() == 9);
    CHECK(m.first_token_ms > 0);
}

TEST("time limit, stop and pause are honoured") {
    NEED_ADAPTER(adapter);
    Fixture f(*adapter);
    f.model.begin("", 1 << 20, false);
    const auto timed = f.run("unrestricted", {.2, false});
    CHECK(timed.seconds >= .2 && timed.seconds < .5);

    std::thread stopper([&] { Sleep(100); f.controls.stop = true; });
    const auto stopped = f.run("unrestricted", {10, false});
    stopper.join();
    CHECK(stopped.seconds < 1);

    f.controls.stop = false;
    f.controls.paused = true;
    CHECK(f.run("unrestricted", {.1, false}).units == 0);
}

TEST("a policy can be replaced while running") {
    NEED_ADAPTER(adapter);
    Fixture f(*adapter);
    f.model.begin("", 1 << 20, false);
    RunHooks hooks;
    bool switched = false;
    hooks.tick = [&](const RunMetrics&, const ForegroundState&, const Decision& d, double) -> std::unique_ptr<Policy> {
        if (switched) { CHECK(std::strstr(d.reason, "budget")); return nullptr; }
        switched = true;
        PolicyConfig c;
        c.name = "bucket";
        c.duty = .05;
        return make_policy(c);
    };
    f.run("unrestricted", {.7, false}, hooks);
    CHECK(switched);
}

TEST("refill continues a run and separates replies") {
    NEED_ADAPTER(adapter);
    Fixture f(*adapter);
    f.model.begin("", 5, false);
    int refills = 0;
    RunHooks hooks;
    hooks.refill = [&] {
        if (refills++ == 2) return false;
        f.model.begin("", 5, false);
        return true;
    };
    const auto m = f.run("unrestricted", {0, false}, hooks);
    CHECK(m.tokens == 15);
    CHECK(m.token_gaps_ms.size() == 12);
}

TEST("backend errors reach the caller and leave the runtime usable") {
    NEED_ADAPTER(adapter);
    Fixture f(*adapter);
    f.model.begin("", 100, false);
    f.model.fail_after = 8;
    CHECK_THROWS(f.run("unrestricted", {0, false}));
    f.model.fail_after = -1;
    CHECK(f.run("unrestricted", {0, false}).units > 0);
}

TEST("monitors can be started and stopped repeatedly") {
    NEED_ADAPTER(adapter);
    DWORD before = 0, after = 0;
    { ForegroundMonitor warm(*adapter, Target{GetCurrentProcessId(), "", false}); }
    GetProcessHandleCount(GetCurrentProcess(), &before);
    for (int i = 0; i < 50; ++i) ForegroundMonitor monitor(*adapter, Target{GetCurrentProcessId(), "", false});
    GetProcessHandleCount(GetCurrentProcess(), &after);
    CHECK(after <= before + 5);
}

TEST("channel carries state and commands both ways") {
    Channel viewer(Channel::Role::viewer);
    viewer.send([](Command& c) { c.paused = 1; });  // nobody listens yet: ignored
    {
        Channel publisher(Channel::Role::publisher);
        CHECK_THROWS(Channel second{Channel::Role::publisher});
        CHECK(!viewer.read());
        CHECK(publisher.command().serial == 0);
        Snapshot s;
        s.publisher = GetCurrentProcessId();
        s.tokens = 42;
        publisher.publish(s);
        const auto seen = viewer.read();
        CHECK(seen && seen->tokens == 42);
        viewer.send([](Command& c) { std::strcpy(c.policy, "pid"); });
        CHECK(publisher.command().serial == 1);
        CHECK(std::string(publisher.command().policy) == "pid");
    }
    CHECK(!viewer.read());
    Channel again(Channel::Role::publisher);  // the name is free again
    CHECK(again.command().serial == 0);
}

int main() { return run_tests(); }
