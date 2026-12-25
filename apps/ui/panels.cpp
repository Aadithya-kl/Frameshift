#include "panels.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "frameshift/policy.hpp"
#include "implot.h"

using frameshift::Snapshot;

namespace ui {
namespace {

ImVec4 rgb(ImU32 color) { return ImGui::ColorConvertU32ToFloat4(color); }

// Unknown values are shown as a dash, never as zero.
void format(char (&out)[32], const char* pattern, double value) {
    if (value < 0) std::snprintf(out, sizeof out, "-");
    else std::snprintf(out, sizeof out, pattern, value);
}

void tile(const char* label, const char* pattern, double value, const char* note) {
    ImGui::TableNextColumn();
    char text[32];
    format(text, pattern, value);
    ImGui::PushStyleColor(ImGuiCol_Text, muted);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.7f);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
    ImGui::PushStyleColor(ImGuiCol_Text, muted);
    ImGui::TextUnformatted(note);
    ImGui::PopStyleColor();
}

void row(const char* label, const char* text) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, muted);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(text);
}

void number_row(const char* label, const char* pattern, double value) {
    char text[32];
    format(text, pattern, value);
    row(label, text);
}

bool begin_chart(const char* title, float height, double top) {
    ImGui::TextUnformatted(title);
    if (!ImPlot::BeginPlot(title, {-1, height}, ImPlotFlags_NoTitle | ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect)) return false;
    ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoGridLines | ImPlotAxisFlags_Lock, ImPlotAxisFlags_Lock);
    ImPlot::SetupAxisLimits(ImAxis_X1, 0, Snapshot::points - 1, ImPlotCond_Always);
    ImPlot::SetupAxisLimits(ImAxis_Y1, 0, top, ImPlotCond_Always);
    ImPlot::SetupLegend(ImPlotLocation_NorthWest, ImPlotLegendFlags_Horizontal);
    return true;
}

int hovered(int count) {
    if (!ImPlot::IsPlotHovered()) return -1;
    const int i = static_cast<int>(ImPlot::GetPlotMousePos().x + .5);
    return i >= 0 && i < count ? i : -1;
}

}  // namespace

void apply_style() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = s.ChildRounding = 6;
    s.FrameRounding = s.GrabRounding = 4;
    s.WindowBorderSize = s.ChildBorderSize = 0;
    s.Colors[ImGuiCol_Text] = rgb(ink);
    s.Colors[ImGuiCol_WindowBg] = rgb(page);
    s.Colors[ImGuiCol_ChildBg] = rgb(surface);
    s.Colors[ImGuiCol_FrameBg] = rgb(IM_COL32(43, 43, 43, 255));
    s.Colors[ImGuiCol_Button] = rgb(IM_COL32(52, 52, 52, 255));
    s.Colors[ImGuiCol_ButtonHovered] = rgb(IM_COL32(70, 70, 70, 255));
    s.Colors[ImGuiCol_SliderGrab] = s.Colors[ImGuiCol_ButtonActive] = s.Colors[ImGuiCol_CheckMark] = rgb(blue);
    ImPlotStyle& p = ImPlot::GetStyle();
    p.Colors[ImPlotCol_FrameBg] = p.Colors[ImPlotCol_PlotBg] = {0, 0, 0, 0};
    p.Colors[ImPlotCol_PlotBorder] = {0, 0, 0, 0};
    p.Colors[ImPlotCol_LegendBg] = p.Colors[ImPlotCol_LegendBorder] = {0, 0, 0, 0};
    p.Colors[ImPlotCol_LegendText] = p.Colors[ImPlotCol_AxisText] = rgb(muted);
    p.Colors[ImPlotCol_AxisGrid] = rgb(grid);
}

void tiles(const Snapshot& s) {
    if (!ImGui::BeginTable("tiles", 5, ImGuiTableFlags_SizingStretchSame)) return;
    char note[64];
    std::snprintf(note, sizeof note, "target %.0f", s.target_fps);
    tile("Frames per second", "%.1f", s.interval_p50_ms > 0 ? 1e3 / s.interval_p50_ms : -1, note);
    tile("Frame interval p99", "%.2f ms", s.interval_p99_ms, "last 600 frames");
    tile("GPU span over budget", "%.1f %%", s.missed_pct, "of the last 600 frames");
    tile("Inference", "%.1f tok/s", s.tokens_per_second, "last 2 seconds");
    tile("First token", "%.0f ms", s.first_token_ms, "latest reply");
    ImGui::EndTable();
}

