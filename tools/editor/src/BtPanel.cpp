// 행동 트리(BT) 편집 패널: assets/ai/enemy_bt.json 로드/저장, 노드 트리 편집, 활성 노드 녹색 강조
#include "LiveClient.h"
#include "Panels.h"

#include "imgui.h"

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace
{
constexpr const char* kBtPathStr = "assets/ai/enemy_bt.json";

constexpr const char* kAddChildTypes[] = {
    "condition",
    "action",
    "sequence",
    "selector",
};
constexpr int kAddChildTypeCount = static_cast<int>(sizeof(kAddChildTypes) / sizeof(kAddChildTypes[0]));

enum class NodeAction
{
    None,
    MoveUp,
    MoveDown,
    Delete,
};

struct BtState
{
    bool initialized{false};
    bool hasDoc{false};
    bool dirty{false};
    game::json::Value doc{game::json::Value::object()};
    std::string statusMsg;
    bool statusError{false};
};

BtState gState;

game::json::Value* findMut(game::json::Value& obj, std::string_view key)
{
    if (!obj.isObject())
        return nullptr;
    for (auto& [k, v] : obj.obj)
    {
        if (k == key)
            return &v;
    }
    return nullptr;
}

game::json::Value makeDefaultBt()
{
    using game::json::Value;

    Value condRecover = Value::object();
    condRecover["type"] = "condition";
    condRecover["check"] = "tilted_or_airborne";
    Value condRecoverParams = Value::object();
    condRecoverParams["up_y_min"] = 0.88;
    condRecoverParams["hold_sec"] = 0.25;
    condRecover["params"] = std::move(condRecoverParams);

    Value actHalt = Value::object();
    actHalt["type"] = "action";
    actHalt["do"] = "halt";

    Value seqRecover = Value::object();
    seqRecover["type"] = "sequence";
    seqRecover["name"] = "recover";
    Value recoverChildren = Value::array();
    recoverChildren.push(std::move(condRecover));
    recoverChildren.push(std::move(actHalt));
    seqRecover["children"] = std::move(recoverChildren);

    Value condVisible = Value::object();
    condVisible["type"] = "condition";
    condVisible["check"] = "target_visible";
    Value condVisibleParams = Value::object();
    condVisibleParams["memory_sec"] = 7.5;
    condVisible["params"] = std::move(condVisibleParams);

    Value actStrafe = Value::object();
    actStrafe["type"] = "action";
    actStrafe["do"] = "strafe_and_fire";
    Value strafeParams = Value::object();
    strafeParams["strafe_rate"] = 1.45;
    strafeParams["approach"] = 0.85;
    strafeParams["retreat"] = -0.65;
    actStrafe["params"] = std::move(strafeParams);

    Value seqAttack = Value::object();
    seqAttack["type"] = "sequence";
    seqAttack["name"] = "attack";
    Value attackChildren = Value::array();
    attackChildren.push(std::move(condVisible));
    attackChildren.push(std::move(actStrafe));
    seqAttack["children"] = std::move(attackChildren);

    Value actPatrol = Value::object();
    actPatrol["type"] = "action";
    actPatrol["name"] = "patrol";
    actPatrol["do"] = "patrol";

    Value root = Value::object();
    root["type"] = "selector";
    Value rootChildren = Value::array();
    rootChildren.push(std::move(seqRecover));
    rootChildren.push(std::move(seqAttack));
    rootChildren.push(std::move(actPatrol));
    root["children"] = std::move(rootChildren);

    Value doc = Value::object();
    doc["protocol"] = 1;
    doc["name"] = "enemy";
    doc["root"] = std::move(root);
    return doc;
}

game::json::Value makeChildNode(const char* typeName)
{
    using game::json::Value;
    Value node = Value::object();
    node["type"] = typeName;
    node["enabled"] = true;
    const std::string_view t(typeName);
    if (t == "condition")
    {
        node["check"] = "target_visible";
        node["params"] = Value::object();
    }
    else if (t == "action")
    {
        node["do"] = "halt";
        node["params"] = Value::object();
    }
    else
    {
        node["name"] = (t == "sequence") ? "new_sequence" : "new_selector";
        node["children"] = Value::array();
    }
    return node;
}

bool saveBtFile(bool sendReload, LiveClient* client)
{
    const std::string text = game::json::dump(gState.doc, 2) + "\n";
    if (!atomicWriteText(std::filesystem::path(kBtPathStr), text))
    {
        gState.statusMsg = "파일 저장 실패: assets/ai/enemy_bt.json";
        gState.statusError = true;
        return false;
    }

    gState.dirty = false;
    if (sendReload && client)
    {
        game::json::Value cmd = game::json::Value::object();
        cmd["op"] = "reload_bt";
        client->sendCommand(std::move(cmd));
        gState.statusMsg = "저장 및 reload_bt 전송 완료";
    }
    else
    {
        gState.statusMsg = "저장 완료";
    }
    gState.statusError = false;
    return true;
}

void loadOrCreateBt()
{
    gState.initialized = true;
    const std::filesystem::path path(kBtPathStr);
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec) && !ec;

    if (!exists)
    {
        gState.doc = makeDefaultBt();
        gState.hasDoc = true;
        gState.dirty = false;
        if (atomicWriteText(path, game::json::dump(gState.doc, 2) + "\n"))
        {
            gState.statusMsg = "기본 BT 파일 생성 완료";
            gState.statusError = false;
        }
        else
        {
            gState.dirty = true;
            gState.statusMsg = "기본 BT 생성(디스크 쓰기 실패)";
            gState.statusError = true;
        }
        return;
    }

    std::string text;
    if (!readTextFile(path, text))
    {
        gState.hasDoc = false;
        gState.statusMsg = "파일 읽기 실패: assets/ai/enemy_bt.json";
        gState.statusError = true;
        return;
    }

    game::json::Value parsed;
    if (!game::json::parse(text, parsed) || !parsed.isObject())
    {
        gState.hasDoc = false;
        gState.statusMsg = "JSON 파싱 실패: assets/ai/enemy_bt.json";
        gState.statusError = true;
        return;
    }

    const auto* root = parsed.find("root");
    if (!root || !root->isObject())
    {
        gState.hasDoc = false;
        gState.statusMsg = "root 객체가 없는 BT 파일입니다.";
        gState.statusError = true;
        return;
    }

    gState.doc = std::move(parsed);
    gState.hasDoc = true;
    gState.dirty = false;
    gState.statusMsg = "로드 완료";
    gState.statusError = false;
}

