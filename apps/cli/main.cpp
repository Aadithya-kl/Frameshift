#include <windows.h>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

#include "frameshift/config.hpp"
#include "frameshift/runtime.hpp"
#include "frameshift/simulator.hpp"
#include "frameshift/version.hpp"

using namespace frameshift;

namespace {

Controls controls;

BOOL WINAPI on_console_event(DWORD) {
    controls.stop = true;  // the scheduling loop finishes its unit, then unwinds normally
    return TRUE;
}

constexpr const char* usage = R"(FrameShift: run local inference beside a GPU application without ruining its frame times

usage: frameshift COMMAND [--config FILE] [--name value ...]

commands
  doctor            check drivers, telemetry and the model file
  devices           list graphics adapters
  monitor           watch the GPU frames of another process
  run               generate text under a scheduling policy
  compute           run a synthetic CUDA load under a scheduling policy
  simulate          run a policy against a simulated foreground (no GPU)
  config validate   check settings without running anything
  config list       print all setting names
  version

common settings
  --model FILE           .tinf model file
  --prompt TEXT          --max-tokens N    --seconds S    --loop true
  --process NAME.exe     foreground application (or --pid N; default: the focused window)
  --policy NAME          unrestricted fixed bucket reactive pid predictive deadline hybrid
  --target-fps N         frame rate to protect
  --layers-per-unit N    transformer layers per GPU submission
  --json true            machine-readable output

exit codes: 0 success, 1 runtime failure, 2 invalid usage
)";

struct Usage : std::invalid_argument { using std::invalid_argument::invalid_argument; };

std::string optional_number(double value, bool known) {
    char text[32] = "null";
    if (known && std::isfinite(value)) std::snprintf(text, sizeof text, "%.4f", value);
    return text;
}

std::string tail(const std::vector<double>& v, double q) { return optional_number(v.empty() ? 0 : quantile(v, q), !v.empty()); }

std::string to_json(const RunMetrics& m, const Settings& s) {
    const double rate = m.seconds > 0 ? static_cast<double>(m.tokens) / m.seconds : 0;
    std::string out = "{\"policy\":" + json_string(s.policy.name);
    const auto add = [&](const char* key, const std::string& value) { out += ",\"" + std::string(key) + "\":" + value; };
    add("seconds", optional_number(m.seconds, true));
    add("units", std::to_string(m.units));
    add("tokens", std::to_string(m.tokens));
    add("tokens_per_second", optional_number(rate, true));
    add("first_token_ms", optional_number(m.first_token_ms, m.tokens > 0));
    add("token_gap_p50_ms", tail(m.token_gaps_ms, .5));
    add("token_gap_p99_ms", tail(m.token_gaps_ms, .99));
    add("gpu_share", optional_number(m.gpu_share, true));
    add("cpu_share_of_one_core", optional_number(m.cpu_share, true));
    add("observed_frames", std::to_string(m.frames));
    add("observed_interval_p50_ms", tail(m.frame_intervals_ms, .5));
    add("observed_interval_p99_ms", tail(m.frame_intervals_ms, .99));
    add("observed_span_p99_ms", tail(m.frame_spans_ms, .99));
    return out + "}";
}

Adapter choose_adapter(const Settings& s) {
    for (const Adapter& a : list_adapters())
        if (a.name.find(s.adapter) != std::string::npos) return a;
    throw std::runtime_error("no graphics adapter matches '" + s.adapter + "'");
}

Target choose_target(const Settings& s) { return {s.pid, s.process, !s.pid && s.process.empty()}; }

void write_trace(const std::string& path, const std::vector<UnitRecord>& records) {
    FILE* file = std::fopen(path.c_str(), "w");
    if (!file) throw std::runtime_error("cannot write " + path);
    std::fprintf(file, "begin_ns,end_ns,first_kind,units\n");
    for (const UnitRecord& r : records)
        std::fprintf(file, "%lld,%lld,%d,%d\n", static_cast<long long>(r.begin), static_cast<long long>(r.end), r.first_kind, r.units);
    if (std::fclose(file)) throw std::runtime_error("cannot finish " + path);
}

