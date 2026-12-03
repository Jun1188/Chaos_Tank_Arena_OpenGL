// 개체 인스펙터 패널: telemetry.entities + ai 조인 테이블, 선택·이동·제거·생성 및 kind 필터
#include "LiveClient.h"
#include "Panels.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
struct AiInfo
{
    std::string mode;
    std::string node;
};

struct EntityRow
{
    int id{0};
    std::string kind;
    float pos[3]{0.0f, 0.0f, 0.0f};
    float hp{0.0f};
    std::string state;
    bool alive{true};
    std::string mode{"-"};
    std::string node{"-"};
};

struct EntitiesState
{
    int selectedId{-1};
    bool hasSelected{false};
    float editPos[3]{0.0f, 0.0f, 0.0f};
    bool editPosDirty{false};
    float spawnPos[3]{2.0f, 0.0f, 0.0f};
    bool spawnPosCustom{false};
    std::string kindFilter;
    int lastSyncedSeq{-1};
};

EntitiesState gState;

void readPos3(const game::json::Value& obj, float out[3])
{
    out[0] = 0.0f;
    out[1] = 0.0f;
    out[2] = 0.0f;
    const auto* arr = obj.find("pos");
    if (!arr || !arr->isArray())
        return;
    for (size_t i = 0; i < 3 && i < arr->arr.size(); ++i)
    {
        if (arr->arr[i].isNumber())
            out[i] = static_cast<float>(arr->arr[i].n);
    }
}

game::json::Value makePosArray(const float pos[3])
{
    game::json::Value arr = game::json::Value::array();
    arr.push(static_cast<double>(pos[0]));
    arr.push(static_cast<double>(pos[1]));
    arr.push(static_cast<double>(pos[2]));
    return arr;
}

void sendSelectEntity(LiveClient& client, int id)
{
    game::json::Value cmd = game::json::Value::object();
    cmd["op"] = "select_entity";
    cmd["id"] = id;
    client.sendCommand(std::move(cmd));
}

void sendMoveEntity(LiveClient& client, int id, const float pos[3])
{
    game::json::Value cmd = game::json::Value::object();
    cmd["op"] = "move_entity";
    cmd["id"] = id;
    cmd["pos"] = makePosArray(pos);
    client.sendCommand(std::move(cmd));
}

void sendRemoveEntity(LiveClient& client, int id)
{
    game::json::Value cmd = game::json::Value::object();
    cmd["op"] = "remove_entity";
    cmd["id"] = id;
    client.sendCommand(std::move(cmd));
}

void sendSpawnEntity(LiveClient& client, const char* kind, const float pos[3])
{
    game::json::Value cmd = game::json::Value::object();
    cmd["op"] = "spawn_entity";
    cmd["kind"] = kind;
    cmd["pos"] = makePosArray(pos);
    client.sendCommand(std::move(cmd));
}
} // namespace