std::string buildNodeLabel(const game::json::Value& node)
{
    const std::string type = node.str("type", "node");
    const std::string name = node.str("name", "");
    const std::string check = node.str("check", "");
    const std::string act = node.str("do", "");

    std::string label = "[" + type + "]";
    if (!name.empty())
        label += " " + name;
    if (!check.empty())
        label += " check=" + check;
    if (!act.empty())
        label += " do=" + act;
    return label;
}

std::string joinPath(const std::string& parentPath, const std::string& segment)
{
    if (segment.empty())
        return parentPath;
    if (parentPath.empty())
        return segment;
    return parentPath + "/" + segment;
}

bool isCompositeType(const std::string& type)
{
    return type == "selector" || type == "sequence" || type == "inverter";
}

bool matchesActiveNode(
    const std::unordered_set<std::string>& activeNodes,
    const std::string& parentPath,
    const game::json::Value& node)
{
    if (activeNodes.empty())
        return false;

    const std::string name = node.str("name", "");
    const std::string act = node.str("do", "");
    const std::string check = node.str("check", "");

    if (!name.empty() && activeNodes.count(joinPath(parentPath, name)) > 0)
        return true;
    if (!act.empty() && activeNodes.count(joinPath(parentPath, act)) > 0)
        return true;
    if (!check.empty() && activeNodes.count(joinPath(parentPath, check)) > 0)
        return true;
    return false;
}

