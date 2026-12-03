#pragma once
// Behaviour-tree data for enemy tanks (docs/editor/LIVE_PROTOCOL.md, assets/ai/enemy_bt.json).
// Parsing and loading only; the leaves run in EnemyEntity::tickBrain (ArenaScene.cpp).
#include "game/MiniJson.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace game::bt
{
enum class NodeType { Selector, Sequence, Condition, Action, Inverter };

struct Node
{
    NodeType type{NodeType::Selector};
    std::string name;    // optional label; path segment when present
    std::string key;     // condition `check` or action `do`
    bool enabled{true};  // disabled nodes count as failure
    std::vector<std::pair<std::string, float>> params;
    std::vector<Node> children;

    float param(std::string_view k, float fallback) const
    {
        for (const auto& [name_, v] : params)
            if (name_ == k)
                return v;
        return fallback;
    }
    // Path segment used for telemetry highlighting: name, else `do`, else `check`.
    const std::string& segment() const { return name.empty() ? key : name; }
};

// Values read outside the tree walk each tick (taken from the first matching leaf).
struct Globals
{
    float recoverUpYMin{0.88f};
    float recoverHoldSec{0.25f};
    float strafeRate{1.45f};
};

struct Tree
{
    Node root{};
    Globals globals{};
    std::string source{"built-in"};
};

// Known leaf keys. Unknown keys still load (editor drafts) but evaluate as failure.
bool isKnownCheck(std::string_view check);
bool isKnownAction(std::string_view action);

// Parses a BT document. On failure returns false, fills `error`, and leaves `out` unchanged.
bool parseTree(const json::Value& doc, Tree& out, std::string& error, std::vector<std::string>& warnings);
// Tree equal to the original hard-coded enemy priorities.
const Tree& builtInTree();
// Active tree (loads assets/ai/enemy_bt.json on first use, falls back to the built-in tree).
const Tree& enemyTree();
// Re-reads the file. Keeps the previous tree when the file is missing or invalid.
bool reloadEnemyTree(std::string& message);
} // namespace game::bt
