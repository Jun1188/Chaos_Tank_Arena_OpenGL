#include "game/EnemyBt.h"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace game::bt
{
namespace
{
constexpr const char* kTreePath = "assets/ai/enemy_bt.json";

bool parseNode(const json::Value& v, Node& out, std::string& error, std::vector<std::string>& warnings,
    const std::string& path)
{
    if (!v.isObject())
    {
        error = path + ": node is not an object";
        return false;
    }
    const std::string type = v.str("type");
    if (type == "selector") out.type = NodeType::Selector;
    else if (type == "sequence") out.type = NodeType::Sequence;
    else if (type == "condition") out.type = NodeType::Condition;
    else if (type == "action") out.type = NodeType::Action;
    else if (type == "inverter") out.type = NodeType::Inverter;
    else
    {
        error = path + ": unknown type '" + type + "'";
        return false;
    }
    out.name = v.str("name");
    out.enabled = v.flag("enabled", true);
    if (out.type == NodeType::Condition)
    {
        out.key = v.str("check");
        if (out.key.empty()) { error = path + ": condition without 'check'"; return false; }
        if (!isKnownCheck(out.key)) warnings.push_back(path + ": unknown check '" + out.key + "' (always fails)");
    }
    else if (out.type == NodeType::Action)
    {
        out.key = v.str("do");
        if (out.key.empty()) { error = path + ": action without 'do'"; return false; }
        if (!isKnownAction(out.key)) warnings.push_back(path + ": unknown action '" + out.key + "' (always fails)");
    }
    if (const json::Value* params = v.find("params"); params && params->isObject())
        for (const auto& [k, pv] : params->obj)
            if (pv.isNumber())
                out.params.emplace_back(k, static_cast<float>(pv.n));

    const bool composite = out.type == NodeType::Selector || out.type == NodeType::Sequence || out.type == NodeType::Inverter;
    const json::Value* children = v.find("children");
    if (composite)
    {
        if (!children || !children->isArray() || children->arr.empty())
        {
            error = path + ": " + type + " needs children";
            return false;
        }
        if (out.type == NodeType::Inverter && children->arr.size() != 1)
        {
            error = path + ": inverter needs exactly one child";
            return false;
        }
        for (std::size_t i = 0; i < children->arr.size(); ++i)
        {
            Node child{};
            if (!parseNode(children->arr[i], child, error, warnings, path + "/" + std::to_string(i)))
                return false;
            out.children.push_back(std::move(child));
        }
    }
    return true;
}

const Node* findLeaf(const Node& node, NodeType type, std::string_view key)
{
    if (node.type == type && node.key == key)
        return &node;
    for (const Node& child : node.children)
        if (const Node* hit = findLeaf(child, type, key))
            return hit;
    return nullptr;
}

Globals deriveGlobals(const Node& root)
{
    Globals g{};
    if (const Node* n = findLeaf(root, NodeType::Condition, "tilted_or_airborne"))
    {
        g.recoverUpYMin = n->param("up_y_min", g.recoverUpYMin);
        g.recoverHoldSec = n->param("hold_sec", g.recoverHoldSec);
    }
    if (const Node* n = findLeaf(root, NodeType::Action, "strafe_and_fire"))
        g.strafeRate = n->param("strafe_rate", g.strafeRate);
    return g;
}

Node leaf(NodeType type, std::string key, std::vector<std::pair<std::string, float>> params = {}, std::string name = {})
{
    Node n{};
    n.type = type;
    n.key = std::move(key);
    n.params = std::move(params);
    n.name = std::move(name);
    return n;
}

Node composite(NodeType type, std::string name, std::vector<Node> children)
{
    Node n{};
    n.type = type;
    n.name = std::move(name);
    n.children = std::move(children);
    return n;
}

Tree& activeTree()
{
    static Tree tree = builtInTree();
    return tree;
}

bool loaded = false;
} // namespace

bool isKnownCheck(std::string_view check)
{
    return check == "tilted_or_airborne" || check == "target_visible" || check == "target_alive";
}

bool isKnownAction(std::string_view action)
{
    return action == "halt" || action == "hazard_shot" || action == "strafe_and_fire" || action == "chase"
        || action == "patrol";
}

bool parseTree(const json::Value& doc, Tree& out, std::string& error, std::vector<std::string>& warnings)
{
    const json::Value* root = doc.find("root");
    if (!root)
    {
        error = "missing 'root'";
        return false;
    }
    Tree parsed{};
    if (!parseNode(*root, parsed.root, error, warnings, "root"))
        return false;
    parsed.globals = deriveGlobals(parsed.root);
    out = std::move(parsed);
    return true;
}

const Tree& builtInTree()
{
    static const Tree tree = [] {
        Tree t{};
        t.root = composite(NodeType::Selector, "", {
            composite(NodeType::Sequence, "recover", {
                leaf(NodeType::Condition, "tilted_or_airborne", {{"up_y_min", 0.88f}, {"hold_sec", 0.25f}}),
                leaf(NodeType::Action, "halt")}),
            composite(NodeType::Selector, "attack", {
                leaf(NodeType::Action, "hazard_shot", {{"trigger_radius", 8.0f}, {"aim_dot", 0.955f}}),
                composite(NodeType::Sequence, "engage", {
                    leaf(NodeType::Condition, "target_visible", {{"range", 30.0f}, {"fov_deg", 90.0f}, {"alert_fov_deg", 200.0f},
                        {"alert_range_scale", 1.35f}, {"near_sense", 3.5f}, {"memory_sec", 7.5f}}),
                    leaf(NodeType::Action, "strafe_and_fire", {{"strafe_rate", 1.45f}, {"strafe", 0.65f},
                        {"approach", 0.85f}, {"retreat", -0.65f}, {"far", 26.0f}, {"near", 14.0f}, {"aim_dot", 0.965f}})}),
                leaf(NodeType::Action, "chase", {{"arrive_dist", 2.4f}})}),
            leaf(NodeType::Action, "patrol", {{"arrive_dist", 2.0f}, {"scan_amp", 3.2f}}, "patrol")});
        t.globals = deriveGlobals(t.root);
        return t;
    }();
    return tree;
}

const Tree& enemyTree()
{
    if (!loaded)
    {
        loaded = true;
        std::string ignored;
        reloadEnemyTree(ignored);
    }
    return activeTree();
}

bool reloadEnemyTree(std::string& message)
{
    loaded = true;
    std::ifstream in(std::filesystem::path(kTreePath), std::ios::binary);
    if (!in)
    {
        message = std::string("reload_bt: ") + kTreePath + " not found, keeping '" + activeTree().source + "'";
        return false;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    json::Value doc;
    if (!json::parse(ss.str(), doc))
    {
        message = std::string("reload_bt: JSON parse error, keeping '") + activeTree().source + "'";
        return false;
    }
    Tree parsed{};
    std::string error;
    std::vector<std::string> warnings;
    if (!parseTree(doc, parsed, error, warnings))
    {
        message = "reload_bt: " + error + ", keeping '" + activeTree().source + "'";
        return false;
    }
    parsed.source = kTreePath;
    activeTree() = std::move(parsed);
    message = std::string("reload_bt: loaded ") + kTreePath;
    for (const std::string& w : warnings)
        message += " | warn " + w;
    return true;
}
} // namespace game::bt