NodeAction drawBtNode(
    game::json::Value& node,
    bool isRoot,
    size_t indexInParent,
    size_t siblingCount,
    const std::string& parentPath,
    const std::unordered_set<std::string>& activeNodes)
{
    NodeAction action = NodeAction::None;
    ImGui::PushID(isRoot ? -1 : static_cast<int>(indexInParent));

    const bool enabled = node.flag("enabled", true);
    const std::string type = node.str("type", "node");
    const std::string name = node.str("name", "");
    const std::string check = node.str("check", "");
    const std::string act = node.str("do", "");

    const std::string segment = !name.empty() ? name : (!act.empty() ? act : check);
    const std::string currentPath = joinPath(parentPath, segment);
    const bool isActive = matchesActiveNode(activeNodes, parentPath, node);

    // 노드별 enabled 체크박스
    bool enabledEdit = enabled;
    if (ImGui::Checkbox("##enabled", &enabledEdit))
    {
        node["enabled"] = enabledEdit;
        gState.dirty = true;
    }
    ImGui::SameLine();

    // 라벨 색상 (텔레메트리 활성 노드 녹색, 비활성 노드 회색)
    const bool pushedColor = isActive || !enabledEdit;
    if (isActive)
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.30f, 0.95f, 0.45f, 1.0f));
    else if (!enabledEdit)
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.58f, 0.62f, 1.0f));

    const std::string label = buildNodeLabel(node);
    const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
    const bool open = ImGui::TreeNodeEx("##node", flags, "%s", label.c_str());

    if (pushedColor)
        ImGui::PopStyleColor();

    if (open)
    {
        // 같은 부모 내 이동 / 삭제 / 자식 추가 조작 버튼
        if (!isRoot)
        {
            ImGui::BeginDisabled(indexInParent == 0);
            if (ImGui::SmallButton("위"))
                action = NodeAction::MoveUp;
            ImGui::EndDisabled();

            ImGui::SameLine();
            ImGui::BeginDisabled(indexInParent + 1 >= siblingCount);
            if (ImGui::SmallButton("아래"))
                action = NodeAction::MoveDown;
            ImGui::EndDisabled();

            ImGui::SameLine();
            if (ImGui::SmallButton("삭제"))
                action = NodeAction::Delete;
        }

        const bool canHaveChildren = isCompositeType(type) || (node.find("children") != nullptr);
        if (canHaveChildren)
        {
            if (!isRoot)
                ImGui::SameLine();
            if (ImGui::SmallButton("+ 자식"))
                ImGui::OpenPopup("add_child_popup");
        }

        const char* pendingChildType = nullptr;
        if (ImGui::BeginPopup("add_child_popup"))
        {
            for (int i = 0; i < kAddChildTypeCount; ++i)
            {
                if (ImGui::MenuItem(kAddChildTypes[i]))
                    pendingChildType = kAddChildTypes[i];
            }
            ImGui::EndPopup();
        }

        // 문자열 식별 키(name / check / do) 간단 편집
        const auto editStringKey = [&](const char* key, const char* labelText) {
            game::json::Value* val = findMut(node, key);
            if (!val || !val->isString())
                return;
            char buf[128];
            std::snprintf(buf, sizeof(buf), "%s", val->s.c_str());
            ImGui::SetNextItemWidth(140.0f);
            if (ImGui::InputText(labelText, buf, sizeof(buf)))
            {
                val->s = buf;
                gState.dirty = true;
            }
        };
        editStringKey("name", "name");
        editStringKey("check", "check");
        editStringKey("do", "do");

        // params 숫자 편집
        if (game::json::Value* params = findMut(node, "params"); params && params->isObject() && !params->obj.empty())
        {
            ImGui::TextDisabled("params:");
            for (auto& [pKey, pVal] : params->obj)
            {
                if (!pVal.isNumber())
                    continue;
                float fv = static_cast<float>(pVal.n);
                ImGui::PushID(pKey.c_str());
                ImGui::SetNextItemWidth(110.0f);
                if (ImGui::InputFloat(pKey.c_str(), &fv, 0.05f, 0.5f, "%.3f"))
                {
                    pVal.n = static_cast<double>(fv);
                    gState.dirty = true;
                }
                ImGui::PopID();
            }
        }

        // 자식 노드 재귀 표시 및 구조 변경 반영
        if (game::json::Value* children = findMut(node, "children"); children && children->isArray())
        {
            for (size_t i = 0; i < children->arr.size(); ++i)
            {
                if (!children->arr[i].isObject())
                    continue;
                const NodeAction childAct = drawBtNode(
                    children->arr[i],
                    false,
                    i,
                    children->arr.size(),
                    currentPath,
                    activeNodes);

                if (childAct == NodeAction::MoveUp && i > 0)
                {
                    std::swap(children->arr[i], children->arr[i - 1]);
                    gState.dirty = true;
                    break;
                }
                if (childAct == NodeAction::MoveDown && i + 1 < children->arr.size())
                {
                    std::swap(children->arr[i], children->arr[i + 1]);
                    gState.dirty = true;
                    break;
                }
                if (childAct == NodeAction::Delete)
                {
                    children->arr.erase(children->arr.begin() + static_cast<std::ptrdiff_t>(i));
                    gState.dirty = true;
                    break;
                }
            }
        }

        if (pendingChildType != nullptr)
        {
            game::json::Value& children = node["children"];
            if (!children.isArray())
                children = game::json::Value::array();
            children.push(makeChildNode(pendingChildType));
            gState.dirty = true;
        }

        ImGui::TreePop();
    }

    ImGui::PopID();
    return action;
}
} // namespace