int run(const Settings& s, bool language) {
    if (language && s.model.path.empty()) throw Usage("run needs --model FILE.tinf (see docs/development/building.md)");
    if (!language && s.seconds <= 0) throw Usage("compute needs --seconds");
    if (!set_gpu_priority(s.gpu_priority)) std::fprintf(stderr, "warning: Windows refused GPU priority '%s'\n", s.gpu_priority.c_str());

    std::unique_ptr<Backend> backend;
    LanguageBackend* model = nullptr;
    if (language) {
        auto loaded = make_language_backend(s.model);
        model = loaded.get();
        backend = std::move(loaded);
    } else {
        backend = make_compute_backend(s.compute);
    }
    UnitCost cost(backend->kinds());
    backend->calibrate(cost);
    double cycle = 0;
    for (int i = 0; i < backend->kinds(); ++i) cycle += cost.estimate(i);
    std::fprintf(stderr, "%s; unit %.3f ms, cycle %.3f ms\n", backend->describe().c_str(), cost.estimate(0) / 1e6, cycle / 1e6);

    ForegroundMonitor monitor(choose_adapter(s), choose_target(s));
    if (!s.process.empty() && !monitor.pid()) std::fprintf(stderr, "%s is not running yet; waiting for it in the background\n", s.process.c_str());
    // Tell a supervising script that loading is over.
    std::fprintf(stderr, "ready\n");
    std::fflush(stderr);

    Runtime runtime(*backend, monitor, cost);
    RunHooks hooks;
    if (!s.json) hooks.token = [](const GeneratedToken& t) { std::fputs(t.text.c_str(), stdout); std::fflush(stdout); };
    RunLimits limits{s.seconds, !s.trace.empty()};
    RunMetrics metrics;
    std::vector<UnitRecord> records;
    if (!model) {
        metrics = runtime.run(make_policy(s.policy), limits, controls, hooks);
        records = runtime.records();
        std::fprintf(stderr, "%s\n", backend->describe().c_str());
    } else {
        // Restart from inside the token hook so that a looped run stays one
        // continuous measurement under one policy instance.
        model->begin(s.prompt, s.max_tokens, s.chat);
        if (s.loop) {
            struct Looping final : LanguageBackend {
                LanguageBackend& inner; const Settings& s;
                Looping(LanguageBackend& i, const Settings& settings) : inner(i), s(settings) {}
                int kinds() const override { return inner.kinds(); }
                int next_kind() const override { return inner.next_kind(); }
                int units_available() const override {
                    if (!inner.units_available()) inner.begin(s.prompt, s.max_tokens, s.chat);
                    return inner.units_available();
                }
                void run(int n) override { inner.run(n); }
                void calibrate(UnitCost& c) override { inner.calibrate(c); }
                std::string describe() const override { return inner.describe(); }
                void begin(const std::string& p, int n, bool c) override { inner.begin(p, n, c); }
                void cancel() override { inner.cancel(); }
                int prompt_tokens() const override { return inner.prompt_tokens(); }
                bool take_token(GeneratedToken& t) override { return inner.take_token(t); }
            } looping(*model, s);
            Runtime looped(looping, monitor, cost);
            metrics = looped.run(make_policy(s.policy), limits, controls, hooks);
            records = looped.records();
        } else {
            metrics = runtime.run(make_policy(s.policy), limits, controls, hooks);
            records = runtime.records();
        }
    }
    if (!s.trace.empty()) write_trace(s.trace, records);
    if (s.json) std::printf("%s\n", to_json(metrics, s).c_str());
    else std::fprintf(stderr, "\n%s\n", to_json(metrics, s).c_str());
    return 0;
}

