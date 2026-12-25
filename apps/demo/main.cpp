// Interactive demonstration: a night scene with a character whose replies come
// from a language model running in a separate `frameshift serve` process.
//
// The scheduler observes this program from outside, like any other application.
// Shared memory carries only text, controls and the numbers drawn on screen.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>

#include "frameshift/platform.hpp"
#include "panels.hpp"
#include "sky.hpp"
#include "window.hpp"

using namespace frameshift;

namespace {

struct Options {
    std::string adapter = "NVIDIA", capture;
    unsigned steps = 1200;
    double seconds = 0, target_fps = 60;
    bool autoplay = false;
};

struct Act { const char* name; double until, load; };
constexpr Act acts[] = {{"light", 6, .3}, {"medium", 12, .6}, {"heavy", 18, 1}, {"spikes", 26, .3}, {"recovery", 32, .3}};

// Repeats every 32 seconds, driven by the clock, so every policy meets the same show.
const Act& act_at(double t) {
    const double phase = std::fmod(t, 32.0);
    for (const Act& a : acts) if (phase < a.until) return a;
    return acts[0];
}
double load_at(double t) {
    const Act& a = act_at(t);
    if (std::strcmp(a.name, "spikes") == 0 && std::fmod(t, 1.0) < .3) return 1;
    return a.load;
}

const char* const questions[] = {
    "What do you see in the northern lights tonight?",
    "Tell me a short story about the lake.",
    "Why do foxes like the winter?",
};

// A small fox, drawn from primitives. `u` is one unit of its height in pixels.
void fox(ImDrawList* d, ImVec2 at, float u, double t, bool talking) {
    const float breath = static_cast<float>(std::sin(t * 2)) * .012f, mouth = talking ? static_cast<float>(std::abs(std::sin(t * 11))) * .03f : 0;
    const float wag = static_cast<float>(std::sin(t * 1.7)) * .08f;
    const auto p = [&](float x, float y) { return ImVec2{at.x + x * u, at.y - (y + (y > .3f ? breath : 0)) * u}; };
    const ImU32 fur = IM_COL32(214, 112, 52, 255), dark = IM_COL32(120, 58, 32, 255), white = IM_COL32(244, 232, 218, 255), black = IM_COL32(24, 18, 22, 255);
    d->AddBezierCubic(p(.18f, .08f), p(.65f, .0f), p(.75f + wag, .35f), p(.5f + wag, .6f), fur, .17f * u);
    d->AddCircleFilled(p(.5f + wag, .6f), .085f * u, white);
    d->AddEllipseFilled(p(0, .27f), {.24f * u, .29f * u}, fur);
    d->AddEllipseFilled(p(-.04f, .3f), {.13f * u, .2f * u}, white);
    d->AddRectFilled(p(-.16f, .16f), p(-.07f, 0), dark, .03f * u);
    d->AddRectFilled(p(.02f, .16f), p(.11f, 0), dark, .03f * u);
    d->AddTriangleFilled(p(-.24f, .76f), p(-.21f, 1.0f), p(-.05f, .85f), fur);
    d->AddTriangleFilled(p(.2f, .76f), p(.17f, 1.0f), p(.01f, .85f), fur);
    d->AddTriangleFilled(p(-.2f, .8f), p(-.19f, .94f), p(-.1f, .85f), dark);
    d->AddTriangleFilled(p(.16f, .8f), p(.15f, .94f), p(.06f, .85f), dark);
    d->AddEllipseFilled(p(-.02f, .7f), {.23f * u, .18f * u}, fur);
    d->AddEllipseFilled(p(-.02f, .62f), {.13f * u, .085f * u}, white);
    d->AddEllipseFilled(p(-.02f, .585f - mouth * .5f), {.035f * u, (.004f + mouth) * u}, black);
    d->AddCircleFilled(p(-.02f, .655f), .024f * u, black);
    const bool blink = std::fmod(t, 4.3) < .13;
    for (const float x : {-.11f, .07f}) {
        if (blink) d->AddLine(p(x - .025f, .725f), p(x + .025f, .725f), black, .012f * u);
        else { d->AddCircleFilled(p(x, .725f), .028f * u, black); d->AddCircleFilled(p(x + .009f, .735f), .009f * u, white); }
    }
}

void ask(Channel& channel, const std::string& question) {
    channel.send([&](Command& c) {
        ++c.prompt_serial;
        std::snprintf(c.prompt, sizeof c.prompt, "You are Lumen, a kind little fox who lives by a frozen lake under the northern lights. "
                      "Answer in two or three short sentences.\n\n%s", question.c_str());
    });
}

int run(const Options& o) {
    Window window(L"FrameShift demo: Lumen", 1280, 760, o.adapter);
    ui::apply_style();
    Sky sky(window.device());
    Channel channel(Channel::Role::viewer);
    char input[256] = "";
    std::string asked;
    size_t next_question = 0;
    double quiet_since = 0;
    Sleeper sleeper;
    const Nanos start = clock_ns(), period = static_cast<Nanos>(1e9 / o.target_fps);
    Nanos due = start;

    while (window.begin()) {
        if (const Nanos wait = due - clock_ns(); wait > 0) sleeper.sleep(wait);
        const Nanos now = clock_ns();
        due = std::max(due + period, now);
        const double t = static_cast<double>(now - start) / 1e9;
        const std::optional<Snapshot> state = channel.read();
        sky.draw(window.context(), window.target(), window.width(), window.height(), static_cast<float>(t),
                 std::max(1u, static_cast<unsigned>(o.steps * load_at(t))), static_cast<float>(.05 * std::sin(t * .3)));

        const float w = ImGui::GetIO().DisplaySize.x, h = ImGui::GetIO().DisplaySize.y;
        const bool talking = state && state->generating && !state->paused;
        ImDrawList* back = ImGui::GetBackgroundDrawList();
        back->AddEllipseFilled({w * .2f, h * 1.03f}, {w * .3f, h * .17f}, IM_COL32(16, 26, 44, 255));  // snowy bank
        fox(back, {w * .16f, h * .93f}, h * .3f, t, talking);

        const auto submit = [&](const std::string& question) { asked = question; ask(channel, question); quiet_since = t; };
        if (o.autoplay && state && !state->generating && t - quiet_since > 2) submit(questions[next_question++ % 3]);
        if (talking) quiet_since = t;

        ImGui::SetNextWindowPos({w * .29f, h * .97f}, 0, {0, 1});
        ImGui::SetNextWindowSizeConstraints({w * .4f, 0}, {w * .4f, h * .5f});
        ImGui::SetNextWindowBgAlpha(.86f);
        ImGui::Begin("Lumen", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
        if (!asked.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::muted);
            ImGui::TextWrapped("You: %s", asked.c_str());
            ImGui::PopStyleColor();
        }
        if (!state) ImGui::TextWrapped("Lumen is asleep. Start: frameshift serve --model FILE --process fs_demo.exe");
        else if (state->text[0] && !asked.empty()) ImGui::TextWrapped("%s", state->text);
        else ImGui::TextWrapped("Hello, traveller. Ask me something.");
        ImGui::SetNextItemWidth(-60);
        bool send = ImGui::InputTextWithHint("##ask", "Ask Lumen...", input, sizeof input, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        send |= ImGui::Button("Ask", {-1, 0});
        if (send && input[0] && state) { submit(input); input[0] = 0; }
        ImGui::End();

        ImGui::SetNextWindowPos({w - 12, 12}, 0, {1, 0});
        ImGui::SetNextWindowSize({w * .27f, 0});
        ImGui::SetNextWindowBgAlpha(.86f);
        ImGui::Begin("Scheduler", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::Text("Scene load: %s", act_at(t).name);
        if (state) {
            const auto mode = [&](const char* label, const char* policy) {
                const bool current = policy ? !state->paused && std::strcmp(state->policy, policy) == 0 : state->paused != 0;
                if (ImGui::RadioButton(label, current))
                    channel.send([&](Command& c) {
                        c.paused = policy == nullptr;
                        if (policy) std::snprintf(c.policy, sizeof c.policy, "%s", policy);
                    });
            };
            mode("AI off", nullptr);
            mode("Unrestricted", "unrestricted");
            mode("Fixed throttle", "bucket");
            mode("Adaptive", "hybrid");
            ui::frame_chart(*state, h * .2f);
            ui::rate_chart(*state, h * .14f);
            ImGui::Text("Decision: %s", state->reason);
        }
        ImGui::End();

        const bool last = o.seconds > 0 && t >= o.seconds;
        if (last && !o.capture.empty()) window.save(o.capture);
        window.end(0);
        if (last) return 0;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string name = argv[i];
        if (name == "--autoplay") { o.autoplay = true; continue; }
        const char* value = i + 1 < argc ? argv[++i] : "";
        if (name == "--adapter") o.adapter = value;
        else if (name == "--capture") o.capture = value;
        else if (name == "--seconds") o.seconds = std::atof(value);
        else if (name == "--steps" && std::atoi(value) > 0) o.steps = static_cast<unsigned>(std::atoi(value));
        else if (name == "--target-fps" && std::atof(value) >= 1) o.target_fps = std::atof(value);
        else {
            std::fprintf(stderr, "usage: fs_demo [--autoplay] [--steps N] [--target-fps N] [--adapter NAME] [--seconds S] [--capture FILE.ppm]\n");
            return 2;
        }
    }
    try {
        return run(o);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fs_demo: %s\n", e.what());
        return 1;
    }
}
