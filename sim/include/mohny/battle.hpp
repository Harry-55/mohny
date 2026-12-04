// 單場戰鬥模擬與行為描述子(規則書 v0.2 §4)
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "mohny/game.hpp"
#include "mohny/policy.hpp"

namespace mohny {

// 行動類別:攻擊 / 移動(含原地) / 防禦
enum ActionKind { kKindAttack = 0, kKindMove = 1, kKindDefend = 2 };

struct BattleResult {
  int winner = kOngoing;
  int turns = 0;
  double avg_distance = 0;
  std::array<double, 2> max_turn_damage{};  // 各方最大單回合傷害
  std::array<double, 2> total_damage{};
  std::array<std::array<int, 3>, 2> action_counts{};  // 各方選擇的行動類別次數
  // 各方每條規則的觸發次數;最後一格為「沒有規則成立」
  std::array<std::vector<int>, 2> rule_fires;
  double enemy_score = 0;  // 敵人觀點:勝 1、平 draw_score、敗 0
  std::vector<TurnRecord> trace;
};

// 可選的行為描述子,皆以敵人觀點計算。MAP-Elites 從中選 3 個當 archive 的維度。
struct DescriptorDef {
  std::string name;
  std::string label;
};
const std::vector<DescriptorDef>& descriptor_defs();
int descriptor_index(const std::string& name);  // 不存在時回傳 -1
double descriptor_value(const BattleResult& b, int index);

BattleResult run_battle(const RuleConfig& rules, const Allocation& player_alloc, const Policy& player_policy,
                        const Allocation& enemy_alloc, const Policy& enemy_policy, std::uint64_t seed,
                        bool record_trace);

// 進行一回合:enemy 依 policy 決策,player 行動由呼叫者給定(試玩模式)
TurnRecord step_turn(GameState& s, const Action& player_action, const Policy& enemy_policy,
                     const RuleConfig& rules);

json::Value battle_to_json(const BattleResult& b, const GameState& initial, const RuleConfig& rules);

}  // namespace mohny