int monitor(const Settings& s) {
    ForegroundMonitor watch(choose_adapter(s), choose_target(s));
    const Nanos start = clock_ns();
    const double cpu = process_cpu_seconds();
    Sleeper sleeper;
    Nanos last = 0;
    while (!controls.stop && (s.seconds == 0 || static_cast<double>(clock_ns() - start) < s.seconds * 1e9)) {
        sleeper.sleep(500'000'000);
        std::vector<double> intervals, spans;
        for (const FrameSpan& f : watch.take_frames()) {
            if (last) intervals.push_back(static_cast<double>(f.start - last) / 1e6);
            spans.push_back(static_cast<double>(f.end - f.start) / 1e6);
            last = f.start;
        }
        const ForegroundState state = watch.sample_now();
        const std::string name = watch.pid() ? process_name(watch.pid()) : "";
        if (s.json) {
            std::printf("{\"pid\":%u,\"process\":%s,\"valid\":%s,\"frames\":%zu,\"interval_p50_ms\":%s,\"interval_p99_ms\":%s,"
                        "\"span_p50_ms\":%s,\"span_p99_ms\":%s}\n", watch.pid(), json_string(name).c_str(), state.valid ? "true" : "false",
                        spans.size(), tail(intervals, .5).c_str(), tail(intervals, .99).c_str(), tail(spans, .5).c_str(), tail(spans, .99).c_str());
        } else if (!watch.pid()) {
            std::printf(watch.denied() ? "Windows denies access to the target process\n" : "the target is not running or has not used this GPU\n");
        } else if (!state.valid) {
            std::printf("%s (%u): counters unavailable\n", name.c_str(), watch.pid());
        } else if (spans.empty()) {
            std::printf("%s (%u): %s\n", name.c_str(), watch.pid(), state.active ? "GPU queue never drains, frames not separable" : "no GPU frames");
        } else {
            std::printf("%s (%u): %zu frames, interval p50 %s p99 %s ms, GPU span p50 %s ms\n", name.c_str(), watch.pid(), spans.size(),
                        tail(intervals, .5).c_str(), tail(intervals, .99).c_str(), tail(spans, .5).c_str());
        }
        std::fflush(stdout);
    }
    const double wall = static_cast<double>(clock_ns() - start) / 1e9;
    std::fprintf(stderr, "%.0f samples/s, %.2f%% of one logical processor\n", static_cast<double>(watch.samples()) / wall,
                 100 * (process_cpu_seconds() - cpu) / wall);
    return 0;
}

int devices(const Settings& s) {
    const auto adapters = list_adapters();
    if (s.json) std::printf("[");
    for (size_t i = 0; i < adapters.size(); ++i) {
        const Adapter& a = adapters[i];
        if (s.json) std::printf("%s{\"name\":%s,\"vendor\":%u,\"dedicated_mb\":%llu}", i ? "," : "", json_string(a.name).c_str(), a.vendor,
                                static_cast<unsigned long long>(a.dedicated_bytes >> 20));
        else std::printf("%zu: %s, %llu MiB dedicated\n", i, a.name.c_str(), static_cast<unsigned long long>(a.dedicated_bytes >> 20));
    }
    if (s.json) std::printf("]\n");
    return 0;
}

