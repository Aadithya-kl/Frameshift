#include "session.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "frameshift/channel.hpp"

using namespace frameshift;

namespace {

template <size_t N> void copy_text(char (&to)[N], const std::string& from) {
    // Keep the end of long text, and never start inside a UTF-8 sequence.
    size_t start = from.size() >= N ? from.size() - (N - 1) : 0;
    while (start < from.size() && (static_cast<unsigned char>(from[start]) & 0xC0) == 0x80) ++start;
    const size_t length = from.copy(to, N - 1, start);
    to[length] = 0;
}

std::string to_json(const RunMetrics& m, const std::string& policy, int cycle) {
    std::string out = "{\"policy\":" + json_string(policy);
    const auto add = [&](const char* key, const std::string& value) { out += ",\"" + std::string(key) + "\":" + value; };
    add("seconds", json_number(m.seconds));
    add("units", std::to_string(m.units));
    add("units_per_step", std::to_string(cycle));
    add("tokens", std::to_string(m.tokens));
    add("tokens_per_second", json_number(static_cast<double>(m.tokens) / m.seconds, m.seconds > 0));
    add("first_token_ms", json_number(m.first_token_ms, m.tokens > 0));
    add("token_gap_p50_ms", json_quantile(m.token_gaps_ms, .5));
    add("token_gap_p99_ms", json_quantile(m.token_gaps_ms, .99));
    add("gpu_share", json_number(m.gpu_share));
    add("cpu_share_of_one_core", json_number(m.cpu_share));
    add("observed_frames", std::to_string(m.frames));
    add("observed_interval_p50_ms", json_quantile(m.frame_intervals_ms, .5));
    add("observed_interval_p99_ms", json_quantile(m.frame_intervals_ms, .99));
    add("observed_span_p99_ms", json_quantile(m.frame_spans_ms, .99));
    return out + "}";
}

void write_trace(const std::string& path, const std::vector<UnitRecord>& records) {
    FILE* file = std::fopen(path.c_str(), "w");
    if (!file) throw std::runtime_error("cannot write " + path);
    std::fprintf(file, "begin_ns,end_ns,first_kind,units\n");
    for (const UnitRecord& r : records)
        std::fprintf(file, "%lld,%lld,%d,%d\n", static_cast<long long>(r.begin), static_cast<long long>(r.end), r.first_kind, r.units);
    if (std::fclose(file)) throw std::runtime_error("cannot finish " + path);
}

// Publishes state for viewers and applies what they ask for. Runs on the
// scheduling thread a few times per second.
class Link {
public:
    Link(ForegroundMonitor& monitor, const Settings& s, Controls& controls)
        : monitor_(monitor), policy_(s.policy), controls_(controls), channel_(Channel::Role::publisher) {}

    std::string text;           // current reply
    bool generating = false;

