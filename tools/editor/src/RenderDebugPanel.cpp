// 렌더 디버그 패널: 디버그 뷰 선택, 렌더 패스 토글, 컬링 상태 및 각 뷰 설명 표시
#include "LiveClient.h"
#include "Panels.h"

#include "imgui.h"

#include <string>

namespace
{
struct DebugViewInfo
{
    const char* key;
    const char* label;
    const char* desc;
};

constexpr DebugViewInfo kDebugViews[] = {
    {"none", "기본 (none)", "최종 조명·그림자·후처리가 모두 적용된 기본 화면입니다."},
    {"depth", "깊이 (depth)", "깊이 버퍼(Z-Buffer)를 명암으로 표시해 카메라 거리와 Z-fighting을 확인합니다."},
    {"overdraw", "오버드로우 (overdraw)", "픽셀당 프래그먼트 겹침 수 히트맵으로 FPS 저하 원인 픽셀과 과도한 중첩을 확인합니다."},
    {"normals", "법선 (normals)", "표면 법선 벡터를 RGB 색상으로 표시해 지오메트리·노멀 방향 오류를 점검합니다."},
    {"shadowmap", "섀도우맵 (shadowmap)", "광원 시점 깊이 맵을 표시해 그림자 해상도·절두체 범위·바이어스를 확인합니다."},
};

struct RenderFlagInfo
{
    const char* key;
    const char* label;
};

constexpr RenderFlagInfo kRenderFlags[] = {
    {"wireframe", "와이어프레임 (wireframe)"},
    {"shadow", "그림자 (shadow)"},
    {"bloom", "블룸 (bloom)"},
    {"particles", "파티클 (particles)"},
};

struct RenderDebugState
{
    int viewIdx{0};
    bool flags[4]{false, true, true, true};
    std::string culling{"none"};
    int lastSyncedSeq{-1};
    double lastEditTime{-10.0};
};

RenderDebugState gState;

int findViewIndex(const std::string& key)
{
    for (int i = 0; i < static_cast<int>(sizeof(kDebugViews) / sizeof(kDebugViews[0])); ++i)
    {
        if (key == kDebugViews[i].key)
            return i;
    }
    return 0;
}

void sendDebugView(LiveClient& client, const char* viewKey)
{
    game::json::Value cmd = game::json::Value::object();
    cmd["op"] = "set_debug_view";
    cmd["value"] = viewKey;
    client.sendCommand(std::move(cmd));
}

void sendRenderFlag(LiveClient& client, const char* flagKey, bool value)
{
    game::json::Value cmd = game::json::Value::object();
    cmd["op"] = "set_render_flag";
    cmd["key"] = flagKey;
    cmd["value"] = value;
    client.sendCommand(std::move(cmd));
}
} // namespace

void drawRenderDebugPanel(LiveClient& client)
{
    ImGui::SetNextWindowPos(ImVec2(8.0f, 456.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360.0f, 434.0f), ImGuiCond_FirstUseEver);

    if (!ImGui::Begin("렌더 디버그"))
    {
        ImGui::End();
        return;
    }

    const double now = client.currentTime();
    if (client.hasTelemetry() && client.telemetrySeq() != gState.lastSyncedSeq)
    {
        gState.lastSyncedSeq = client.telemetrySeq();
        if (const auto* render = client.telemetry().find("render"); render && render->isObject())
        {
            gState.culling = render->str("culling", "none");
            if ((now - gState.lastEditTime) > 0.6)
            {
                gState.viewIdx = findViewIndex(render->str("debug_view", "none"));
                for (int i = 0; i < 4; ++i)
                    gState.flags[i] = render->flag(kRenderFlags[i].key, gState.flags[i]);
            }
        }
    }

    ImGui::Text("컬링 상태 (culling): %s", gState.culling.c_str());

    ImGui::SeparatorText("디버그 뷰 (debug_view)");
    constexpr int viewCount = static_cast<int>(sizeof(kDebugViews) / sizeof(kDebugViews[0]));
    for (int i = 0; i < viewCount; ++i)
    {
        if (ImGui::RadioButton(kDebugViews[i].label, &gState.viewIdx, i))
        {
            gState.lastEditTime = now;
            sendDebugView(client, kDebugViews[i].key);
        }
        if (ImGui::BeginItemTooltip())
        {
            ImGui::PushTextWrapPos(280.0f);
            ImGui::TextUnformatted(kDebugViews[i].desc);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    ImGui::Spacing();
    ImGui::TextColored(ImVec4(0.62f, 0.86f, 0.96f, 1.0f), "선택 뷰 설명:");
    ImGui::TextWrapped("%s", kDebugViews[gState.viewIdx].desc);

    ImGui::SeparatorText("렌더 패스 플래그");
    for (int i = 0; i < 4; ++i)
    {
        if (ImGui::Checkbox(kRenderFlags[i].label, &gState.flags[i]))
        {
            gState.lastEditTime = now;
            sendRenderFlag(client, kRenderFlags[i].key, gState.flags[i]);
        }
    }

    ImGui::SeparatorText("뷰별 참고 안내");
    for (int i = 0; i < viewCount; ++i)
    {
        ImGui::Bullet();
        ImGui::TextWrapped("%s: %s", kDebugViews[i].key, kDebugViews[i].desc);
    }

    ImGui::End();
}
