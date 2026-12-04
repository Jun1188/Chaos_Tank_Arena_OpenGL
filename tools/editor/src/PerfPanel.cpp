// 성능 모니터 패널: 프레임 시간 예산(16.67ms), FPS/ms 히스토리 그래프, GPU 패스별 비용 표시
#include "LiveClient.h"
#include "Panels.h"
#include "PerfWarnings.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr float kFrameBudgetMs = 16.67f;

ImVec4 budgetColor(float ms)
{
    if (ms <= 13.3f)
        return ImVec4(0.30f, 0.88f, 0.44f, 1.0f);
    if (ms <= kFrameBudgetMs)
        return ImVec4(0.95f, 0.78f, 0.28f, 1.0f);
    return ImVec4(0.95f, 0.35f, 0.35f, 1.0f);
}
} // namespace

void drawPerfPanel(LiveClient& client)
{
    updatePerfWarnings(client);

    ImGui::SetNextWindowPos(ImVec2(8.0f, 28.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360.0f, 420.0f), ImGuiCond_FirstUseEver);

    if (!ImGui::Begin("성능 모니터"))
    {
        ImGui::End();
        return;
    }

    drawPerfWarnings();
    ImGui::Separator();

    if (!client.hasTelemetry())
    {
        ImGui::TextDisabled("live/telemetry.json 수신 대기 중...");
        ImGui::End();
        return;
    }

    const auto& tel = client.telemetry();
    const auto* frame = tel.find("frame");
    const auto* counters = tel.find("counters");
    const auto* gpuMs = tel.find("gpu_ms");

    const float fps = frame ? static_cast<float>(frame->num("fps", 0.0)) : 0.0f;
    const float avgMs = frame ? static_cast<float>(frame->num("avg_ms", 0.0)) : 0.0f;
    const float p95Ms = frame ? static_cast<float>(frame->num("p95_ms", 0.0)) : 0.0f;
    const float maxMs = frame ? static_cast<float>(frame->num("max_ms", 0.0)) : 0.0f;
    const int physTicks = frame ? static_cast<int>(frame->num("physics_ticks", 0.0)) : 0;

    const ImVec4 avgCol = budgetColor(avgMs);
    const ImVec4 p95Col = budgetColor(p95Ms);
    const ImVec4 maxCol = budgetColor(maxMs);

    ImGui::TextColored(avgCol, "FPS: %.1f  |  Avg: %.2f ms (%.0f%% / 16.67ms)",
        fps, avgMs, (avgMs / kFrameBudgetMs) * 100.0f);
    ImGui::TextColored(p95Col, "P95: %.2f ms", p95Ms);
    ImGui::SameLine();
    ImGui::TextColored(maxCol, "  Max: %.2f ms", maxMs);
    ImGui::SameLine();
    ImGui::Text("  Physics: %d", physTicks);

    const float budgetRatio = std::clamp(avgMs / kFrameBudgetMs, 0.0f, 1.0f);
    char budgetOverlay[64];
    std::snprintf(budgetOverlay, sizeof(budgetOverlay), "프레임 예산 %.2f / %.2f ms", avgMs, kFrameBudgetMs);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, avgCol);
    ImGui::ProgressBar(budgetRatio, ImVec2(-1.0f, 0.0f), budgetOverlay);
    ImGui::PopStyleColor();

    if (counters && counters->isObject())
    {
        const int drawCalls = static_cast<int>(counters->num("draw_calls", 0.0));
        const int triangles = static_cast<int>(counters->num("triangles", 0.0));
        const int entities = static_cast<int>(counters->num("entities", 0.0));
        ImGui::Text("Draw Calls: %d  |  Triangles: %d  |  Entities: %d", drawCalls, triangles, entities);
    }

    ImGui::SeparatorText("히스토리 (최근 600 샘플)");
    const int count = client.historyCount();
    const int offset = client.historyOffset();
    if (count > 0)
    {
        char fpsOverlay[32];
        std::snprintf(fpsOverlay, sizeof(fpsOverlay), "FPS %.1f", fps);
        ImGui::PlotLines("##fps_hist", client.fpsHistory(), count, offset, fpsOverlay, 0.0f, 120.0f, ImVec2(-1.0f, 54.0f));

        char msOverlay[32];
        std::snprintf(msOverlay, sizeof(msOverlay), "Avg %.2f ms", avgMs);
        ImGui::PlotLines("##ms_hist", client.frameMsHistory(), count, offset, msOverlay, 0.0f, 33.34f, ImVec2(-1.0f, 54.0f));
    }
    else
    {
        ImGui::TextDisabled("히스토리 수집 중...");
    }

    ImGui::SeparatorText("GPU 패스별 시간 (gpu_ms)");
    if (gpuMs && gpuMs->isObject() && !gpuMs->obj.empty())
    {
        std::vector<std::pair<std::string, float>> passes;
        passes.reserve(gpuMs->obj.size());
        float totalGpuMs = 0.0f;
        std::string mostExpensiveName;
        float mostExpensiveMs = -1.0f;

        for (const auto& [passName, val] : gpuMs->obj)
        {
            if (!val.isNumber())
                continue;
            const float ms = std::max(0.0f, static_cast<float>(val.n));
            passes.emplace_back(passName, ms);
            totalGpuMs += ms;
            if (ms > mostExpensiveMs)
            {
                mostExpensiveMs = ms;
                mostExpensiveName = passName;
            }
        }

        if (!passes.empty())
        {
            const float sharePct = totalGpuMs > 0.0001f ? (mostExpensiveMs / totalGpuMs) * 100.0f : 0.0f;
            ImGui::TextColored(ImVec4(1.0f, 0.68f, 0.26f, 1.0f),
                "가장 비싼 패스: %s (%.2f ms, GPU의 %.1f%%)",
                mostExpensiveName.c_str(), mostExpensiveMs, sharePct);
            ImGui::TextDisabled("GPU 합계: %.2f ms / 16.67 ms 예산", totalGpuMs);

            const float barScale = std::max(kFrameBudgetMs, mostExpensiveMs);
            for (const auto& [passName, ms] : passes)
            {
                const bool isTop = (passName == mostExpensiveName);
                const float frac = std::clamp(ms / barScale, 0.0f, 1.0f);
                char overlay[96];
                std::snprintf(overlay, sizeof(overlay), "%s: %.2f ms", passName.c_str(), ms);
                if (isTop)
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.95f, 0.45f, 0.25f, 1.0f));
                else
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.32f, 0.66f, 0.88f, 1.0f));
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 0.0f), overlay);
                ImGui::PopStyleColor();
            }
        }
        else
        {
            ImGui::TextDisabled("측정된 GPU 패스가 없습니다.");
        }
    }
    else
    {
        ImGui::TextDisabled("gpu_ms 데이터 없음 (게임에서 미측정)");
    }

    ImGui::End();
}
