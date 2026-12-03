// 파라미터 튜닝 패널: telemetry.param_defs 그룹별 슬라이더, 검색 필터, 기본값 리셋
#include "LiveClient.h"
#include "Panels.h"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
struct ParamsState
{
    char filterBuf[128]{};
    std::unordered_map<std::string, float> localValues;
    std::unordered_map<std::string, double> lastEditTime;
    int lastSyncedSeq{-1};
};

ParamsState gState;

std::string toLowerAscii(std::string s)
{
    for (char& c : s)
    {
        if (static_cast<unsigned char>(c) < 0x80)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool matchesFilter(const std::string& needleLower, const std::string& name, const std::string& group, const std::string& desc)
{
    if (needleLower.empty())
        return true;
    return toLowerAscii(name).find(needleLower) != std::string::npos
        || toLowerAscii(group).find(needleLower) != std::string::npos
        || toLowerAscii(desc).find(needleLower) != std::string::npos;
}
} // namespace

void drawParamsPanel(LiveClient& client)
{
    ImGui::SetNextWindowPos(ImVec2(376.0f, 28.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360.0f, 460.0f), ImGuiCond_FirstUseEver);

    if (!ImGui::Begin("파라미터 튜닝"))
    {
        ImGui::End();
        return;
    }

    const double now = client.currentTime();

    ImGui::SetNextItemWidth(-95.0f);
    ImGui::InputTextWithHint("##param_search", "이름 / 그룹 / 설명 검색...", gState.filterBuf, sizeof(gState.filterBuf));
    ImGui::SameLine();
    if (ImGui::Button("모두 기본값"))
    {
        game::json::Value cmd = game::json::Value::object();
        cmd["op"] = "reset_params";
        client.sendCommand(std::move(cmd));

        if (const auto* defs = client.telemetry().find("param_defs"); defs && defs->isArray())
        {
            for (const auto& item : defs->arr)
            {
                if (!item.isObject())
                    continue;
                const std::string name = item.str("name");
                if (!name.empty())
                {
                    gState.localValues[name] = static_cast<float>(item.num("default", item.num("value", 0.0)));
                    gState.lastEditTime[name] = now;
                }
            }
        }
    }

    if (!client.hasTelemetry())
    {
        ImGui::TextDisabled("텔레메트리 연결 대기 중...");
        ImGui::End();
        return;
    }

    const auto* defs = client.telemetry().find("param_defs");
    if (!defs || !defs->isArray() || defs->arr.empty())
    {
        ImGui::TextDisabled("공개된 param_defs가 없습니다.");
        ImGui::End();
        return;
    }

    const bool seqChanged = (client.telemetrySeq() != gState.lastSyncedSeq);
    if (seqChanged)
        gState.lastSyncedSeq = client.telemetrySeq();

    // 그룹 등장 순서를 유지하면서 항목을 분류한다.
    std::vector<std::string> groupOrder;
    std::unordered_map<std::string, std::vector<const game::json::Value*>> grouped;
    const std::string filterLower = toLowerAscii(std::string(gState.filterBuf));

    for (const auto& item : defs->arr)
    {
        if (!item.isObject())
            continue;
        const std::string name = item.str("name");
        if (name.empty())
            continue;

        const float telVal = static_cast<float>(item.num("value", item.num("default", 0.0)));
        const auto editIt = gState.lastEditTime.find(name);
        const bool recentlyEdited = (editIt != gState.lastEditTime.end() && (now - editIt->second) < 0.6);
        if (gState.localValues.find(name) == gState.localValues.end() || (seqChanged && !recentlyEdited))
            gState.localValues[name] = telVal;

        const std::string group = item.str("group", "General");
        const std::string desc = item.str("desc", "");
        if (!matchesFilter(filterLower, name, group, desc))
            continue;

        if (grouped.find(group) == grouped.end())
            groupOrder.push_back(group);
        grouped[group].push_back(&item);
    }

    if (groupOrder.empty())
    {
        ImGui::TextDisabled("검색 결과와 일치하는 파라미터가 없습니다.");
        ImGui::End();
        return;
    }

    for (const std::string& group : groupOrder)
    {
        if (!ImGui::CollapsingHeader(group.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
            continue;

        for (const game::json::Value* item : grouped[group])
        {
            const std::string name = item->str("name");
            const std::string desc = item->str("desc", "");
            const float defVal = static_cast<float>(item->num("default", 0.0));
            float minVal = static_cast<float>(item->num("min", 0.0));
            float maxVal = static_cast<float>(item->num("max", 1.0));
            if (maxVal <= minVal)
                maxVal = minVal + 1.0f;

            float& val = gState.localValues[name];

            ImGui::PushID(name.c_str());
            ImGui::TextUnformatted(name.c_str());
            if (!desc.empty() && ImGui::BeginItemTooltip())
            {
                ImGui::PushTextWrapPos(260.0f);
                ImGui::TextUnformatted(desc.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }

            ImGui::SetNextItemWidth(-46.0f);
            if (ImGui::SliderFloat("##val", &val, minVal, maxVal, "%.3f", ImGuiSliderFlags_AlwaysClamp))
            {
                gState.lastEditTime[name] = now;
                client.setParam(name, static_cast<double>(val));
            }
            if (ImGui::BeginItemTooltip())
            {
                ImGui::Text("%s (기본값: %.3f)", name.c_str(), defVal);
                if (!desc.empty())
                {
                    ImGui::Separator();
                    ImGui::PushTextWrapPos(260.0f);
                    ImGui::TextUnformatted(desc.c_str());
                    ImGui::PopTextWrapPos();
                }
                ImGui::EndTooltip();
            }

            ImGui::SameLine();
            if (ImGui::SmallButton("기본"))
            {
                val = defVal;
                gState.lastEditTime[name] = now;
                client.setParam(name, static_cast<double>(defVal));
            }
            if (ImGui::BeginItemTooltip())
            {
                ImGui::Text("기본값(%.3f)으로 되돌리기", defVal);
                ImGui::EndTooltip();
            }
            ImGui::PopID();
        }
    }

    ImGui::End();
}