    std::unique_ptr<Policy> tick(const RunMetrics& m, const ForegroundState& f, const Decision& d, double share) {
        Command c;
        try {
            publish(m, f, d, share);
            c = channel_.command();
        } catch (const std::runtime_error&) {
            return nullptr;  // a stalled viewer holds the lock; try again next time
        }
        if (c.version != Snapshot::current_version || c.serial == serial_) return nullptr;
        serial_ = c.serial;
        controls_.paused = c.paused != 0;
        if (c.stop) controls_.stop = true;
        if (c.prompt_serial != prompt_serial_) { prompt_serial_ = c.prompt_serial; prompt_ = c.prompt; }
        PolicyConfig wanted = policy_;
        if (c.policy[0]) wanted.name = c.policy;
        if (c.target_fps > 0) wanted.target_fps = c.target_fps;
        if (wanted.name == policy_.name && wanted.target_fps == policy_.target_fps) return nullptr;
        try {
            auto next = make_policy(wanted);
            policy_ = wanted;
            return next;
        } catch (const std::invalid_argument& e) {
            std::fprintf(stderr, "ignored a request: %s\n", e.what());
            return nullptr;
        }
    }
    std::optional<std::string> take_prompt() { return std::exchange(prompt_, std::nullopt); }
    const PolicyConfig& policy() const { return policy_; }

private:
    void publish(const RunMetrics& m, const ForegroundState& f, const Decision& d, double share) {
        Snapshot s;
        s.publisher = GetCurrentProcessId();
        s.foreground = monitor_.pid();
        if (s.foreground) copy_text(s.process, process_name(s.foreground));
        copy_text(s.policy, policy_.name);
        copy_text(s.reason, d.reason);
        s.target_fps = policy_.target_fps;
        s.uptime_s = m.seconds;
        s.tokens = m.tokens;
        s.frames = m.frames;
        s.gpu_share = m.gpu_share;
        s.cpu_share = m.cpu_share;
        s.share_target = share;
        s.telemetry_valid = f.valid;
        s.paused = controls_.paused;
        s.generating = generating;

        recent_.push_back({m.seconds, m.tokens});
        while (recent_.size() > 2 && recent_.front().first < m.seconds - 2) recent_.pop_front();
        const double span = m.seconds - recent_.front().first;
        s.tokens_per_second = span > 0 ? static_cast<double>(m.tokens - recent_.front().second) / span : 0;
        rates_.push_back(static_cast<float>(s.tokens_per_second));
        if (rates_.size() > Snapshot::points) rates_.pop_front();
        s.rate_count = static_cast<int>(rates_.size());
        std::copy(rates_.begin(), rates_.end(), s.rates);

        if (m.tokens) s.first_token_ms = m.first_token_ms;
        const auto last = [](const std::vector<double>& v, size_t n) { return std::vector<double>(v.end() - static_cast<std::ptrdiff_t>(std::min(n, v.size())), v.end()); };
        if (const auto gaps = last(m.token_gaps_ms, 500); !gaps.empty()) {
            s.token_gap_p50_ms = quantile(gaps, .5);
            s.token_gap_p99_ms = quantile(gaps, .99);
        }
        if (const auto intervals = last(m.frame_intervals_ms, 600); !intervals.empty()) {
            s.interval_p50_ms = quantile(intervals, .5);
            s.interval_p95_ms = quantile(intervals, .95);
            s.interval_p99_ms = quantile(intervals, .99);
        }
        if (const auto spans = last(m.frame_spans_ms, 600); !spans.empty())
            s.missed_pct = 100.0 * static_cast<double>(std::count_if(spans.begin(), spans.end(), [&](double v) { return v > 1e3 / policy_.target_fps; })) /
                           static_cast<double>(spans.size());
        const auto intervals = last(m.frame_intervals_ms, Snapshot::points);
        const auto spans = last(m.frame_spans_ms, intervals.size());
        s.interval_count = static_cast<int>(std::min(intervals.size(), spans.size()));
        for (int i = 0; i < s.interval_count; ++i) {
            s.intervals_ms[i] = static_cast<float>(intervals[static_cast<size_t>(i)]);
            s.spans_ms[i] = static_cast<float>(spans[static_cast<size_t>(i)]);
        }
        if (++ticks_ % 5 == 1) sensors_ = reader_.read();  // NVML is slow compared with a tick
        if (sensors_) {
            copy_text(s.gpu, sensors_->name);
            if (sensors_->temperature_c) s.temperature_c = *sensors_->temperature_c;
            if (sensors_->power_w) s.power_w = *sensors_->power_w;
            if (sensors_->utilization) s.utilization = *sensors_->utilization;
            if (sensors_->memory_used) s.memory_used_mb = static_cast<double>(*sensors_->memory_used >> 20);
            if (sensors_->memory_total) s.memory_total_mb = static_cast<double>(*sensors_->memory_total >> 20);
        }
        copy_text(s.text, text);
        channel_.publish(s);
    }

    ForegroundMonitor& monitor_;
    PolicyConfig policy_;
    Controls& controls_;
    Channel channel_;
    SensorReader reader_;
    std::optional<Sensors> sensors_;
    std::optional<std::string> prompt_;
    std::deque<std::pair<double, long>> recent_;
    std::deque<float> rates_;
    std::uint32_t serial_ = 0, prompt_serial_ = 0;
    unsigned ticks_ = 0;
};

// Prompts and replies as one JSON object per line, for programs that drive FrameShift.
// A prompt is a line of text on standard input, with newlines written as \n and
// backslashes as \\. End of input ends the session.
class LineProtocol {
public:
    explicit LineProtocol(Controls& controls) : controls_(controls) {
        // Reading blocks until the client writes or leaves, so the thread cannot be
        // joined. It owns its share of the queue and otherwise only touches Controls,
        // which lives as long as the process.
        std::thread([input = input_, &controls] {
            for (std::string line; std::getline(std::cin, line);) {
                std::lock_guard lock(input->mutex);
                input->lines.push_back(unescape(line));
            }
            std::lock_guard lock(input->mutex);
            input->ended = true;
        }).detach();
    }

