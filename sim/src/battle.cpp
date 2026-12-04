#include "mohny/battle.hpp"

#include <algorithm>

namespace mohny {

const std::vector<DescriptorDef>& descriptor_defs() {
  static const std::vector<DescriptorDef> defs = {
      {"turns", "遊戲時間(回合)"},
      {"avg_distance", "平均雙方距離"},
      {"max_turn_damage", "最大單回合傷害"},
      {"attack_ratio", "攻擊行動比例"},
      {"move_ratio", "移動行動比例"},
      {"defend_ratio", "防禦行動比例"},
  };
  return defs;
}

int descriptor_index(const std::string& name) {
  const auto& d = descriptor_defs();
  for (std::size_t i = 0; i < d.size(); ++i)
    if (d[i].name == name) return static_cast<int>(i);
  return -1;
}

double descriptor_value(const BattleResult& b, int index) {
  const double turns = std::max(1, b.turns);
  switch (index) {
    case 0: return b.turns;
    case 1: return b.avg_distance;
    case 2: return b.max_turn_damage[kEnemy];
    case 3: return b.action_counts[kEnemy][kKindAttack] / turns;
    case 4: return b.action_counts[kEnemy][kKindMove] / turns;
    case 5: return b.action_counts[kEnemy][kKindDefend] / turns;
    default: return 0;
  }
}

namespace {

int kind_of(const Action& a) {
  if (a.type == ActionType::Attack) return kKindAttack;
  if (a.type == ActionType::Defend) return kKindDefend;
  return kKindMove;
}

void count_rule(std::vector<int>& fires, int rule) {
  std::size_t idx = rule < 0 ? fires.size() - 1 : static_cast<std::size_t>(rule);
  ++fires[idx];
}

}  // namespace

BattleResult run_battle(const RuleConfig& r, const Allocation& player_alloc, const Policy& player_policy,
                        const Allocation& enemy_alloc, const Policy& enemy_policy, std::uint64_t seed,
                        bool record_trace) {
  GameState s = initial_state(r, player_alloc, enemy_alloc, seed);
  BattleResult b;
  b.rule_fires[kPlayer].assign(player_policy.rules.size() + 1, 0);
  b.rule_fires[kEnemy].assign(enemy_policy.rules.size() + 1, 0);
  double dist_sum = 0;
  while (!s.over()) {
    Rng prng = decision_rng(s, kPlayer);
    Rng erng = decision_rng(s, kEnemy);
    // 同時決策:雙方都看同一個回合開始時的狀態
    Decision pd = decide(player_policy, s, kPlayer, r, prng);
    Decision ed = decide(enemy_policy, s, kEnemy, r, erng);
    TurnRecord t = resolve_turn(s, {pd.action, ed.action}, r);
    t.rule = {pd.rule, ed.rule};
    count_rule(b.rule_fires[kPlayer], pd.rule);
    count_rule(b.rule_fires[kEnemy], ed.rule);
    ++b.action_counts[kPlayer][kind_of(pd.action)];
    ++b.action_counts[kEnemy][kind_of(ed.action)];
    dist_sum += t.distance;
    for (int i = 0; i < 2; ++i) {
      b.max_turn_damage[i] = std::max(b.max_turn_damage[i], t.damage_dealt[i]);
      b.total_damage[i] += t.damage_dealt[i];
    }
    if (record_trace) b.trace.push_back(std::move(t));
  }
  b.winner = s.winner;
  b.turns = s.turn;
  b.avg_distance = s.turn > 0 ? dist_sum / s.turn : 0;
  b.enemy_score = s.winner == kEnemyWins ? 1.0 : s.winner == kDraw ? r.draw_score : 0.0;
  return b;
}

TurnRecord step_turn(GameState& s, const Action& player_action, const Policy& enemy_policy, const RuleConfig& r) {
  Rng erng = decision_rng(s, kEnemy);
  Decision ed = decide(enemy_policy, s, kEnemy, r, erng);
  TurnRecord t = resolve_turn(s, {player_action, ed.action}, r);
  t.rule[kEnemy] = ed.rule;
  return t;
}

json::Value battle_to_json(const BattleResult& b, const GameState& init, const RuleConfig& r) {
  json::Value v = json::Value::object();
  v["rules"] = to_json(r);
  v["initial"] = state_to_json(init);
  json::Value turns = json::Value::array();
  for (const auto& t : b.trace) turns.push_back(turn_to_json(t));
  v["turns"] = turns;
  json::Value res = json::Value::object();
  res["winner"] = b.winner;
  res["winner_name"] = b.winner == kPlayerWins ? "player" : b.winner == kEnemyWins ? "enemy" : "draw";
  res["turns"] = b.turns;
  res["avg_distance"] = b.avg_distance;
  res["max_turn_damage"] = json::Value::Array{b.max_turn_damage[0], b.max_turn_damage[1]};
  res["total_damage"] = json::Value::Array{b.total_damage[0], b.total_damage[1]};
  res["enemy_score"] = b.enemy_score;
  json::Value fires = json::Value::array();
  for (int side = 0; side < 2; ++side) {
    json::Value f = json::Value::array();
    for (int c : b.rule_fires[side]) f.push_back(c);
    fires.push_back(f);
  }
  res["rule_fires"] = fires;
  json::Value desc = json::Value::object();
  for (std::size_t i = 0; i < descriptor_defs().size(); ++i)
    desc[descriptor_defs()[i].name] = descriptor_value(b, static_cast<int>(i));
  res["descriptors"] = desc;
  v["result"] = res;
  return v;
}

}  // namespace mohny
