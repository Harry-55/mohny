// 遊戲狀態與回合結算(規則書 §2)
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "mohny/json.hpp"
#include "mohny/rules.hpp"

namespace mohny {

enum Side { kPlayer = 0, kEnemy = 1 };

enum class ActionType { None, Move, Attack, Defend };

struct Action {
  ActionType type = ActionType::None;
  Cell to{};  // 只有 Move 使用

  static Action move(Cell c) { return {ActionType::Move, c}; }
  static Action attack() { return {ActionType::Attack, {}}; }
  static Action defend() { return {ActionType::Defend, {}}; }
  bool operator==(const Action&) const = default;
};

struct Unit {
  Allocation alloc{};
  Stats stats;
  Cell pos;
  double hp = 0;
};

enum Outcome { kOngoing = -1, kPlayerWins = 0, kEnemyWins = 1, kDraw = 2 };

struct GameState {
  std::array<Unit, 2> units;
  int turn = 0;  // 已完成的回合數
  int winner = kOngoing;
  std::array<ActionType, 2> last_action{ActionType::None, ActionType::None};
  std::uint64_t seed = 0;  // 每回合的亂數由 (seed, turn) 衍生,讓逐步遊玩與整場模擬一致

  bool over() const { return winner != kOngoing; }
  double dist() const { return distance(units[0].pos, units[1].pos); }
};

struct Event {
  int actor = 0;
  std::string kind;  // move | blocked | attack | miss | defend | skip
  Cell from{}, to{};
  double damage = 0;
  bool target_defending = false;
  double target_hp = 0;
  double dist = 0;
};

struct TurnRecord {
  int turn = 0;  // 1 起算
  std::array<Action, 2> actions;
  std::array<int, 2> order{};  // 結算順序(side)
  bool order_tiebreak = false;  // 敏捷同值時以亂數決定
  std::vector<Event> events;
  std::array<Cell, 2> pos{};
  std::array<double, 2> hp{};
  std::array<double, 2> damage_dealt{};  // 本回合各方造成的傷害
  std::array<int, 2> rule{-1, -1};       // 各方本回合觸發的規則編號(-1:無規則/人類操作)
  double distance = 0;
};

GameState initial_state(const RuleConfig& rules, const Allocation& player, const Allocation& enemy,
                        std::uint64_t seed);

bool in_board(Cell c, const RuleConfig& rules);

// side 本回合可移動到的格子(含原地,不含對手所在格)
std::vector<Cell> reachable_cells(const GameState& s, int side, const RuleConfig& rules);

// 計算單次攻擊傷害(未計防禦減半)
double base_damage(const Unit& attacker, const Unit& target, const RuleConfig& rules);

// 雙方同時決策後,依敏捷先後結算一回合
TurnRecord resolve_turn(GameState& s, const std::array<Action, 2>& actions, const RuleConfig& rules);

json::Value action_to_json(const Action& a);
Action action_from_json(const json::Value& v);
const char* action_type_name(ActionType t);

json::Value state_to_json(const GameState& s);
GameState state_from_json(const json::Value& v, const RuleConfig& rules);
json::Value turn_to_json(const TurnRecord& t);
json::Value cell_to_json(Cell c);

}  // namespace mohny