    std::optional<std::string> take_prompt() {
        finish_reply();
        std::lock_guard lock(input_->mutex);
        if (input_->lines.empty()) {
            if (input_->ended) controls_.stop = true;
            return std::nullopt;
        }
        std::string prompt = std::move(input_->lines.front());
        input_->lines.pop_front();
        replying_ = true;
        tokens_ = 0;
        return prompt;
    }
    bool replying() const { return replying_; }  // false while a viewer's prompt is answered
    void token(const std::string& text) {
        if (!replying_) return;
        ++tokens_;
        pending_ += text;
        const size_t whole = complete_utf8(pending_);
        if (!whole) return;
        emit("{\"event\":\"text\",\"text\":" + json_string(pending_.substr(0, whole)) + "}");
        pending_.erase(0, whole);
    }
    void error(const std::string& message) { if (replying_) emit("{\"event\":\"error\",\"message\":" + json_string(message) + "}"); }
    void metrics(std::string report) { report_ = std::move(report); }
    static void emit(const std::string& line) {
        std::printf("%s\n", line.c_str());
        std::fflush(stdout);
    }

private:
    struct Input {
        std::mutex mutex;
        std::deque<std::string> lines;
        bool ended = false;
    };
    static std::string unescape(const std::string& line) {
        std::string out;
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] == '\r' && i + 1 == line.size()) break;
            if (line[i] == '\\' && i + 1 < line.size()) out += line[++i] == 'n' ? '\n' : line[i];
            else out += line[i];
        }
        return out;
    }
    void finish_reply() {
        if (!std::exchange(replying_, false)) return;
        pending_.clear();  // a character cut off by the token limit
        emit("{\"event\":\"done\",\"tokens\":" + std::to_string(tokens_) + ",\"session\":" + report_ + "}");
    }

    Controls& controls_;
    std::shared_ptr<Input> input_ = std::make_shared<Input>();
    std::string pending_, report_ = "null";
    long tokens_ = 0;
    bool replying_ = false;
};

}  // namespace

int run_session(const Settings& s, SessionKind kind, Controls& controls) {
    const bool language = kind != SessionKind::compute;
    if (language && s.model.path.empty()) throw Usage("a model is needed: --model FILE.tinf (see docs/development/building.md)");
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
    if (!s.process.empty() && !monitor.pid()) std::fprintf(stderr, "%s has no GPU work yet; still looking for it\n", s.process.c_str());

    std::optional<Link> link;
    try {
        link.emplace(monitor, s, controls);
    } catch (const std::runtime_error& e) {
        if (kind == SessionKind::serve && !s.json) throw;  // useless without its channel
        std::fprintf(stderr, "no live view: %s\n", e.what());
    }

    std::optional<LineProtocol> lines;
    if (kind == SessionKind::serve && s.json) lines.emplace(controls);

    Sleeper sleeper;
    RunHooks hooks;
    hooks.tick = [&](const RunMetrics& m, const ForegroundState& f, const Decision& d, double share) -> std::unique_ptr<Policy> {
        if (lines && lines->replying() && !backend->units_available()) lines->metrics(to_json(m, link ? link->policy().name : s.policy.name, backend->kinds()));
        if (!link) return nullptr;
        link->generating = backend->units_available() > 0;
        return link->tick(m, f, d, share);
    };
    hooks.token = [&](const GeneratedToken& t) {
        if (link) link->text += t.text;
        if (lines) lines->token(t.text);
        if (!s.json && kind == SessionKind::generate) { std::fputs(t.text.c_str(), stdout); std::fflush(stdout); }
    };
    if (kind == SessionKind::serve) {
        hooks.refill = [&] {
            auto prompt = lines ? lines->take_prompt() : std::nullopt;
            if (!prompt && link) prompt = link->take_prompt();
            if (prompt) {
                if (link) link->text.clear();
                try {
                    model->begin(*prompt, s.max_tokens, s.chat);
                } catch (const std::invalid_argument& e) {
                    if (link) link->text = std::string("[") + e.what() + "]";
                    if (lines) lines->error(e.what());
                }
            } else {
                sleeper.sleep(10'000'000);
            }
            return true;
        };
    } else if (language) {
        const auto start = [&] {
            if (link) link->text.clear();
            model->begin(s.prompt, s.max_tokens, s.chat);
            return true;
        };
        start();
        if (s.loop) hooks.refill = start;
    }

    std::fprintf(stderr, "ready\n");
    if (lines) LineProtocol::emit("{\"event\":\"ready\"}");
    Runtime runtime(*backend, monitor, cost);
    const RunMetrics metrics = runtime.run(make_policy(s.policy), {s.seconds, !s.trace.empty()}, controls, hooks);
    if (kind == SessionKind::compute) std::fprintf(stderr, "%s\n", backend->describe().c_str());
    if (!s.trace.empty()) write_trace(s.trace, runtime.records());
    const std::string report = to_json(metrics, link ? link->policy().name : s.policy.name, backend->kinds());
    if (lines) LineProtocol::emit("{\"event\":\"closed\",\"session\":" + report + "}");
    else if (s.json) std::printf("%s\n", report.c_str());
    else std::fprintf(stderr, "\n%s\n", report.c_str());
    return 0;
}