void frame_chart(const Snapshot& s, float height) {
    const double target = s.target_fps > 0 ? 1e3 / s.target_fps : 16.7;
    float top = static_cast<float>(target * 1.4);
    for (int i = 0; i < s.interval_count; ++i) top = std::max(top, s.intervals_ms[i] * 1.1f);
    if (!begin_chart("Foreground frames, milliseconds", height, top)) return;
    ImPlot::PlotInfLines("target", &target, 1, {ImPlotProp_LineColor, rgb(muted), ImPlotProp_Flags, ImPlotInfLinesFlags_Horizontal});
    ImPlot::PlotLine("start to start", s.intervals_ms, s.interval_count, 1, 0, {ImPlotProp_LineColor, rgb(blue), ImPlotProp_LineWeight, 2.f});
    ImPlot::PlotLine("GPU span", s.spans_ms, s.interval_count, 1, 0, {ImPlotProp_LineColor, rgb(orange), ImPlotProp_LineWeight, 2.f});
    if (const int i = hovered(s.interval_count); i >= 0)
        ImGui::SetTooltip("%d frames ago\nstart to start %.2f ms\nGPU span %.2f ms", s.interval_count - 1 - i, s.intervals_ms[i], s.spans_ms[i]);
    ImPlot::EndPlot();
}

void rate_chart(const Snapshot& s, float height) {
    float top = 20;
    for (int i = 0; i < s.rate_count; ++i) top = std::max(top, s.rates[i] * 1.15f);
    if (!begin_chart("Inference, tokens per second", height, top)) return;
    ImPlot::PlotLine("##rate", s.rates, s.rate_count, 1, 0, {ImPlotProp_LineColor, rgb(aqua), ImPlotProp_LineWeight, 2.f});
    if (const int i = hovered(s.rate_count); i >= 0) ImGui::SetTooltip("%.1f s ago\n%.1f tok/s", (s.rate_count - 1 - i) * .2, s.rates[i]);
    ImPlot::EndPlot();
}

void details(const Snapshot& s) {
    if (!ImGui::BeginTable("details", 2, ImGuiTableFlags_SizingStretchProp)) return;
    char text[128];
    if (s.foreground) std::snprintf(text, sizeof text, "%s (%u)", s.process, s.foreground);
    else std::snprintf(text, sizeof text, "none using this GPU");
    row("Foreground", text);
    row("Telemetry", s.telemetry_valid ? "live" : "unavailable: minimum share only");
    row("Last decision", s.reason);
    number_row("Frame interval p50", "%.2f ms", s.interval_p50_ms);
    number_row("Frame interval p95", "%.2f ms", s.interval_p95_ms);
    number_row("Token gap p50", "%.1f ms", s.token_gap_p50_ms);
    number_row("Token gap p99", "%.1f ms", s.token_gap_p99_ms);
    number_row("Share target", "%.2f", s.share_target);
    number_row("Time with a unit running", "%.0f %%", 100 * s.gpu_share);
    number_row("CPU, one processor", "%.1f %%", 100 * s.cpu_share);
    if (s.memory_total_mb > 0) std::snprintf(text, sizeof text, "%.0f of %.0f MiB", s.memory_used_mb, s.memory_total_mb);
    else std::snprintf(text, sizeof text, "-");
    row("GPU memory", text);
    number_row("GPU utilization", "%.0f %%", s.utilization);
    number_row("Temperature", "%.0f C", s.temperature_c);
    number_row("Power", "%.1f W", s.power_w);
    ImGui::EndTable();
}

void controls(const Snapshot& s, frameshift::Channel& channel) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Policy");
    ImGui::SameLine(110);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##policy", s.policy)) {
        for (const auto& name : frameshift::policy_names())
            if (ImGui::Selectable(name.c_str(), name == s.policy))
                channel.send([&](frameshift::Command& c) { std::snprintf(c.policy, sizeof c.policy, "%s", name.c_str()); });
        ImGui::EndCombo();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Target FPS");
    ImGui::SameLine(110);
    ImGui::SetNextItemWidth(-1);
    static int target = 0;
    if (!ImGui::IsAnyItemActive()) target = static_cast<int>(s.target_fps + .5);
    ImGui::SliderInt("##target", &target, 30, 240, "%d", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemDeactivatedAfterEdit()) channel.send([](frameshift::Command& c) { c.target_fps = target; });
    if (ImGui::Button(s.paused ? "Resume inference" : "Pause inference", {-1, 0}))
        channel.send([&](frameshift::Command& c) { c.paused = !s.paused; });
}

}  // namespace ui
