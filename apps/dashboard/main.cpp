// Live view of a running scheduler. Uses the integrated GPU by default so that
// watching does not load the GPU being measured.
#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>

#include "frameshift/platform.hpp"
#include "panels.hpp"
#include "window.hpp"

using namespace frameshift;

namespace {

void export_csv(const Snapshot& s) {
    FILE* file = std::fopen("frameshift-frames.csv", "w");
    if (!file) return;
    std::fprintf(file, "interval_ms,gpu_span_ms\n");
    for (int i = 0; i < s.interval_count; ++i) std::fprintf(file, "%.4f,%.4f\n", s.intervals_ms[i], s.spans_ms[i]);
    std::fclose(file);
}

int run(const std::string& adapter, const std::string& capture, double seconds) {
    Window window(L"FrameShift", 1200, 760, adapter);
    ui::apply_style();
    Channel channel(Channel::Role::viewer);
    const Nanos start = clock_ns();
    while (window.begin()) {
        const std::optional<Snapshot> state = channel.read();
        const double elapsed = static_cast<double>(clock_ns() - start) / 1e9;
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize(size);
        ImGui::Begin("main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
        if (!state) {
            ImGui::TextUnformatted("No scheduler is running.");
            ImGui::TextUnformatted("Start one with: frameshift run --model FILE --process GAME.exe --loop true --seconds 600");
        } else {
            const Snapshot& s = *state;
            const float side = std::clamp(size.x * .29f, 280.f, 420.f), gap = ImGui::GetStyle().ItemSpacing.x;
            const float left = ImGui::GetContentRegionAvail().x - side - gap;
            const float line = ImGui::GetTextLineHeightWithSpacing();
            ImGui::BeginChild("tiles", {0, line * 4.4f}, ImGuiChildFlags_AlwaysUseWindowPadding);
            ui::tiles(s);
            ImGui::EndChild();
            ImGui::BeginChild("charts", {left, 0}, ImGuiChildFlags_AlwaysUseWindowPadding);
            const float room = ImGui::GetContentRegionAvail().y - 2 * line - 2 * ImGui::GetStyle().ItemSpacing.y;
            ui::frame_chart(s, room * .6f);
            ui::rate_chart(s, room * .4f);
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("side", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding);
            ui::controls(s, channel);
            if (ImGui::Button("Save shown frames as CSV", {-1, 0})) export_csv(s);
            ImGui::Separator();
            ui::details(s);
            ImGui::Separator();
            ImGui::TextWrapped("%s", s.text);
            ImGui::EndChild();
        }
        ImGui::End();
        if (seconds > 0 && elapsed >= seconds) {
            if (!capture.empty()) window.save(capture);
            window.end(1);
            return 0;
        }
        const float clear[4] = {.043f, .043f, .043f, 1};
        window.context()->ClearRenderTargetView(window.target(), clear);
        window.end(window.minimized() ? 4 : 2);  // half the refresh rate is plenty for 5 updates per second
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::string adapter = "Intel", capture;
    double seconds = 0;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string name = argv[i];
        if (name == "--adapter") adapter = argv[i + 1];
        else if (name == "--capture") capture = argv[i + 1];
        else if (name == "--seconds") seconds = std::atof(argv[i + 1]);
        else { std::fprintf(stderr, "usage: fs_dashboard [--adapter NAME] [--seconds S] [--capture FILE.ppm]\n"); return 2; }
    }
    try {
        return run(adapter, capture, seconds);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "fs_dashboard: %s\n", e.what());
        return 1;
    }
}
