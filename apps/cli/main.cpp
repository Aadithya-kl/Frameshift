#include <windows.h>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

#include "frameshift/config.hpp"
#include "frameshift/runtime.hpp"
#include "frameshift/simulator.hpp"
#include "frameshift/version.hpp"
#include "session.hpp"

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
  serve             keep a model loaded and answer prompts from the dashboard or demo;
                    with --json true also from standard input, one per line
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
                        spans.size(), json_quantile(intervals, .5).c_str(), json_quantile(intervals, .99).c_str(), json_quantile(spans, .5).c_str(), json_quantile(spans, .99).c_str());
        } else if (!watch.pid()) {
            std::printf(watch.denied() ? "Windows denies access to the target process\n" : "the target is not running or has not used this GPU\n");
        } else if (!state.valid) {
            std::printf("%s (%u): counters unavailable\n", name.c_str(), watch.pid());
        } else if (spans.empty()) {
            std::printf("%s (%u): %s\n", name.c_str(), watch.pid(), state.active ? "GPU queue never drains, frames not separable" : "no GPU frames");
        } else {
            std::printf("%s (%u): %zu frames, interval p50 %s p99 %s ms, GPU span p50 %s ms\n", name.c_str(), watch.pid(), spans.size(),
                        json_quantile(intervals, .5).c_str(), json_quantile(intervals, .99).c_str(), json_quantile(spans, .5).c_str());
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
                json_quantile(r.response_ms, .5).c_str(), json_quantile(r.response_ms, .99).c_str(), r.inference_share, r.longest_stall_ms);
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
    if (command == "run") return run_session(s, SessionKind::generate, controls);
    if (command == "serve") return run_session(s, SessionKind::serve, controls);
    if (command == "compute") return run_session(s, SessionKind::compute, controls);
#else
    if (command == "run" || command == "serve" || command == "compute") throw std::runtime_error("this build has no CUDA support");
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