void drawEntitiesPanel(LiveClient& client)
{
    ImGui::SetNextWindowPos(ImVec2(744.0f, 28.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(388.0f, 420.0f), ImGuiCond_FirstUseEver);

    if (!ImGui::Begin("개체 인스펙터"))
    {
        ImGui::End();
        return;
    }

    if (!client.hasTelemetry())
    {
        ImGui::TextDisabled("텔레메트리 연결 대기 중...");
        ImGui::End();
        return;
    }

    const bool seqChanged = (client.telemetrySeq() != gState.lastSyncedSeq);
    if (seqChanged)
        gState.lastSyncedSeq = client.telemetrySeq();

    const auto& tel = client.telemetry();
    // 게임이 정한 선택(생성 직후 자동 선택 등)을 새 텔레메트리마다 따라간다.
    if (seqChanged)
    {
        const double selected = tel.num("selected", 0.0);
        if (selected > 0.0 && static_cast<int>(selected) != gState.selectedId)
        {
            gState.selectedId = static_cast<int>(selected);
            gState.hasSelected = true;
            gState.editPosDirty = false;
        }
    }

    // ai 배열을 id 기준으로 색인한다.
    std::unordered_map<int, AiInfo> aiById;
    if (const auto* aiArr = tel.find("ai"); aiArr && aiArr->isArray())
    {
        for (const auto& item : aiArr->arr)
        {
            if (!item.isObject())
                continue;
            const auto* idVal = item.find("id");
            if (!idVal || !idVal->isNumber())
                continue;
            const int id = static_cast<int>(idVal->n);
            aiById[id] = AiInfo{item.str("mode", "-"), item.str("node", "-")};
        }
    }

    std::vector<EntityRow> rows;
    std::vector<std::string> kinds;
    if (const auto* entArr = tel.find("entities"); entArr && entArr->isArray())
    {
        rows.reserve(entArr->arr.size());
        for (const auto& item : entArr->arr)
        {
            if (!item.isObject())
                continue;
            EntityRow row;
            row.id = static_cast<int>(item.num("id", 0.0));
            row.kind = item.str("kind", "unknown");
            readPos3(item, row.pos);
            row.hp = static_cast<float>(item.num("hp", 0.0));
            row.state = item.str("state", "-");
            row.alive = item.flag("alive", true);

            if (const auto it = aiById.find(row.id); it != aiById.end())
            {
                row.mode = it->second.mode;
                row.node = it->second.node;
            }

            if (std::find(kinds.begin(), kinds.end(), row.kind) == kinds.end())
                kinds.push_back(row.kind);
            rows.push_back(std::move(row));
        }
    }

    // kind 필터 콤보
    ImGui::SetNextItemWidth(160.0f);
    const char* filterPreview = gState.kindFilter.empty() ? "전체" : gState.kindFilter.c_str();
    if (ImGui::BeginCombo("kind 필터", filterPreview))
    {
        const bool allSelected = gState.kindFilter.empty();
        if (ImGui::Selectable("전체", allSelected))
            gState.kindFilter.clear();
        if (allSelected)
            ImGui::SetItemDefaultFocus();

        for (const std::string& k : kinds)
        {
            const bool selected = (gState.kindFilter == k);
            if (ImGui::Selectable(k.c_str(), selected))
                gState.kindFilter = k;
            if (selected)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("총 %d개", static_cast<int>(rows.size()));

    // 개체 테이블
    const float tableH = std::max(120.0f, ImGui::GetContentRegionAvail().y - 168.0f);
    constexpr ImGuiTableFlags tableFlags = ImGuiTableFlags_Borders
        | ImGuiTableFlags_RowBg
        | ImGuiTableFlags_Resizable
        | ImGuiTableFlags_ScrollY
        | ImGuiTableFlags_ScrollX
        | ImGuiTableFlags_SizingFixedFit;

    if (ImGui::BeginTable("entities_table", 8, tableFlags, ImVec2(0.0f, tableH)))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("id", ImGuiTableColumnFlags_WidthFixed, 34.0f);
        ImGui::TableSetupColumn("kind", ImGuiTableColumnFlags_WidthFixed, 58.0f);
        ImGui::TableSetupColumn("pos", ImGuiTableColumnFlags_WidthFixed, 128.0f);
        ImGui::TableSetupColumn("hp", ImGuiTableColumnFlags_WidthFixed, 44.0f);
        ImGui::TableSetupColumn("state", ImGuiTableColumnFlags_WidthFixed, 72.0f);
        ImGui::TableSetupColumn("alive", ImGuiTableColumnFlags_WidthFixed, 42.0f);
        ImGui::TableSetupColumn("mode", ImGuiTableColumnFlags_WidthFixed, 68.0f);
        ImGui::TableSetupColumn("node", ImGuiTableColumnFlags_WidthFixed, 110.0f);
        ImGui::TableHeadersRow();

        for (const EntityRow& row : rows)
        {
            if (!gState.kindFilter.empty() && row.kind != gState.kindFilter)
                continue;

            ImGui::TableNextRow();
            const bool isSelected = gState.hasSelected && (gState.selectedId == row.id);

            ImGui::TableSetColumnIndex(0);
            char idLabel[32];
            std::snprintf(idLabel, sizeof(idLabel), "%d##ent_%d", row.id, row.id);
            if (ImGui::Selectable(idLabel, isSelected, ImGuiSelectableFlags_SpanAllColumns))
            {
                gState.hasSelected = true;
                gState.selectedId = row.id;
                gState.editPos[0] = row.pos[0];
                gState.editPos[1] = row.pos[1];
                gState.editPos[2] = row.pos[2];
                gState.editPosDirty = false;

                gState.spawnPos[0] = row.pos[0] + 2.0f;
                gState.spawnPos[1] = row.pos[1];
                gState.spawnPos[2] = row.pos[2];
                gState.spawnPosCustom = false;

                sendSelectEntity(client, row.id);
            }

            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(row.kind.c_str());

            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%.1f, %.1f, %.1f", row.pos[0], row.pos[1], row.pos[2]);

            ImGui::TableSetColumnIndex(3);
            ImGui::Text("%.0f", row.hp);

            ImGui::TableSetColumnIndex(4);
            ImGui::TextUnformatted(row.state.c_str());

            ImGui::TableSetColumnIndex(5);
            const ImVec4 aliveCol = row.alive ? ImVec4(0.32f, 0.88f, 0.48f, 1.0f) : ImVec4(0.92f, 0.38f, 0.38f, 1.0f);
            ImGui::TextColored(aliveCol, "%s", row.alive ? "O" : "X");

            ImGui::TableSetColumnIndex(6);
            ImGui::TextUnformatted(row.mode.c_str());

            ImGui::TableSetColumnIndex(7);
            ImGui::TextUnformatted(row.node.c_str());
        }

        ImGui::EndTable();
    }

    // 선택 개체 조회
    const EntityRow* selectedRow = nullptr;
    if (gState.hasSelected)
    {
        for (const EntityRow& row : rows)
        {
            if (row.id == gState.selectedId)
            {
                selectedRow = &row;
                break;
            }
        }
    }

    if (selectedRow && seqChanged)
    {
        if (!gState.editPosDirty)
        {
            gState.editPos[0] = selectedRow->pos[0];
            gState.editPos[1] = selectedRow->pos[1];
            gState.editPos[2] = selectedRow->pos[2];
        }
        if (!gState.spawnPosCustom)
        {
            gState.spawnPos[0] = selectedRow->pos[0] + 2.0f;
            gState.spawnPos[1] = selectedRow->pos[1];
            gState.spawnPos[2] = selectedRow->pos[2];
        }
    }

    ImGui::SeparatorText("선택 개체 조작");
    if (selectedRow)
    {
        ImGui::Text("선택: #%d (%s)  HP %.0f  [%s]",
            selectedRow->id, selectedRow->kind.c_str(), selectedRow->hp, selectedRow->state.c_str());

        ImGui::SetNextItemWidth(-108.0f);
        if (ImGui::DragFloat3("##edit_pos", gState.editPos, 0.1f, -500.0f, 500.0f, "%.2f"))
            gState.editPosDirty = true;

        ImGui::SameLine();
        if (ImGui::Button("이동"))
        {
            sendMoveEntity(client, selectedRow->id, gState.editPos);
            gState.editPosDirty = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("제거"))
        {
            sendRemoveEntity(client, selectedRow->id);
            gState.hasSelected = false;
            gState.selectedId = -1;
            gState.editPosDirty = false;
        }
    }
    else if (gState.hasSelected)
    {
        ImGui::TextDisabled("선택 개체(#%d)가 현재 텔레메트리에 없습니다.", gState.selectedId);
    }
    else
    {
        ImGui::TextDisabled("테이블에서 행을 클릭해 개체를 선택하세요.");
    }

    ImGui::SeparatorText("개체 생성");
    ImGui::SetNextItemWidth(selectedRow ? -64.0f : -1.0f);
    if (ImGui::DragFloat3("##spawn_pos", gState.spawnPos, 0.1f, -500.0f, 500.0f, "%.2f"))
        gState.spawnPosCustom = true;
    if (selectedRow)
    {
        ImGui::SameLine();
        if (ImGui::Button("선택+2"))
        {
            gState.spawnPos[0] = selectedRow->pos[0] + 2.0f;
            gState.spawnPos[1] = selectedRow->pos[1];
            gState.spawnPos[2] = selectedRow->pos[2];
            gState.spawnPosCustom = false;
        }
    }

    if (ImGui::Button("적 생성"))
        sendSpawnEntity(client, "enemy", gState.spawnPos);
    ImGui::SameLine();
    if (ImGui::Button("나무통 생성"))
        sendSpawnEntity(client, "drum", gState.spawnPos);

    ImGui::End();
}