bool btPanelSavePending()
{
    if (!gState.hasDoc || !gState.dirty)
        return true;
    return saveBtFile(false, nullptr);
}

void drawBtPanel(LiveClient& client)
{
    ImGui::SetNextWindowPos(ImVec2(1140.0f, 28.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(292.0f, 420.0f), ImGuiCond_FirstUseEver);

    const char* title = gState.dirty ? "행동 트리 (BT) *###BtPanel" : "행동 트리 (BT)###BtPanel";
    if (!ImGui::Begin(title))
    {
        ImGui::End();
        return;
    }

    if (!gState.initialized)
        loadOrCreateBt();

    if (ImGui::Button("저장 및 적용"))
    {
        if (gState.hasDoc)
            saveBtFile(true, &client);
    }
    ImGui::SameLine();
    if (ImGui::Button("다시 읽기"))
        loadOrCreateBt();

    if (gState.dirty)
    {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.98f, 0.76f, 0.28f, 1.0f), "*미저장");
    }

    if (!gState.statusMsg.empty())
    {
        const ImVec4 col = gState.statusError
            ? ImVec4(0.95f, 0.40f, 0.38f, 1.0f)
            : ImVec4(0.68f, 0.78f, 0.85f, 1.0f);
        ImGui::TextColored(col, "%s", gState.statusMsg.c_str());
    }

    if (!gState.hasDoc)
    {
        ImGui::Spacing();
        if (ImGui::Button("기본 구조로 초기화"))
        {
            gState.doc = makeDefaultBt();
            gState.hasDoc = true;
            gState.dirty = true;
            gState.statusMsg = "기본 구조로 초기화됨 (저장 필요)";
            gState.statusError = false;
        }
        ImGui::End();
        return;
    }

    // 텔레메트리 ai[].node 수집
    std::unordered_set<std::string> activeNodes;
    if (client.hasTelemetry())
    {
        if (const auto* aiArr = client.telemetry().find("ai"); aiArr && aiArr->isArray())
        {
            for (const auto& item : aiArr->arr)
            {
                if (!item.isObject())
                    continue;
                const std::string n = item.str("node", "");
                if (!n.empty())
                    activeNodes.insert(n);
            }
        }
    }

    ImGui::Separator();
    ImGui::BeginChild("##bt_tree_scroll", ImVec2(0.0f, 0.0f), 0, ImGuiWindowFlags_HorizontalScrollbar);
    if (game::json::Value* root = findMut(gState.doc, "root"); root && root->isObject())
    {
        drawBtNode(*root, true, 0, 1, "", activeNodes);
    }
    else
    {
        ImGui::TextDisabled("root 노드가 없습니다.");
    }
    ImGui::EndChild();

    ImGui::End();
}