int doctor(const Settings& s) {
    bool ok = true;
    const auto report = [&](bool good, const std::string& text) { std::printf("[%s] %s\n", good ? " ok " : "FAIL", text.c_str()); ok &= good; };
    try {
        const Adapter adapter = choose_adapter(s);
        report(true, "adapter: " + adapter.name);
    } catch (const std::exception& e) {
        report(false, e.what());
    }
    if (const auto sensors = SensorReader().read()) {
        std::string text = "sensors: driver " + sensors->driver;
        if (sensors->temperature_c) text += ", " + std::to_string(*sensors->temperature_c) + " C";
        if (sensors->memory_total) text += ", " + std::to_string((*sensors->memory_total - *sensors->memory_used) >> 20) + " MiB free";
        report(true, text);
    } else {
        std::printf("[warn] NVML is unavailable: temperature, power and clocks will be missing\n");
    }
#ifdef FRAMESHIFT_CUDA
    try {
        ComputeOptions small;
        small.megabytes = 4;
        const auto backend = make_compute_backend(small);
        const std::string text = backend->describe();
        report(text.find("WRONG") == std::string::npos, "CUDA " + text);
        // This process has a GPU context now, so its own counters must be readable.
        QueueCounters counters(choose_adapter(s));
        report(counters.open(GetCurrentProcessId()) == QueueCounters::Access::ready, "per-process GPU queue counters");
    } catch (const std::exception& e) {
        report(false, std::string("CUDA: ") + e.what());
    }
#else
    std::printf("[warn] built without CUDA: run and compute are unavailable\n");
#endif
    if (s.model.path.empty()) std::printf("[warn] no --model given, so the model file was not checked\n");
    else report(GetFileAttributesA(s.model.path.c_str()) != INVALID_FILE_ATTRIBUTES, "model file: " + s.model.path);
    return ok ? 0 : 1;
}

int simulation(const Settings& s) {
    SimulationConfig load;
    if (s.seconds > 0) load.seconds = s.seconds;
    load.fps_limit = s.policy.target_fps;
    load.unit_ms = s.compute.unit_ms;
    // Two seconds each of light, medium and heavy frames at the target rate.
    for (const double part : {.3, .55, .85})
        load.render_ms.insert(load.render_ms.end(), static_cast<size_t>(2 * load.fps_limit), part * 1000 / load.fps_limit);
    const SimulationResult r = simulate(s.policy, load);
    std::printf("{\"simulated\":true,\"policy\":%s,\"frames\":%zu,\"response_p50_ms\":%s,\"response_p99_ms\":%s,"
                "\"inference_share\":%.4f,\"longest_stall_ms\":%.2f}\n", json_string(s.policy.name).c_str(), r.response_ms.size(),
                tail(r.response_ms, .5).c_str(), tail(r.response_ms, .99).c_str(), r.inference_share, r.longest_stall_ms);
    return 0;
}

int dispatch(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]) == "help" || std::string(argv[1]) == "--help") { std::printf("%s", usage); return argc < 2 ? 2 : 0; }
    const std::string command = argv[1];
    if (command == "version") { std::printf("frameshift %s\n", version); return 0; }
    int next = 2;
    std::string action;
    if (command == "config") {
        if (argc < 3) throw Usage("config needs 'validate' or 'list'");
        action = argv[next++];
        if (action != "validate" && action != "list") throw Usage("unknown config action: " + action);
    }
    Settings s;
    for (; next < argc; next += 2) {
        const std::string option = argv[next];
        if (option.rfind("--", 0) != 0) throw Usage("unexpected argument: " + option);
        if (next + 1 >= argc) throw Usage("missing value for " + option);
        if (option == "--config") s.load(argv[next + 1]);
        else s.set(option.substr(2), argv[next + 1]);
    }
    s.validate();
    if (action == "validate") { std::printf("settings are valid\n"); return 0; }
    if (action == "list") { for (const auto& name : Settings::names()) std::printf("%s\n", name.c_str()); return 0; }
    if (command == "doctor") return doctor(s);
    if (command == "devices") return devices(s);
    if (command == "monitor") return monitor(s);
    if (command == "simulate") return simulation(s);
#ifdef FRAMESHIFT_CUDA
    if (command == "run") return run(s, true);
    if (command == "compute") return run(s, false);
#else
    if (command == "run" || command == "compute") throw std::runtime_error("this build has no CUDA support");
#endif
    throw Usage("unknown command: " + command);
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(on_console_event, TRUE);
    try {
        return dispatch(argc, argv);
    } catch (const std::invalid_argument& e) {
        std::fprintf(stderr, "frameshift: %s\nTry 'frameshift help'.\n", e.what());
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "frameshift: %s\n", e.what());
        return 1;
    }
}
